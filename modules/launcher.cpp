// SPDX-License-Identifier: MIT
#include "modules/launcher.hpp"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

namespace {
struct Cat {
  const char* name;
  Icon icon;
};
const Cat kCats[] = {{"Home", Icon::Home},         {"All", Icon::Grid},     {"Internet", Icon::Globe}, {"Development", Icon::Code},
                     {"Office", Icon::Doc},        {"Media", Icon::Play},   {"Games", Icon::Gamepad},  {"System", Icon::Settings}};
constexpr int kNumCats = int(sizeof(kCats) / sizeof(kCats[0]));
constexpr float kTileH = 100, kHeaderH = 28, kGap = 8;

struct VSep : Widget {
  Color c;
  bool vertical = false;
  Size measure(Painter&) override { return {1, 1}; }
  void draw_self(Painter& p) override { p.fill_rrect(rect, 0, c); }
};

// Box that reports mouse-wheel scrolling.
struct ScrollBox : Box {
  std::function<void(int)> on_scroll;
  using Box::Box;
  bool pointer(const PtrEvent& e) override {
    if (e.type == PtrEvent::Scroll && on_scroll) {
      on_scroll(e.scroll > 0 ? 1 : -1);
      return true;
    }
    return false;
  }
};
}  // namespace

void Launcher::open() {
  if (card_ && !closing_) return;
  if (card_) destroy();
  sh_.dismiss_overlays_except(Shell::OverlayKind::Launcher);
  const Theme& th = sh_.theme;
  const Tokens& ds = sh_.ds;
  if (sh_.apps.list().empty()) {
    sh_.apps.reload(sh_.cfg.launcher_extra_dirs);
    sh_.apps.load_usage(sh_.paths.user_data + "/usage.txt");
  }
  Output* out = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();

  catcher_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  SurfaceSpec cs;
  cs.ns = "pokeshell-launcher-catcher";
  cs.layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
  cs.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
              ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
  cs.exclusive = -1;
  cs.pixel_catcher = true;
  cs.catcher_alpha = 0;  // the Backdrop provides the dim; this surface only catches clicks
  cs.output = out;
  catcher_->on_raw_pointer = [this](const PtrEvent& e) {
    if (e.type == PtrEvent::Press) sh_.loop.defer([this] { close(); });
  };
  catcher_->create(cs);

  const float pad = ds.shadow_pad;
  const float side_w = 196;
  cols_ = std::max(3, int((ds.launcher_w - side_w - ds.sp4 * 2 + kGap) / (112 + kGap)));

  auto outer = std::make_unique<Box>(false, 0);
  outer->set_pad(pad);
  auto glass = std::make_unique<Box>(true, 0);
  glass->glass = true;
  glass->bg = th.bg;
  glass->radius = ds.r_lg;
  glass->border_alpha = ds.border_alpha;
  glass->shadow_spread = ds.shadows ? ds.shadow_spread : 0;
  glass->shadow_alpha = ds.shadow_alpha;
  glass->stretch = true;
  glass->min_w = ds.launcher_w;
  glass->min_h = ds.launcher_h;

  // ---- sidebar
  auto side = std::make_unique<Box>(false, 2);
  side->set_pad(ds.sp3, ds.sp4);
  side->stretch = true;
  side->min_w = side_w;
  side_ = glass->add(std::move(side));
  auto vs = std::make_unique<VSep>();
  vs->c = th.border;
  glass->adopt(std::move(vs));

  // ---- content
  auto content = std::make_unique<Box>(false, ds.sp2);
  content->set_pad(ds.sp4, ds.sp4);
  content->stretch = true;
  content->flex = 1;
  auto head = std::make_unique<Box>(true, ds.sp3);
  head->set_pad(ds.sp3, ds.sp2);
  head->radius = ds.r_md;
  head->bg = th.surface.with_alpha(0.55f);
  head->border = th.border;
  head->add(std::make_unique<IconW>(Icon::Search, ds.ic_lg, th.text_dim));
  auto field = std::make_unique<TextField>();
  field->placeholder = "Search apps…   (start with > to run a command)";
  field->style = TextStyle{16, 500};
  field->color = th.text;
  field->dim = th.text_dim;
  field->caret = th.accent;
  field->flex = 1;
  field_ = head->add(std::move(field));
  field_->on_change = [this](const std::string& t) { set_query(t); };
  field_->on_submit = [this] { launch_selected(); };
  content->adopt(std::move(head));

  auto grid = std::make_unique<ScrollBox>(false, kGap);
  grid->stretch = true;
  grid->cross_start = true;
  grid->flex = 1;
  grid->min_h = ds.launcher_h - 120;
  grid->on_scroll = [this](int d) { move_grid(0, d); };
  grid_ = content->add(std::move(grid));

  footer_ = content->add(std::make_unique<Label>("↑ ↓ ← → navigate     ⏎ open     Tab category     Esc close", ds.caption, th.text_dim));
  glass->adopt(std::move(content));
  outer->adopt(std::move(glass));

  card_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  card_->set_root(std::move(outer));
  SurfaceSpec s;
  s.exclusive = -1;  // margins are measured from the output edge; bars reserve space via struts, not zones
  s.ns = "pokeshell-launcher";
  s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
  s.anchor = 0;
  s.w = int(ds.launcher_w + pad * 2);
  s.fit_h = true;
  s.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
  s.output = out;
  card_->on_key = [this](const KeyEvent& e) {
    switch (e.sym) {
      case XKB_KEY_Escape: sh_.loop.defer([this] { close(); }); return true;
      case XKB_KEY_Down: move_grid(0, 1); return true;
      case XKB_KEY_Up: move_grid(0, -1); return true;
      case XKB_KEY_Right: move_grid(1, 0); return true;
      case XKB_KEY_Left: move_grid(-1, 0); return true;
      case XKB_KEY_Tab: set_category((cat_ + 1) % kNumCats); return true;
      case XKB_KEY_ISO_Left_Tab: set_category((cat_ + kNumCats - 1) % kNumCats); return true;
      case XKB_KEY_Page_Down: move_grid(0, 3); return true;
      case XKB_KEY_Page_Up: move_grid(0, -3); return true;
      case XKB_KEY_n: case XKB_KEY_j: if (e.ctrl) { move_grid(0, 1); return true; } break;
      case XKB_KEY_p: case XKB_KEY_k: if (e.ctrl) { move_grid(0, -1); return true; } break;
      case XKB_KEY_l: if (e.ctrl) { move_grid(1, 0); return true; } break;
      case XKB_KEY_h: if (e.ctrl) { move_grid(-1, 0); return true; } break;
      default: break;
    }
    return false;
  };
  card_->on_mapped = [this] {
    if (card_ && sh_.cfg.blur) {
      const float p = sh_.ds.shadow_pad;
      card_->set_blur_rounded({p, p, float(card_->lw()) - 2 * p, float(card_->lh()) - 2 * p}, sh_.ds.r_lg);
    }
    if (card_) sh_.fade(card_.get(), true);
  };
  card_->set_fx(0, 10);
  card_->create(s);
  cat_ = 0;
  rebuild_sidebar();
  set_query("");
}

