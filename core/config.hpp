// SPDX-License-Identifier: MIT
#pragma once
#include <set>
#include <string>
#include <vector>

#include "core/util.hpp"

namespace ps {

// Design tokens (Phase 2). Everything the UI draws comes from here; nothing is hard-coded in widgets.
struct Theme {
  std::string name = "catppuccin-mocha";
  bool dark = true;
  Color bg{0.07f, 0.08f, 0.11f, 0.90f};       // bars, panels
  Color surface{0.11f, 0.12f, 0.17f, 1};      // cards inside panels
  Color surface_hi{0.16f, 0.17f, 0.24f, 1};   // hover / pressed
  Color border{1, 1, 1, 0.08f};
  Color text{0.92f, 0.93f, 0.96f, 1};
  Color text_dim{0.60f, 0.63f, 0.72f, 1};
  Color accent{0.706f, 0.745f, 0.996f, 1};
  Color accent_fg{0.118f, 0.118f, 0.180f, 1};
  Color ok{0.45f, 0.82f, 0.50f, 1};
  Color warn{0.98f, 0.80f, 0.30f, 1};
  Color danger{0.95f, 0.38f, 0.38f, 1};
  float radius = 12;        // cards
  float radius_small = 8;   // chips
  float unit = 4;           // spacing unit in logical px
  float border_w = 1;
  std::string font_ui = "Inter";
  float font_size = 13;     // logical px
  std::string wallpaper;    // optional default wallpaper path (relative to theme file's dir or absolute)
  std::string sprite_pack = "sprigs";
};

struct BarSpec {
  std::string id;
  std::string edge = "top";         // top|bottom|left|right
  int thickness = 36;               // logical px (height for horizontal bars, width for vertical)
  int margin[4] = {0, 0, 0, 0};     // top,right,bottom,left
  std::string length = "full";      // full | auto
  std::string align = "center";     // for auto length: start|center|end
  std::string style = "flat";       // flat | pill
  bool exclusive = true;
  float radius = -1;                // <0 => derive from style
  std::vector<std::string> start, center, end;
};

struct Layout {
  std::string id, title;
  std::vector<BarSpec> bars;
};

struct Config {
  std::string theme = "catppuccin-mocha";
  std::string layout = "capsule";
  std::string wallpaper;            // empty => theme default
  bool wallpaper_enabled = true;
  bool blur = true;
  bool sprite_animation = true;
  int sprite_period_ms = 1200;
  int toast_timeout_ms = 6000;
  int osd_timeout_ms = 1400;
  std::string time_format = "%H:%M";
  std::string date_format = "%a %d %b";
  std::vector<std::string> dock_pinned;   // desktop ids ("firefox", "foot")
  std::string terminal = "foot";
  std::string compositor = "auto";  // auto | niri | hyprland
  std::string lock_service = "pokeshell";  // PAM service name
  int idle_lock_s = 0;                     // 0 = off
  std::vector<std::string> launcher_extra_dirs;
  // --- appearance overrides, normally written by the settings app into state.toml -------------------------------
  std::string accent;                      // "#rrggbb" or "" = use the theme's accent
  float radius = -1;                       // corner radius in px, <0 = theme default
  float opacity = -1;                      // bar/panel background opacity 0.3..1, <0 = theme default
  std::string ws_style = "roman";          // roman | pills (arabic) | pixel
  std::string icon_theme;                  // "" = follow the GTK icon theme
  std::vector<std::string> hidden_modules; // module names removed from every bar
  float font_scale = 1;                    // global text scale 0.8..1.4
  float anim_speed = 1;                    // 0 = animations off, 1 = normal, up to 3
  float bar_scale = 1;                     // bar thickness multiplier
  float panel_scale = 1;                   // launcher / control center / toast size multiplier
  bool shadows = true;
  int backdrop_blur = 60;                  // 0..100: blur of the wallpaper behind open overlays
  int backdrop_dim = 35;                   // 0..100: darkening of that backdrop
  int backdrop_tint = 0;                   // 0..100: accent tint strength
  // keys the settings app has written; only these are serialized, so hand-written config.toml values survive
  std::set<std::string> gui_keys;
  bool module_hidden(const std::string& m) const {
    for (auto& h : hidden_modules)
      if (h == m) return true;
    return false;
  }
};

// Applies accent/radius/opacity overrides on top of a loaded theme (keeps contrast: accent_fg is recomputed).
void apply_theme_overrides(Theme& th, const Config& c);

struct Paths {
  std::string user_cfg;    // ~/.config/pokeshell
  std::string user_data;   // ~/.local/share/pokeshell
  std::string state_file;  // ~/.local/state/pokeshell/state.toml
  std::vector<std::string> data_dirs;  // search order: user_cfg, user_data, POKESHELL_DATA, /usr/local/share, /usr/share
  std::string find(const std::string& rel) const;                 // first existing, "" if none
  std::vector<std::string> list_names(const std::string& subdir, const std::string& ext) const;
};
Paths default_paths();

// Parsing is separated from file IO so tests feed strings. All return false + err on a syntax error; semantic problems
// (bad colour, unknown key) are warnings and fall back to defaults, because a shell must never refuse to start.
bool parse_config(const std::string& toml, Config& out, std::string& err);
bool parse_theme(const std::string& toml, Theme& out, std::string& err);
bool parse_layout(const std::string& toml, Layout& out, std::string& err);
bool parse_state(const std::string& toml, Config& cfg_overlay, bool& dnd, std::string& err);
std::string serialize_state(const Config& c, bool dnd);

Config load_config(const Paths& p);
Theme load_theme(const Paths& p, const std::string& name);
Layout load_layout(const Paths& p, const std::string& id);
Theme builtin_theme();
Layout builtin_layout(const std::string& id);

}  // namespace ps
