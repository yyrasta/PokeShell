// SPDX-License-Identifier: MIT
// gtk4_bar: the same benchmark scene as wl_cairo_bar, built the way a GTK4 shell would build it
// (widgets + CSS + gtk4-layer-shell). Plain GtkWindow + GMainLoop, no GtkApplication (so no D-Bus registration).
//
//   gtk4_bar --mode bar|island|panel|full [--anim-fps N] [--out-w W]
//
// Run with GSK_RENDERER=cairo for a software render path that exists in a GPU-less sandbox. The default (GL/Vulkan)
// renderer cannot be measured meaningfully in a headless CI box; see bench/README.md.
//
// stdout protocol (same as wl_cairo_bar): COMMIT <realtime_ns>, READY <realtime_ns>, COMMITS <n> on SIGUSR1,
// RENDERER <type>. "commit" here = first GdkFrameClock::after-paint after map (within ~1 frame of the real commit).
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <gtk4-layer-shell.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint64_t ns_realtime(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

typedef struct {
  const char *mode;
  int anim_fps;
  int out_w;
  gboolean island, full, panel;
  gboolean first;
  unsigned long frames;
  int sprite_frame;
  GtkWidget *sprite_da;
  GtkWidget *fixed, *card;
  gint64 t0_us;
  GMainLoop *loop;
  cairo_surface_t *sprite[2];
} App;
static App A;

static const char *SPRITE_A[12] = {"....oooo....", "..oooooooo..", ".oooooooooo.", ".ooWKooWKoo.", ".oooooooooo.", ".ooooRRoooo.",
                                   ".oooooooooo.", "..oooooooo..", "..o.oooo.o..", "..o..oo..o..", "............", "............"};
static const char *SPRITE_B[12] = {"....oooo....", "..oooooooo..", ".oooooooooo.", ".oKKooKKooo.", ".oooooooooo.", ".ooooRRoooo.",
                                   ".oooooooooo.", "..oooooooo..", ".o..oooo..o.", "....oooo....", "............", "............"};

static cairo_surface_t *make_sprite(const char **rows) {
  cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 12, 12);
  uint32_t *px = (uint32_t *)cairo_image_surface_get_data(s);
  int stride = cairo_image_surface_get_stride(s) / 4;
  for (int y = 0; y < 12; ++y)
    for (int x = 0; x < 12; ++x) {
      uint32_t c = 0;
      switch (rows[y][x]) {
        case 'o': c = 0xff5aa469; break;
        case 'W': c = 0xfff4f4f4; break;
        case 'K': c = 0xff1a1a1a; break;
        case 'R': c = 0xffe06070; break;
        default: break;
      }
      px[y * stride + x] = c;
    }
  cairo_surface_mark_dirty(s);
  return s;
}

static void draw_sprite(GtkDrawingArea *da, cairo_t *cr, int w, int h, gpointer data) {
  (void)da; (void)data; (void)w; (void)h;
  cairo_scale(cr, 2, 2);  // 12x12 art -> 24x24 logical px, nearest neighbour
  cairo_set_source_surface(cr, A.sprite[A.sprite_frame], 0, 0);
  cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
  cairo_paint(cr);
}

static const char *CSS =
    "window.pokebench { background: transparent; }\n"
    ".bar { background: rgba(15,20,31,0.88); border: 1px solid rgba(255,255,255,0.08); }\n"
    ".island { background: rgba(15,20,31,0.88); border: 1px solid rgba(255,255,255,0.08); border-radius: 20px; }\n"
    ".ws { background: rgba(255,255,255,0.10); border-radius: 7px; color: #e8edf7; font-size: 10pt; }\n"
    ".ws.active { background: #ff7b45; color: #0f0f0f; }\n"
    ".txt { color: #e8edf7; font-size: 10pt; }\n"
    ".dim { color: #9ea8bd; font-size: 10pt; }\n"
    ".card { background: rgba(18,23,33,0.92); border: 1px solid rgba(255,255,255,0.10); border-radius: 16px; margin: 4px; padding: 8px 16px; }\n"
    ".title { font-weight: bold; font-size: 11pt; color: #f2f5ff; }\n"
    ".dot { border-radius: 11px; min-width: 22px; min-height: 22px; }\n"
    ".d0 { background: #ff7b45; } .d1 { background: #4da6ff; } .d2 { background: #66cc73; }\n"
    ".d3 { background: #ffd940; } .d4 { background: #bf80ff; } .d5 { background: #80808f; }\n"
    "switch:checked { background: #ff7b45; }\n";

static GtkWidget *label(const char *text, const char *cls) {
  GtkWidget *l = gtk_label_new(text);
  gtk_widget_add_css_class(l, cls);
  return l;
}