void Launcher::destroy() {
  if (card_) sh_.unfade(card_.get());
  field_ = nullptr;
  grid_ = side_ = nullptr;
  footer_ = nullptr;
  card_.reset();
  catcher_.reset();
  items_.clear();
  rows_.clear();
  closing_ = false;
  sh_.apps.save_usage(sh_.paths.user_data + "/usage.txt");
  sh_.backdrop_sync();
}

void Launcher::close() {
  if (!card_ || closing_) return;
  closing_ = true;
  catcher_.reset();  // input goes straight through while fading out
  sh_.backdrop_sync();
  sh_.fade(card_.get(), false, [this] { sh_.loop.defer([this] { destroy(); }); });
}

void Launcher::set_category(int c) {
  cat_ = c;
  if (!query_.empty() && field_) field_->set_text("");
  query_.clear();
  shell_cmd_ = false;
  rebuild_sidebar();
  rebuild_items();
}

void Launcher::set_query(const std::string& q) {
  query_ = q;
  shell_cmd_ = !q.empty() && q[0] == '>';
  if (field_ && field_->text() != q) field_->set_text(q);
  rebuild_items();
}

void Launcher::rebuild_sidebar() {
  if (!side_) return;
  const Theme& th = sh_.theme;
  const Tokens& ds = sh_.ds;
  side_->clear_kids();
  side_->adopt(std::make_unique<Label>("APPLICATIONS", ds.caption, th.text_dim));
  side_->adopt(std::make_unique<Spacer>(ds.sp1));
  for (int i = 0; i < kNumCats; ++i) {
    auto b = std::make_unique<Button>(true, ds.sp3);
    b->set_pad(ds.sp3, ds.sp2 + 1);
    b->radius = ds.r_sm;
    b->stretch = true;
    b->hover_bg = th.text.with_alpha(ds.hover_alpha);
    b->active_bg = th.accent.with_alpha(0.18f);
    b->active = i == cat_ && query_.empty();
    const Color c = b->active ? th.accent : th.text_dim;
    b->add(std::make_unique<IconW>(kCats[i].icon, ds.ic_md, c));
    auto l = std::make_unique<Label>(kCats[i].name, ds.body_b, b->active ? th.text : th.text_dim);
    l->flex = 1;
    b->adopt(std::move(l));
    b->on_click = [this, i] { set_category(i); };
    side_->adopt(std::move(b));
  }
  if (card_) card_->request_layout();
}

