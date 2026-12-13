// SPDX-License-Identifier: MIT
#include "core/config.hpp"
#include "core/scale.hpp"

#include <sys/stat.h>

#include <dirent.h>

#include <algorithm>
#include <set>
#include <sstream>
#include <toml++/toml.hpp>

namespace ps {
namespace {

void get_color(const toml::table& t, const char* key, Color& c) {
  if (auto v = t[key].value<std::string>()) {
    Color tmp;
    if (tmp.parse(*v)) c = tmp;
    else LOGW("theme", "bad colour for '%s': %s", key, v->c_str());
  }
}
template <class T>
void get(const toml::table& t, const char* key, T& out) {
  if (auto v = t[key].template value<T>()) out = *v;
}
void get_strs(const toml::table& t, const char* key, std::vector<std::string>& out) {
  if (auto* a = t[key].as_array()) {
    out.clear();
    for (auto& e : *a)
      if (auto s = e.value<std::string>()) out.push_back(*s);
  }
}
bool exists(const std::string& p) {
  struct stat st;
  return ::stat(p.c_str(), &st) == 0;
}

}  // namespace

Paths default_paths() {
  Paths p;
  std::string home = env_or("HOME", "/tmp");
  std::string xcfg = env_or("XDG_CONFIG_HOME", home + "/.config");
  std::string xdata = env_or("XDG_DATA_HOME", home + "/.local/share");
  std::string xstate = env_or("XDG_STATE_HOME", home + "/.local/state");
  p.user_cfg = xcfg + "/pokeshell";
  p.user_data = xdata + "/pokeshell";
  p.state_file = xstate + "/pokeshell/state.toml";
  p.data_dirs = {p.user_cfg, p.user_data};
  if (const char* d = std::getenv("POKESHELL_DATA")) p.data_dirs.push_back(d);
  p.data_dirs.push_back("/usr/local/share/pokeshell");
  p.data_dirs.push_back("/usr/share/pokeshell");
  return p;
}
std::string Paths::find(const std::string& rel) const {
  for (auto& d : data_dirs)
    if (exists(d + "/" + rel)) return d + "/" + rel;
  return "";
}
std::vector<std::string> Paths::list_names(const std::string& subdir, const std::string& ext) const {
  std::set<std::string> names;
  for (auto& d : data_dirs) {
    DIR* dir = opendir((d + "/" + subdir).c_str());
    if (!dir) continue;
    while (auto* e = readdir(dir)) {
      std::string n = e->d_name;
      if (n.size() > ext.size() && n.compare(n.size() - ext.size(), ext.size(), ext) == 0)
        names.insert(n.substr(0, n.size() - ext.size()));
    }
    closedir(dir);
  }
  return {names.begin(), names.end()};
}

bool parse_config(const std::string& src, Config& c, std::string& err) {
  toml::table t;
  try {
    t = toml::parse(src);
  } catch (const toml::parse_error& e) {
    err = e.description();
    return false;
  }
  if (auto* g = t["general"].as_table()) {
    get<std::string>(*g, "theme", c.theme);
    get<std::string>(*g, "layout", c.layout);
    get<std::string>(*g, "terminal", c.terminal);
    get<std::string>(*g, "compositor", c.compositor);
    get<std::string>(*g, "time_format", c.time_format);
    get<std::string>(*g, "date_format", c.date_format);
    get<std::string>(*g, "lock_service", c.lock_service);
    get<int>(*g, "idle_lock_s", c.idle_lock_s);
    get_strs(*g, "dock_pinned", c.dock_pinned);
    get_strs(*g, "launcher_extra_dirs", c.launcher_extra_dirs);
  }
  if (auto* w = t["wallpaper"].as_table()) {
    get<std::string>(*w, "path", c.wallpaper);
    get<bool>(*w, "enabled", c.wallpaper_enabled);
  }
  if (auto* f = t["effects"].as_table()) {
    get<bool>(*f, "blur", c.blur);
    get<bool>(*f, "sprite_animation", c.sprite_animation);
    get<int>(*f, "sprite_period_ms", c.sprite_period_ms);
  }
  if (auto* u = t["ui"].as_table()) {
    auto f = [&](const char* k, float& out) { if (auto v = (*u)[k].value<double>()) out = float(*v); };
    f("font_scale", c.font_scale); f("anim_speed", c.anim_speed); f("bar_scale", c.bar_scale);
    f("panel_scale", c.panel_scale); f("radius", c.radius); f("opacity", c.opacity);
    get<bool>(*u, "shadows", c.shadows);
    get<int>(*u, "backdrop_blur", c.backdrop_blur);
    get<int>(*u, "backdrop_dim", c.backdrop_dim);
    get<int>(*u, "backdrop_tint", c.backdrop_tint);
    get<std::string>(*u, "accent", c.accent);
    get<std::string>(*u, "workspace_style", c.ws_style);
    get<std::string>(*u, "icon_theme", c.icon_theme);
    get_strs(*u, "hidden_modules", c.hidden_modules);
  }
  if (auto* n = t["notifications"].as_table()) {
    get<int>(*n, "toast_timeout_ms", c.toast_timeout_ms);
    get<int>(*n, "osd_timeout_ms", c.osd_timeout_ms);
  }
  c.sprite_period_ms = std::clamp(c.sprite_period_ms, 250, 10000);  // never a fast timer by config accident
  c.font_scale = scale_clamp(c.font_scale, kFontScaleRange);
  c.anim_speed = std::clamp(c.anim_speed, 0.f, 3.f);
  c.bar_scale = scale_clamp(c.bar_scale, kBarScaleRange);
  c.panel_scale = scale_clamp(c.panel_scale, kPanelScaleRange);
  return true;
}

bool parse_theme(const std::string& src, Theme& th, std::string& err) {
  toml::table t;
  try {
    t = toml::parse(src);
  } catch (const toml::parse_error& e) {
    err = e.description();
    return false;
  }
  get<std::string>(t, "name", th.name);
  get<bool>(t, "dark", th.dark);
  if (auto* c = t["colors"].as_table()) {
    get_color(*c, "bg", th.bg);
    get_color(*c, "surface", th.surface);
    get_color(*c, "surface_hi", th.surface_hi);
    get_color(*c, "border", th.border);
    get_color(*c, "text", th.text);
    get_color(*c, "text_dim", th.text_dim);
    get_color(*c, "accent", th.accent);
    get_color(*c, "accent_fg", th.accent_fg);
    get_color(*c, "ok", th.ok);
    get_color(*c, "warn", th.warn);
    get_color(*c, "danger", th.danger);
  }
  auto num = [&](const char* tbl, const char* key, float& out) {
    if (auto* m = t[tbl].as_table())
      if (auto v = (*m)[key].value<double>()) out = float(*v);
  };
  num("metrics", "radius", th.radius);
  num("metrics", "radius_small", th.radius_small);
  num("metrics", "unit", th.unit);
  num("metrics", "border_w", th.border_w);
  num("fonts", "size", th.font_size);
  if (auto* f = t["fonts"].as_table()) get<std::string>(*f, "ui", th.font_ui);
  if (auto* a = t["assets"].as_table()) {
    get<std::string>(*a, "wallpaper", th.wallpaper);
    get<std::string>(*a, "sprite_pack", th.sprite_pack);
  }
  th.radius = std::clamp(th.radius, 0.f, 32.f);
  th.radius_small = std::clamp(th.radius_small, 0.f, 24.f);
  th.unit = std::clamp(th.unit, 2.f, 8.f);
  th.font_size = std::clamp(th.font_size, 9.f, 22.f);
  return true;
}

bool parse_layout(const std::string& src, Layout& l, std::string& err) {
  toml::table t;
  try {
    t = toml::parse(src);
  } catch (const toml::parse_error& e) {
    err = e.description();
    return false;
  }
  get<std::string>(t, "id", l.id);
  get<std::string>(t, "title", l.title);
  l.bars.clear();
  if (auto* arr = t["bar"].as_array()) {
    for (auto& e : *arr) {
      auto* b = e.as_table();
      if (!b) continue;
      BarSpec s;
      get<std::string>(*b, "id", s.id);
      get<std::string>(*b, "edge", s.edge);
      get<int>(*b, "thickness", s.thickness);
      get<std::string>(*b, "length", s.length);
      get<std::string>(*b, "align", s.align);
      get<std::string>(*b, "style", s.style);
      get<bool>(*b, "exclusive", s.exclusive);
      if (auto r = (*b)["radius"].value<double>()) s.radius = float(*r);
      if (auto* m = (*b)["margin"].as_array(); m && m->size() == 4)
        for (size_t i = 0; i < 4; ++i) s.margin[i] = int((*m)[i].value_or(0));
      get_strs(*b, "start", s.start);
      get_strs(*b, "center", s.center);
      get_strs(*b, "end", s.end);
      if (s.edge != "top" && s.edge != "bottom" && s.edge != "left" && s.edge != "right") s.edge = "top";
      s.thickness = std::clamp(s.thickness, 16, 128);
      if (s.id.empty()) s.id = "bar" + std::to_string(l.bars.size());
      l.bars.push_back(std::move(s));
    }
  }
  return true;
}

bool parse_state(const std::string& src, Config& c, bool& dnd, std::string& err) {
  toml::table t;
  try {
    t = toml::parse(src);
  } catch (const toml::parse_error& e) {
    err = e.description();
    return false;
  }
  get<std::string>(t, "theme", c.theme);
  get<std::string>(t, "layout", c.layout);
  get<std::string>(t, "wallpaper", c.wallpaper);
  get<bool>(t, "dnd", dnd);
  // GUI-managed keys: remembered in gui_keys so serialize_state() writes back exactly what the app set.
  auto note = [&](const char* k) { if (t.contains(k)) c.gui_keys.insert(k); };
  get<std::string>(t, "accent", c.accent); note("accent");
  if (auto v = t["radius"].value<double>()) { c.radius = float(*v); c.gui_keys.insert("radius"); }
  if (auto v = t["opacity"].value<double>()) { c.opacity = float(*v); c.gui_keys.insert("opacity"); }
  get<std::string>(t, "ws_style", c.ws_style); note("ws_style");
  get<std::string>(t, "icon_theme", c.icon_theme); note("icon_theme");
  get<std::string>(t, "terminal", c.terminal); note("terminal");
  get<std::string>(t, "time_format", c.time_format); note("time_format");
  get<std::string>(t, "date_format", c.date_format); note("date_format");
  get<bool>(t, "blur", c.blur); note("blur");
  get<bool>(t, "wallpaper_enabled", c.wallpaper_enabled); note("wallpaper_enabled");
  get<bool>(t, "sprite_animation", c.sprite_animation); note("sprite_animation");
  get<int>(t, "toast_timeout_ms", c.toast_timeout_ms); note("toast_timeout_ms");
  get<int>(t, "osd_timeout_ms", c.osd_timeout_ms); note("osd_timeout_ms");
  if (t.contains("hidden_modules")) {
    c.hidden_modules.clear();
    get_strs(t, "hidden_modules", c.hidden_modules);
    c.gui_keys.insert("hidden_modules");
  }
  for (const char* k : {"font_scale", "anim_speed", "bar_scale", "panel_scale"}) {
    if (auto v = t[k].value<double>()) {
      float* dst = std::string(k) == "font_scale" ? &c.font_scale : std::string(k) == "anim_speed" ? &c.anim_speed : std::string(k) == "bar_scale" ? &c.bar_scale : &c.panel_scale;
      *dst = float(*v);
      c.gui_keys.insert(k);
    }
  }
  get<bool>(t, "shadows", c.shadows); note("shadows");
  get<int>(t, "backdrop_blur", c.backdrop_blur); note("backdrop_blur");
  get<int>(t, "backdrop_dim", c.backdrop_dim); note("backdrop_dim");
  get<int>(t, "backdrop_tint", c.backdrop_tint); note("backdrop_tint");
  c.font_scale = scale_clamp(c.font_scale, kFontScaleRange);
  c.anim_speed = std::clamp(c.anim_speed, 0.f, 3.f);
  c.bar_scale = scale_clamp(c.bar_scale, kBarScaleRange);
  c.panel_scale = scale_clamp(c.panel_scale, kPanelScaleRange);
  c.sprite_period_ms = std::clamp(c.sprite_period_ms, 250, 10000);
  c.backdrop_blur = std::clamp(c.backdrop_blur, 0, 100);
  c.backdrop_dim = std::clamp(c.backdrop_dim, 0, 100);
  c.backdrop_tint = std::clamp(c.backdrop_tint, 0, 100);
  c.toast_timeout_ms = std::clamp(c.toast_timeout_ms, 1000, 60000);
  c.osd_timeout_ms = std::clamp(c.osd_timeout_ms, 300, 10000);
  if (c.radius >= 0) c.radius = std::clamp(c.radius, 0.f, 32.f);
  if (c.opacity >= 0) c.opacity = std::clamp(c.opacity, 0.3f, 1.f);
  if (c.ws_style != "roman" && c.ws_style != "pills" && c.ws_style != "pixel") c.ws_style = "roman";
  return true;
}

std::string serialize_state(const Config& c, bool dnd) {
  toml::table t;
  t.insert("theme", c.theme);
  t.insert("layout", c.layout);
  t.insert("wallpaper", c.wallpaper);
  t.insert("dnd", dnd);
  auto has = [&](const char* k) { return c.gui_keys.count(k) > 0; };
  if (has("accent")) t.insert("accent", c.accent);
  if (has("radius")) t.insert("radius", double(c.radius));
  if (has("opacity")) t.insert("opacity", double(c.opacity));
  if (has("ws_style")) t.insert("ws_style", c.ws_style);
  if (has("icon_theme")) t.insert("icon_theme", c.icon_theme);
  if (has("terminal")) t.insert("terminal", c.terminal);
  if (has("time_format")) t.insert("time_format", c.time_format);
  if (has("date_format")) t.insert("date_format", c.date_format);
  if (has("blur")) t.insert("blur", c.blur);
  if (has("wallpaper_enabled")) t.insert("wallpaper_enabled", c.wallpaper_enabled);
  if (has("sprite_animation")) t.insert("sprite_animation", c.sprite_animation);
  if (has("toast_timeout_ms")) t.insert("toast_timeout_ms", c.toast_timeout_ms);
  if (has("osd_timeout_ms")) t.insert("osd_timeout_ms", c.osd_timeout_ms);
  if (has("font_scale")) t.insert("font_scale", double(c.font_scale));
  if (has("anim_speed")) t.insert("anim_speed", double(c.anim_speed));
  if (has("bar_scale")) t.insert("bar_scale", double(c.bar_scale));
  if (has("panel_scale")) t.insert("panel_scale", double(c.panel_scale));
  if (has("shadows")) t.insert("shadows", c.shadows);
  if (has("backdrop_blur")) t.insert("backdrop_blur", c.backdrop_blur);
  if (has("backdrop_dim")) t.insert("backdrop_dim", c.backdrop_dim);
  if (has("backdrop_tint")) t.insert("backdrop_tint", c.backdrop_tint);
  if (has("hidden_modules")) {
    toml::array a;
    for (auto& m : c.hidden_modules) a.push_back(m);
    t.insert("hidden_modules", std::move(a));
  }
  std::ostringstream o;
  o << t;
  return o.str() + "\n";
}

Config load_config(const Paths& p) {
  Config c;
  std::string txt, err;
  if (std::string f = p.find("config.toml"); !f.empty() && read_file(f, txt)) {
    if (!parse_config(txt, c, err)) LOGW("config", "%s: %s (using defaults)", f.c_str(), err.c_str());
  }
  bool dnd = false;
  Config st = c;
  if (read_file(p.state_file, txt) && parse_state(txt, st, dnd, err)) c = st;  // state.toml overrides config.toml
  return c;
}

Theme builtin_theme() { return Theme{}; }

void apply_theme_overrides(Theme& th, const Config& c) {
  if (!c.accent.empty()) {
    Color a;
    if (a.parse(c.accent)) {
      th.accent = a;
      const float lum = 0.2126f * a.r + 0.7152f * a.g + 0.0722f * a.b;
      th.accent_fg = lum > 0.55f ? Color{0.07f, 0.07f, 0.09f, 1} : Color{0.98f, 0.98f, 1, 1};
    }
  }
  if (c.radius >= 0) {
    th.radius = c.radius;
    th.radius_small = std::max(2.f, c.radius * 0.65f);
  }
  if (c.opacity >= 0) th.bg.a = c.opacity;
}

Theme load_theme(const Paths& p, const std::string& name) {
  Theme th;
  std::string f = p.find("themes/" + name + ".toml"), txt, err;
  if (f.empty() || !read_file(f, txt)) {
    LOGW("theme", "theme '%s' not found, using built-in", name.c_str());
    return th;
  }
  if (!parse_theme(txt, th, err)) {
    LOGW("theme", "%s: %s (using built-in)", f.c_str(), err.c_str());
    return builtin_theme();
  }
  if (!th.wallpaper.empty() && th.wallpaper[0] != '/') {
    std::string w = p.find(th.wallpaper);
    th.wallpaper = w;
  }
  return th;
}

Layout builtin_layout(const std::string&) {
  Layout l;
  l.id = "minimal";
  l.title = "Minimal";
  BarSpec b;
  b.id = "top";
  b.thickness = 28;
  b.start = {"workspaces"};
  b.center = {"clock"};
  b.end = {"battery", "volume", "cc_btn"};
  l.bars.push_back(b);
  return l;
}

Layout load_layout(const Paths& p, const std::string& id) {
  std::string f = p.find("layouts/" + id + ".toml"), txt, err;
  Layout l;
  if (f.empty() || !read_file(f, txt) || !parse_layout(txt, l, err) || l.bars.empty()) {
    if (!err.empty()) LOGW("layout", "%s: %s", f.c_str(), err.c_str());
    else LOGW("layout", "layout '%s' not found, using built-in", id.c_str());
    return builtin_layout(id);
  }
  if (l.id.empty()) l.id = id;
  return l;
}

}  // namespace ps