static GtkWidget *build_bar(int h) {
  GtkWidget *cb = gtk_center_box_new();
  gtk_widget_add_css_class(cb, A.island ? "island" : "bar");
  gtk_widget_set_size_request(cb, A.island ? 640 : -1, h);
  if (A.full) gtk_widget_set_valign(cb, GTK_ALIGN_START);

  GtkWidget *start = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_margin_start(start, 10);
  gtk_widget_set_margin_top(start, 5);
  gtk_widget_set_margin_bottom(start, 5);
  for (int i = 0; i < 5; ++i) {
    char num[2] = {(char)('1' + i), 0};
    GtkWidget *l = label(num, "ws");
    if (i == 1) gtk_widget_add_css_class(l, "active");
    gtk_widget_set_size_request(l, 26, h - 10);
    gtk_box_append(GTK_BOX(start), l);
  }
  A.sprite_da = gtk_drawing_area_new();
  gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(A.sprite_da), 24);
  gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(A.sprite_da), 24);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(A.sprite_da), draw_sprite, NULL, NULL);
  gtk_widget_set_valign(A.sprite_da, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(start), A.sprite_da);

  GtkWidget *clock = label("Thu 03 Dec  17:33", "txt");
  GtkWidget *right = label("CPU 07%   BAT 87%   VOL 40%", "txt");
  gtk_widget_set_margin_end(right, 14);
  gtk_center_box_set_start_widget(GTK_CENTER_BOX(cb), start);
  gtk_center_box_set_center_widget(GTK_CENTER_BOX(cb), clock);
  gtk_center_box_set_end_widget(GTK_CENTER_BOX(cb), right);
  return cb;
}

static GtkWidget *build_panel(void) {
  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_add_css_class(card, "card");
  gtk_widget_set_size_request(card, 412, 512);
  GtkWidget *title = label("Control Center", "title");
  gtk_widget_set_halign(title, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), title);
  static const char *labels[12] = {"Wi-Fi", "Bluetooth", "Brightness", "Volume", "Night light", "Do not disturb",
                                   "Power profile", "Media", "Battery", "Display", "Keyboard", "Lock"};
  static const char *values[12] = {"HomeNet", "Off", "62%", "40%", "Off", "On", "Balanced", "Paused", "87%", "1920x1080", "us", "-"};
  for (int i = 0; i < 12; ++i) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    char cls[8];
    snprintf(cls, sizeof cls, "d%d", i % 6);
    gtk_widget_add_css_class(dot, "dot");
    gtk_widget_add_css_class(dot, cls);
    gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);
    GtkWidget *name = label(labels[i], "txt");
    gtk_widget_set_hexpand(name, TRUE);
    gtk_widget_set_halign(name, GTK_ALIGN_START);
    GtkWidget *val = label(values[i], "dim");
    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), (i % 3) != 1);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), dot);
    gtk_box_append(GTK_BOX(row), name);
    gtk_box_append(GTK_BOX(row), val);
    gtk_box_append(GTK_BOX(row), sw);
    gtk_box_append(GTK_BOX(card), row);
  }
  return card;
}

static void on_after_paint(GdkFrameClock *fc, gpointer d) {
  (void)fc; (void)d;
  ++A.frames;
  if (!A.first) {
    A.first = TRUE;
    uint64_t t = ns_realtime();
    printf("COMMIT %llu\nREADY %llu\n", (unsigned long long)t, (unsigned long long)t);
    fflush(stdout);
  }
}

static void on_map(GtkWidget *w, gpointer d) {
  (void)d;
  GdkFrameClock *fc = gtk_widget_get_frame_clock(w);
  g_signal_connect(fc, "after-paint", G_CALLBACK(on_after_paint), NULL);
  GskRenderer *r = gtk_native_get_renderer(GTK_NATIVE(w));
  printf("RENDERER %s\n", r ? G_OBJECT_TYPE_NAME(r) : "none");
  fflush(stdout);
}

static void on_realize(GtkWidget *w, gpointer d) {
  (void)d;
  if (!A.full) return;
  GdkSurface *s = gtk_native_get_surface(GTK_NATIVE(w));
  cairo_region_t *r = cairo_region_create();  // empty input region: click-through, like the full-screen drawer window
  gdk_surface_set_input_region(s, r);
  cairo_region_destroy(r);
}

static gboolean sprite_tick(gpointer d) {
  (void)d;
  A.sprite_frame ^= 1;
  gtk_widget_queue_draw(A.sprite_da);
  return G_SOURCE_CONTINUE;
}