void Launcher::rebuild_items() {
  items_.clear();
  rows_.clear();
  sel_ = 0;
  row0_ = 0;
  auto push_section = [&](const std::string& title, const std::vector<size_t>& v) {
    if (v.empty()) return;
    if (!title.empty()) rows_.push_back({true, title, 0, 0});
    for (size_t k = 0; k < v.size(); k += size_t(cols_)) {
      Row r;
      r.first = int(items_.size()) + int(k);
      r.count = int(std::min<size_t>(size_t(cols_), v.size() - k));
      rows_.push_back(r);
    }
    items_.insert(items_.end(), v.begin(), v.end());
  };
  // note: items_ grows inside push_section after r.first was computed from the pre-insert size, which is correct.
  const auto& all = sh_.apps.list();
  if (shell_cmd_) {
    // nothing to list
  } else if (!query_.empty()) {
    push_section("Results", sh_.apps.search(query_, 60));
  } else if (cat_ == 0) {
    std::vector<size_t> fav, rec;
    for (auto& id : sh_.cfg.dock_pinned)
      if (const AppEntry* a = sh_.apps.find(id)) fav.push_back(size_t(a - all.data()));
    std::vector<std::pair<int, size_t>> used;
    for (size_t i = 0; i < all.size(); ++i)
      if (int u = sh_.apps.usage(all[i].id); u > 0 && std::find(fav.begin(), fav.end(), i) == fav.end()) used.emplace_back(u, i);
    std::stable_sort(used.begin(), used.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < used.size() && rec.size() < size_t(cols_) * 2; ++i) rec.push_back(used[i].second);
    if (fav.empty() && rec.empty()) {
      auto s = sh_.apps.search("", size_t(cols_) * 3);
      push_section("Suggested", s);
    } else {
      push_section("Favorites", fav);
      push_section("Recent", rec);
    }
  } else {
    std::vector<size_t> v;
    for (size_t i = 0; i < all.size(); ++i)
      if (cat_ == 1 || Apps::category_of(all[i]) == kCats[cat_].name) v.push_back(i);
    std::stable_sort(v.begin(), v.end(), [&](size_t a, size_t b) { return lower(all[a].name) < lower(all[b].name); });
    push_section("", v);
  }
  rebuild_sidebar();
  rebuild_grid();
}

int Launcher::row_of(int item) const {
  for (size_t i = 0; i < rows_.size(); ++i)
    if (!rows_[i].header && item >= rows_[i].first && item < rows_[i].first + rows_[i].count) return int(i);
  return -1;
}

void Launcher::ensure_visible() {
  const int r = row_of(sel_);
  if (r < 0) return;
  const float budget = sh_.ds.launcher_h - 120;
  auto fits = [&](int from) {
    float h = 0;
    for (int i = from; i <= r; ++i) h += (rows_[size_t(i)].header ? kHeaderH : kTileH) + kGap;
    return h - kGap <= budget;
  };
  if (r < row0_) row0_ = r;
  while (row0_ < r && !fits(row0_)) ++row0_;
  // show the section header above the first row of a section
  if (row0_ == r && r > 0 && rows_[size_t(r - 1)].header) row0_ = r - 1;
}

