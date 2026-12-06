// SPDX-License-Identifier: MIT
#include "modules/wallpaper.hpp"

#include <malloc.h>
#include <sys/mman.h>

#include <cmath>
#include <cstring>

#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#ifdef PS_HAVE_STB
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#include <stb_image.h>
#endif

namespace ps {

cairo_surface_t* load_image(const std::string& path) {
  if (path.size() > 4 && lower(path.substr(path.size() - 4)) == ".png") {
    cairo_surface_t* s = cairo_image_surface_create_from_png(path.c_str());
    if (cairo_surface_status(s) == CAIRO_STATUS_SUCCESS) return s;
    cairo_surface_destroy(s);
    return nullptr;
  }
#ifdef PS_HAVE_STB
  std::string data;
  if (!read_file(path, data)) return nullptr;
  int w, h, n;
  unsigned char* px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(data.data()), int(data.size()), &w, &h, &n, 4);
  if (!px) return nullptr;
  cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
  uint8_t* dst = cairo_image_surface_get_data(s);
  int stride = cairo_image_surface_get_stride(s);
  for (int y = 0; y < h; ++y) {
    auto* d = reinterpret_cast<uint32_t*>(dst + size_t(y) * stride);
    const unsigned char* sp = px + size_t(y) * w * 4;
    for (int x = 0; x < w; ++x) d[x] = (uint32_t(sp[x * 4]) << 16) | (uint32_t(sp[x * 4 + 1]) << 8) | sp[x * 4 + 2] | 0xff000000u;
  }
  cairo_surface_mark_dirty(s);
  stbi_image_free(px);
  return s;
#else
  return nullptr;
#endif
}

struct WallpaperManager::Item {
  WallpaperManager* mgr = nullptr;
  Output* out = nullptr;
  wl_surface* surf = nullptr;
  zwlr_layer_surface_v1* ls = nullptr;
  wp_viewport* vp = nullptr;
  wp_fractional_scale_v1* fs = nullptr;
  wl_buffer* buf = nullptr;
  uint8_t* map = nullptr;
  size_t bytes = 0;
  int lw = 0, lh = 0;
  uint32_t scale120 = 120;
  bool configured = false;
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);

  ~Item() {
    *alive = false;
    drop_buffer();
    if (fs) wp_fractional_scale_v1_destroy(fs);
    if (vp) wp_viewport_destroy(vp);
    if (ls) zwlr_layer_surface_v1_destroy(ls);
    if (surf) {
      mgr->sh_.dpy.unregister_surface(surf);
      wl_surface_destroy(surf);
    }
  }
  void drop_buffer() {
    if (buf) wl_buffer_destroy(buf);
    if (map) munmap(map, bytes);
    buf = nullptr;
    map = nullptr;
  }

  void paint() {
    if (!configured) return;
    Shell& sh = mgr->sh_;
    const double s = scale120 / 120.0;
    int pw = std::max(1, int(std::lround(lw * s))), ph = std::max(1, int(std::lround(lh * s)));
    drop_buffer();
    bytes = size_t(pw) * ph * 4;
    int fd = memfd_create("pokeshell-wall", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, off_t(bytes)) < 0) return;
    map = static_cast<uint8_t*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    wl_shm_pool* pool = wl_shm_create_pool(sh.dpy.shm, fd, int(bytes));
    buf = wl_shm_pool_create_buffer(pool, 0, pw, ph, pw * 4, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    cairo_surface_t* cs = cairo_image_surface_create_for_data(map, CAIRO_FORMAT_RGB24, pw, ph, pw * 4);
    cairo_t* cr = cairo_create(cs);
    const Theme& th = sh.theme;
    std::string path = !sh.cfg.wallpaper.empty() ? expand_home(sh.cfg.wallpaper) : th.wallpaper;
    cairo_surface_t* img = path.empty() ? nullptr : load_image(path);
    if (img) {
      double iw = cairo_image_surface_get_width(img), ih = cairo_image_surface_get_height(img);
      double k = std::max(pw / iw, ph / ih);  // "cover"
      cairo_translate(cr, (pw - iw * k) / 2, (ph - ih * k) / 2);
      cairo_scale(cr, k, k);
      cairo_set_source_surface(cr, img, 0, 0);
      cairo_pattern_set_filter(cairo_get_source(cr), k >= 1.0 && iw <= 640 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_BILINEAR);  // pixel-art stays crisp
      cairo_paint(cr);
      cairo_surface_destroy(img);
      malloc_trim(0);
    } else {
      cairo_pattern_t* g = cairo_pattern_create_linear(0, 0, 0, ph);
      Color a = th.surface.mix(th.bg, 0.5f), b = th.accent.mix(th.surface, 0.85f);
      cairo_pattern_add_color_stop_rgb(g, 0, a.r, a.g, a.b);
      cairo_pattern_add_color_stop_rgb(g, 1, b.r, b.g, b.b);
      cairo_set_source(cr, g);
      cairo_paint(cr);
      cairo_pattern_destroy(g);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(cs);
    if (vp) wp_viewport_set_destination(vp, lw, lh);
    else wl_surface_set_buffer_scale(surf, int(std::lround(s)));
    wl_surface_attach(surf, buf, 0, 0);
    wl_surface_damage_buffer(surf, 0, 0, pw, ph);
    static const wl_buffer_listener bl = {[](void* d, wl_buffer*) {
      auto* it = static_cast<Item*>(d);
      // the compositor has its copy: give the memory back
      it->mgr->sh_.loop.defer([it, alive = it->alive] {
        if (*alive) {
          it->drop_buffer();
          malloc_trim(0);
        }
      });
    }};
    wl_buffer_add_listener(buf, &bl, this);
    wl_surface_commit(surf);
    sh.dpy.flush();
  }
};