static gboolean panel_tick(GtkWidget *w, GdkFrameClock *fc, gpointer d) {
  (void)w; (void)d;
  double t_ms = (double)(gdk_frame_clock_get_frame_time(fc) - A.t0_us) / 1000.0;
  double ph = fmod(t_ms, 1400.0) / 1400.0;
  double tri = ph < 0.5 ? ph * 2.0 : (1.0 - ph) * 2.0;
  double e = 1.0 - pow(1.0 - tri, 3.0);
  gtk_fixed_move(GTK_FIXED(A.fixed), A.card, round((1.0 - e) * 60.0), 0);
  gtk_widget_set_opacity(A.card, e);
  return G_SOURCE_CONTINUE;
}

static gboolean on_usr1(gpointer d) {
  (void)d;
  printf("COMMITS %lu\n", A.frames);
  fflush(stdout);
  return G_SOURCE_CONTINUE;
}
static gboolean on_term(gpointer d) {
  (void)d;
  g_main_loop_quit(A.loop);
  return G_SOURCE_REMOVE;
}

int main(int argc, char **argv) {
  A.mode = "bar";
  A.out_w = 1366;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--mode") && i + 1 < argc) A.mode = argv[++i];
    else if (!strcmp(argv[i], "--anim-fps") && i + 1 < argc) A.anim_fps = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--out-w") && i + 1 < argc) A.out_w = atoi(argv[++i]);
    else { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
  }
  A.island = !strcmp(A.mode, "island");
  A.full = !strcmp(A.mode, "full");
  A.panel = !strcmp(A.mode, "panel");
  if (!A.island && !A.full && !A.panel && strcmp(A.mode, "bar")) { fprintf(stderr, "unknown mode %s\n", A.mode); return 2; }

  if (!gtk_init_check()) { fprintf(stderr, "gtk_init_check failed (no display?)\n"); return 2; }
  A.sprite[0] = make_sprite(SPRITE_A);
  A.sprite[1] = make_sprite(SPRITE_B);
  A.loop = g_main_loop_new(NULL, FALSE);

  GtkCssProvider *css = gtk_css_provider_new();
  gtk_css_provider_load_from_string(css, CSS);
  gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

  GtkWidget *win = gtk_window_new();
  gtk_widget_add_css_class(win, "pokebench");
  gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
  gtk_window_set_title(GTK_WINDOW(win), "pokeshell-bench-gtk4");

  gtk_layer_init_for_window(GTK_WINDOW(win));
  gtk_layer_set_namespace(GTK_WINDOW(win), "pokeshell-bench-gtk4");
  gtk_layer_set_layer(GTK_WINDOW(win), GTK_LAYER_SHELL_LAYER_TOP);
  gtk_layer_set_keyboard_mode(GTK_WINDOW(win), GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);

  if (!strcmp(A.mode, "bar")) {
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_RIGHT, TRUE);
    gtk_layer_set_exclusive_zone(GTK_WINDOW(win), 34);
    gtk_window_set_default_size(GTK_WINDOW(win), 0, 34);
    gtk_window_set_child(GTK_WINDOW(win), build_bar(34));
  } else if (A.island) {
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_margin(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_TOP, 8);
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 40);
    gtk_window_set_child(GTK_WINDOW(win), build_bar(40));
  } else if (A.panel) {
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
    gtk_layer_set_margin(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_TOP, 8);
    gtk_layer_set_margin(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_LEFT, 8);
    gtk_window_set_default_size(GTK_WINDOW(win), 420, 520);
    A.fixed = gtk_fixed_new();
    A.card = build_panel();
    gtk_fixed_put(GTK_FIXED(A.fixed), A.card, 0, 0);
    gtk_window_set_child(GTK_WINDOW(win), A.fixed);
    if (A.anim_fps > 0) {
      A.t0_us = g_get_monotonic_time();
      gtk_widget_add_tick_callback(A.card, panel_tick, NULL, NULL);
    }
  } else {  // full
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_BOTTOM, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_RIGHT, TRUE);
    gtk_layer_set_exclusive_zone(GTK_WINDOW(win), -1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *filler = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(filler, TRUE);
    gtk_box_append(GTK_BOX(box), build_bar(34));
    gtk_box_append(GTK_BOX(box), filler);
    gtk_window_set_child(GTK_WINDOW(win), box);
  }

  if (A.anim_fps > 0 && !A.panel) g_timeout_add(1000 / A.anim_fps, sprite_tick, NULL);

  g_signal_connect(win, "realize", G_CALLBACK(on_realize), NULL);
  g_signal_connect(win, "map", G_CALLBACK(on_map), NULL);
  g_unix_signal_add(SIGUSR1, on_usr1, NULL);
  g_unix_signal_add(SIGTERM, on_term, NULL);
  g_unix_signal_add(SIGINT, on_term, NULL);
  gtk_window_present(GTK_WINDOW(win));
  g_main_loop_run(A.loop);
  return 0;
}