void Launcher::move_grid(int dx, int dy) {
  const int n = int(items_.size());
  if (n == 0) return;
  if (dx) sel_ = std::clamp(sel_ + dx, 0, n - 1);
  while (dy != 0) {
    int r = row_of(sel_);
    if (r < 0) break;
    const int col = sel_ - rows_[size_t(r)].first;
    int t = r + (dy > 0 ? 1 : -1);
    while (t >= 0 && t < int(rows_.size()) && rows_[size_t(t)].header) t += dy > 0 ? 1 : -1;
    if (t < 0 || t >= int(rows_.size())) break;
    sel_ = rows_[size_t(t)].first + std::min(col, rows_[size_t(t)].count - 1);
    dy += dy > 0 ? -1 : 1;
  }
  rebuild_grid();
}

void Launcher::move_selection(int d) { move_grid(0, d); }

void Launcher::rebuild_grid() {
  if (!grid_) return;
  const Theme& th = sh_.theme;
  const Tokens& ds = sh_.ds;
  grid_->clear_kids();
  if (shell_cmd_) {
    auto r = std::make_unique<Box>(true, ds.sp3);
    r->set_pad(ds.sp3, ds.sp3);
    r->bg = th.accent.with_alpha(0.16f);
    r->radius = ds.r_sm;
    r->add(std::make_unique<IconW>(Icon::Play, ds.ic_md, th.accent));
    r->add(std::make_unique<Label>("Run  " + trim(query_.substr(1)), ds.title, th.text));
    grid_->adopt(std::move(r));
  } else if (items_.empty()) {
    grid_->adopt(std::make_unique<Label>(query_.empty() ? "No applications in this category" : "No match for “" + query_ + "”", ds.body, th.text_dim));
  } else {
    ensure_visible();
    float used = 0;
    const float budget = ds.launcher_h - 120;
    const float tile_w = 112;
    for (size_t ri = size_t(row0_); ri < rows_.size(); ++ri) {
      const Row& r = rows_[ri];
      const float h = r.header ? kHeaderH : kTileH;
      if (used + h > budget + 0.5f) break;
      used += h + kGap;
      if (r.header) {
        auto l = std::make_unique<Label>(r.text, ds.label, th.text_dim);
        auto b = std::make_unique<Box>(true, 0);
        b->set_pad(ds.sp1, 0);
        b->min_h = kHeaderH;
        b->adopt(std::move(l));
        grid_->adopt(std::move(b));
        continue;
      }
      auto row = std::make_unique<Box>(true, kGap);
      row->cross_start = true;
      for (int k = 0; k < r.count; ++k) {
        const int idx = r.first + k;
        const AppEntry& a = sh_.apps.list()[items_[size_t(idx)]];
        auto b = std::make_unique<Button>(false, ds.sp1);
        b->set_pad(ds.sp1, ds.sp2);
        b->min_w = tile_w;
        b->min_h = kTileH;
        b->radius = ds.r_md;
        b->hover_bg = th.text.with_alpha(ds.hover_alpha);
        b->active = idx == sel_;
        b->active_bg = th.accent.with_alpha(0.20f);
        b->border_w = 1;
        if (b->active) b->border = th.accent.with_alpha(0.45f);
        b->center_main = true;
        b->add(std::make_unique<AppIconW>(sh_, a.icon, a.name, ds.ic_app_lg));
        auto lab = std::make_unique<Label>(a.name, ds.label, b->active ? th.text : th.text.with_alpha(0.88f));
        lab->max_w = tile_w - 12;
        b->adopt(std::move(lab));
        b->on_click = [this, idx] {
          sel_ = idx;
          launch_selected();
        };
        row->adopt(std::move(b));
      }
      grid_->adopt(std::move(row));
    }
  }
  if (footer_) footer_->set_text(shell_cmd_ ? "⏎ run command     Esc close" : "↑ ↓ ← → navigate     ⏎ open     Tab category     Esc close");
  if (card_) card_->request_layout();
}

void Launcher::launch_selected() {
  if (shell_cmd_) {
    std::string cmd = trim(query_.substr(1));
    if (!cmd.empty()) Apps::spawn_shell("exec " + cmd);
    sh_.loop.defer([this] { close(); });
    return;
  }
  if (items_.empty() || sel_ >= int(items_.size())) return;
  const AppEntry a = sh_.apps.list()[items_[size_t(sel_)]];
  sh_.apps.bump_usage(a.id);
  if (!Apps::launch(a, sh_.cfg.terminal)) LOGW("launcher", "failed to start %s (%s)", a.name.c_str(), a.exec.c_str());
  sh_.loop.defer([this] { close(); });
}

}  // namespace ps