WallpaperManager::WallpaperManager(Shell& sh) : sh_(sh) {}
WallpaperManager::~WallpaperManager() { clear(); }
void WallpaperManager::clear() { items_.clear(); }

void WallpaperManager::build() {
  clear();
  if (!sh_.cfg.wallpaper_enabled) return;
  for (auto& o : sh_.dpy.outputs) add_output(*o);
}

void WallpaperManager::remove_output(Output& o) {
  std::erase_if(items_, [&](auto& i) { return i->out == &o; });
}

void WallpaperManager::add_output(Output& o) {
  if (!sh_.cfg.wallpaper_enabled) return;
  for (auto& i : items_)
    if (i->out == &o) return;
  auto it = std::make_unique<Item>();
  it->mgr = this;
  it->out = &o;
  Display& d = sh_.dpy;
  it->surf = wl_compositor_create_surface(d.compositor);
  it->ls = zwlr_layer_shell_v1_get_layer_surface(d.layer_shell, it->surf, o.wl, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, "pokeshell-wallpaper");
  zwlr_layer_surface_v1_set_anchor(it->ls, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                               ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_exclusive_zone(it->ls, -1);
  zwlr_layer_surface_v1_set_size(it->ls, 0, 0);
  if (d.viewporter) it->vp = wp_viewporter_get_viewport(d.viewporter, it->surf);
  if (d.viewporter && d.fractional) {
    it->fs = wp_fractional_scale_manager_v1_get_fractional_scale(d.fractional, it->surf);
    static const wp_fractional_scale_v1_listener fl = {[](void* u, wp_fractional_scale_v1*, uint32_t sc) {
      auto* i = static_cast<Item*>(u);
      if (sc == i->scale120) return;
      i->scale120 = sc;
      i->paint();
    }};
    wp_fractional_scale_v1_add_listener(it->fs, &fl, it.get());
  } else {
    it->scale120 = uint32_t(o.scale) * 120;
  }
  static const zwlr_layer_surface_v1_listener ll = {
      [](void* u, zwlr_layer_surface_v1* s, uint32_t serial, uint32_t w, uint32_t h) {
        auto* i = static_cast<Item*>(u);
        zwlr_layer_surface_v1_ack_configure(s, serial);
        i->lw = int(w);
        i->lh = int(h);
        i->configured = true;
        i->paint();
      },
      [](void*, zwlr_layer_surface_v1*) {}};
  zwlr_layer_surface_v1_add_listener(it->ls, &ll, it.get());
  wl_surface_commit(it->surf);
  d.flush();
  items_.push_back(std::move(it));
}

}  // namespace ps
