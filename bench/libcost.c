// SPDX-License-Identifier: MIT
// Resident-memory probe: initialise ONE library, do one representative operation, print own PSS/RSS.
// Built several times with -DPROBE_NULL / _CAIRO / _PANGO / _RSVG / _SYSTEMD / _PULSE (see CMakeLists.txt).
// Incremental cost of a dependency = PSS(probe) - PSS(null). Output: one JSON line.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(PROBE_CAIRO) || defined(PROBE_PANGO) || defined(PROBE_RSVG)
#include <cairo/cairo.h>
#endif
#if defined(PROBE_PANGO)
#include <pango/pangocairo.h>
#endif
#if defined(PROBE_RSVG)
#include <librsvg/rsvg.h>
#endif
#if defined(PROBE_SYSTEMD)
#include <systemd/sd-bus.h>
#endif
#if defined(PROBE_PULSE)
#include <pulse/pulseaudio.h>
#endif
#if defined(PROBE_PIPEWIRE)
#include <pipewire/pipewire.h>
#endif

#if defined(PROBE_PIPEWIRE)
static struct pw_main_loop* g_pw_loop;
static void pw_on_done(void* data, uint32_t id, int seq) {
  (void)data; (void)id; (void)seq;
  pw_main_loop_quit(g_pw_loop);
}
static const struct pw_core_events pw_core_ev = {.version = PW_VERSION_CORE_EVENTS, .done = pw_on_done};
#endif

typedef struct {
  long rss, pss, priv, pss_anon, pss_file;
} Mem;

static Mem mem_now(void) {
  Mem m = {0};
  FILE* f = fopen("/proc/self/smaps_rollup", "r");
  if (!f) return m;
  char line[256];
  long priv_clean = 0, priv_dirty = 0;
  while (fgets(line, sizeof line, f)) {
    long v;
    if (sscanf(line, "Rss: %ld", &v) == 1) m.rss = v;
    else if (sscanf(line, "Pss: %ld", &v) == 1) m.pss = v;
    else if (sscanf(line, "Pss_Anon: %ld", &v) == 1) m.pss_anon = v;
    else if (sscanf(line, "Pss_File: %ld", &v) == 1) m.pss_file = v;
    else if (sscanf(line, "Private_Clean: %ld", &v) == 1) priv_clean = v;
    else if (sscanf(line, "Private_Dirty: %ld", &v) == 1) priv_dirty = v;
  }
  fclose(f);
  m.priv = priv_clean + priv_dirty;
  return m;
}

int main(void) {
  const char* what = "null";
  const char* note = "";
#if defined(PROBE_CAIRO)
  what = "cairo";
  cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1366, 34);
  cairo_t* cr = cairo_create(s);
  cairo_arc(cr, 20, 17, 12, 0, 6.2831853);
  cairo_set_source_rgba(cr, 1, 0.5, 0.3, 1);
  cairo_fill(cr);
  cairo_surface_flush(s);
  note = "image surface 1366x34 (0.18 MB) + one arc fill";
#elif defined(PROBE_PANGO)
  what = "pango";
  cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1366, 34);
  cairo_t* cr = cairo_create(s);
  PangoLayout* l = pango_cairo_create_layout(cr);
  PangoFontDescription* fd = pango_font_description_from_string("Sans 10");
  pango_layout_set_font_description(l, fd);
  pango_layout_set_text(l, "Thu 03 Dec  17:33   CPU 07%  BAT 87%", -1);
  pango_cairo_update_layout(cr, l);
  cairo_set_source_rgba(cr, 1, 1, 1, 1);
  pango_cairo_show_layout(cr, l);
  cairo_surface_flush(s);
  note = "pangocairo layout + render one string (fontconfig + font load + shaping included)";
#elif defined(PROBE_RSVG)
  what = "rsvg";
  static const char svg[] =
      "<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24' viewBox='0 0 24 24'>"
      "<circle cx='12' cy='12' r='10' fill='#ff7b45'/><path d='M4 12h16' stroke='#fff' stroke-width='2'/></svg>";
  GError* err = NULL;
  RsvgHandle* h = rsvg_handle_new_from_data((const guint8*)svg, sizeof svg - 1, &err);
  cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 24, 24);
  cairo_t* cr = cairo_create(s);
  RsvgRectangle vp = {0, 0, 24, 24};
  if (h) rsvg_handle_render_document(h, cr, &vp, &err);
  cairo_surface_flush(s);
  note = err ? "rsvg error" : "librsvg: parse + render one 24x24 SVG icon";
#elif defined(PROBE_SYSTEMD)
  what = "systemd";
  sd_bus* bus = NULL;
  int r = sd_bus_open_user(&bus);
  note = r >= 0 ? "libsystemd: sd_bus_open_user() connected to a session bus" : "libsystemd: no session bus in this env (library + sd_bus_new only)";
  if (r < 0) {
    sd_bus_new(&bus);
  }
#elif defined(PROBE_PIPEWIRE)
  what = "pipewire";
  pw_init(NULL, NULL);
  g_pw_loop = pw_main_loop_new(NULL);
  struct pw_context* pctx = pw_context_new(pw_main_loop_get_loop(g_pw_loop), NULL, 0);
  struct pw_core* core = pw_context_connect(pctx, NULL, 0);
  if (core) {
    struct spa_hook core_listener;
    pw_core_add_listener(core, &core_listener, &pw_core_ev, NULL);
    struct pw_registry* reg = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
    (void)reg;
    pw_core_sync(core, PW_ID_CORE, 0);
    pw_main_loop_run(g_pw_loop);
    note = "libpipewire: connected to a daemon, registry bound, one core roundtrip";
  } else {
    note = "libpipewire: context created but NO daemon reachable";
  }
#elif defined(PROBE_PULSE)
  what = "pulse";
  pa_mainloop* ml = pa_mainloop_new();
  pa_context* ctx = pa_context_new(pa_mainloop_get_api(ml), "pokebench");
  (void)ctx;
  note = "libpulse: mainloop + context created (not connected: no server in sandbox)";
#endif
  Mem m = mem_now();
  printf("{\"probe\":\"%s\",\"rss_kb\":%ld,\"pss_kb\":%ld,\"private_kb\":%ld,\"pss_anon_kb\":%ld,\"pss_file_kb\":%ld,\"note\":\"%s\"}\n",
         what, m.rss, m.pss, m.priv, m.pss_anon, m.pss_file, note);
  return 0;
}
