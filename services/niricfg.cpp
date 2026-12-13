// SPDX-License-Identifier: MIT
#include "services/niricfg.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <regex>

#include "core/util.hpp"

namespace ps {

const std::vector<NiriField>& niri_schema() {
  using K = NiriField;
  static const std::vector<NiriField> s = {
      {"gaps", "Layout", "Window gaps", K::Int, "16", 0, 64, "", ""},
      {"center_focused", "Layout", "Center focused column", K::Enum, "never", 0, 0, "never,always,on-overflow", ""},
      {"column_width", "Layout", "Default column width", K::Float, "0.5", 0.2, 1.0, "", "fraction of the screen"},
      {"strut_top", "Layout", "Top strut", K::Int, "0", 0, 256, "", "extra reserved space, on top of the bar"},
      {"strut_bottom", "Layout", "Bottom strut", K::Int, "0", 0, 256, "", ""},
      {"strut_left", "Layout", "Left strut", K::Int, "0", 0, 256, "", ""},
      {"strut_right", "Layout", "Right strut", K::Int, "0", 0, 256, "", ""},
      {"ring_on", "Focus ring", "Focus ring", K::Bool, "true", 0, 0, "", ""},
      {"ring_width", "Focus ring", "Ring width", K::Int, "4", 1, 16, "", ""},
      {"ring_active", "Focus ring", "Active colour", K::Color, "#7fc8ff", 0, 0, "", "#rrggbb or #rrggbbaa"},
      {"ring_inactive", "Focus ring", "Inactive colour", K::Color, "#505050", 0, 0, "", ""},
      {"border_on", "Border", "Window border", K::Bool, "false", 0, 0, "", "niri draws either ring or border, usually pick one"},
      {"border_width", "Border", "Border width", K::Int, "4", 1, 16, "", ""},
      {"no_csd", "Windows", "Prefer server-side decorations", K::Bool, "false", 0, 0, "", "apps may ignore it"},
      {"anim_off", "Animations", "Disable all animations", K::Bool, "false", 0, 0, "", ""},
      {"anim_slowdown", "Animations", "Animation slowdown", K::Float, "1.0", 0.1, 5.0, "", "1.0 = normal, 2.0 = half speed"},
      {"repeat_delay", "Keyboard", "Key repeat delay (ms)", K::Int, "600", 100, 2000, "", ""},
      {"repeat_rate", "Keyboard", "Key repeat rate (/s)", K::Int, "25", 1, 100, "", ""},
      {"tap", "Touchpad", "Tap to click", K::Bool, "false", 0, 0, "", "touching any touchpad option replaces your whole touchpad block in config.kdl; flags can only be turned on here"},
      {"natural_scroll", "Touchpad", "Natural scrolling", K::Bool, "false", 0, 0, "", "same as above"},
      {"dwt", "Touchpad", "Disable while typing", K::Bool, "false", 0, 0, "", ""},
      {"touch_accel", "Touchpad", "Touchpad speed", K::Float, "0.0", -1, 1, "", ""},
      {"mouse_accel", "Mouse", "Mouse speed", K::Float, "0.0", -1, 1, "", ""},
      {"focus_follows_mouse", "Mouse", "Focus follows mouse", K::Bool, "false", 0, 0, "", ""},
      {"warp_mouse", "Mouse", "Warp mouse to focused window", K::Bool, "false", 0, 0, "", ""},
      {"skip_hotkey_overlay", "Misc", "Skip hotkey overlay at startup", K::Bool, "false", 0, 0, "", ""},
  };
  return s;
}

NiriValues niri_defaults() {
  NiriValues v;
  for (auto& f : niri_schema()) v[f.key] = f.def;
  return v;
}

std::string niri_check_value(const NiriField& f, const std::string& v) {
  switch (f.kind) {
    case NiriField::Bool:
      return (v == "true" || v == "false") ? "" : "must be true or false";
    case NiriField::Int:
    case NiriField::Float: {
      char* end = nullptr;
      double d = std::strtod(v.c_str(), &end);
      if (v.empty() || *end || !std::isfinite(d)) return "not a number";
      if (f.kind == NiriField::Int && d != std::floor(d)) return "must be a whole number";
      if (d < f.min || d > f.max) {
        char b[96];
        std::snprintf(b, sizeof b, "must be between %g and %g", f.min, f.max);
        return b;
      }
      return "";
    }
    case NiriField::Enum: {
      for (auto& c : split(f.choices, ','))
        if (c == v) return "";
      return std::string("must be one of: ") + f.choices;
    }
    case NiriField::Color: {
      static const std::regex re("^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$");
      return std::regex_match(v, re) ? "" : "must look like #rrggbb";
    }
  }
  return "";
}

bool niri_check_out_key(const std::string& key, const std::string& value, std::string& why) {
  if (key.rfind("out.", 0) != 0) return false;
  why.clear();
  const size_t dot = key.rfind('.');
  if (dot <= 4) {
    why = "malformed output key";
    return true;
  }
  const std::string name = key.substr(4, dot - 4), field = key.substr(dot + 1);
  static const std::regex nre("^[A-Za-z0-9_:-]+$");
  if (!std::regex_match(name, nre)) {
    why = "invalid output name";
    return true;
  }
  if (field == "mode") {
    static const std::regex re("^[0-9]{3,5}x[0-9]{3,5}(@[0-9]{1,3}(\\.[0-9]{1,3})?)?$");
    if (!std::regex_match(value, re)) why = "mode must look like 1920x1080@60.000";
  } else if (field == "scale") {
    char* end = nullptr;
    double d = std::strtod(value.c_str(), &end);
    if (value.empty() || *end || d < 0.25 || d > 4) why = "scale must be between 0.25 and 4";
  } else if (field == "transform") {
    static const char* ok[] = {"normal", "90", "180", "270", "flipped", "flipped-90", "flipped-180", "flipped-270"};
    if (std::none_of(std::begin(ok), std::end(ok), [&](const char* s) { return value == s; })) why = "invalid transform";
  } else {
    why = "unknown output field";
  }
  return true;
}

namespace {
std::string num(const std::string& v) {  // normalise "1.50" -> "1.5", ints stay ints
  double d = std::atof(v.c_str());
  char b[32];
  std::snprintf(b, sizeof b, "%g", d);
  return b;
}
}  // namespace

// Only keys present in `in` are written. Everything else is left to the user's own config.kdl: niri merges most
// sections property by property, so untouched settings keep whatever the user wrote. (Pointing-device sections and
// `struts` are replaced as a whole by niri, so those blocks are emitted complete when any of their keys is set.)
std::string niri_render(const NiriValues& in) {
  NiriValues v;  // explicit, validated values only
  for (auto& [k, val] : in)
    for (auto& f : niri_schema())
      if (k == f.key && niri_check_value(f, val).empty()) v[k] = val;
  NiriValues d = niri_defaults();
  auto has = [&](const char* k) { return v.count(k) > 0; };
  auto get = [&](const char* k) { return has(k) ? v[k] : d[k]; };
  auto on = [&](const char* k) { return get(k) == "true"; };
  auto any = [&](std::initializer_list<const char*> ks) {
    for (auto* k : ks)
      if (has(k)) return true;
    return false;
  };
  std::map<std::string, std::map<std::string, std::string>> outs;  // output -> field -> value
  for (auto& [k, val] : in) {
    std::string why;
    if (niri_check_out_key(k, val, why) && why.empty()) {
      const size_t dot = k.rfind('.');
      outs[k.substr(4, dot - 4)][k.substr(dot + 1)] = val;
    }
  }
  std::string o = "// Managed by PokeShell. Only settings you changed in the Settings app are written here.\n";
  o += "// Everything else comes from your own config.kdl. Put your overrides AFTER the include line.\n";
  for (auto& f : niri_schema())
    if (has(f.key)) o += std::string("// ps:") + f.key + "=" + v[f.key] + "\n";
  for (auto& [name, fields] : outs)
    for (auto& [fld, val] : fields) o += "// ps:out." + name + "." + fld + "=" + val + "\n";

  const bool ring = any({"ring_on", "ring_width", "ring_active", "ring_inactive"});
  const bool border = any({"border_on", "border_width"});
  const bool struts = any({"strut_left", "strut_right", "strut_top", "strut_bottom"});
  if (any({"gaps", "center_focused", "column_width"}) || ring || border || struts) {
    o += "\nlayout {\n";
    if (has("gaps")) o += "    gaps " + num(v["gaps"]) + "\n";
    if (has("center_focused")) o += "    center-focused-column \"" + v["center_focused"] + "\"\n";
    if (has("column_width")) o += "    default-column-width { proportion " + num(v["column_width"]) + "; }\n";
    if (struts)
      o += "    struts {\n        left " + num(get("strut_left")) + "\n        right " + num(get("strut_right")) + "\n        top " + num(get("strut_top")) +
           "\n        bottom " + num(get("strut_bottom")) + "\n    }\n";
    if (ring) {
      o += "    focus-ring {\n";
      if (has("ring_on")) o += on("ring_on") ? "        on\n" : "        off\n";
      if (has("ring_width")) o += "        width " + num(v["ring_width"]) + "\n";
      if (has("ring_active")) o += "        active-color \"" + v["ring_active"] + "\"\n";
      if (has("ring_inactive")) o += "        inactive-color \"" + v["ring_inactive"] + "\"\n";
      o += "    }\n";
    }
    if (border) {
      o += "    border {\n";
      if (has("border_on")) o += on("border_on") ? "        on\n" : "        off\n";
      if (has("border_width")) o += "        width " + num(v["border_width"]) + "\n";
      o += "    }\n";
    }
    o += "}\n";
  }
  if (has("no_csd")) o += std::string("\nprefer-no-csd") + (on("no_csd") ? "" : " false") + "\n";
  if (has("skip_hotkey_overlay") && on("skip_hotkey_overlay")) o += "\nhotkey-overlay {\n    skip-at-startup\n}\n";
  if (any({"anim_off", "anim_slowdown"})) {
    o += "\nanimations {\n";
    if (has("anim_off") && on("anim_off")) o += "    off\n";
    else if (has("anim_slowdown")) o += "    slowdown " + num(v["anim_slowdown"]) + "\n";
    o += "}\n";
  }
  const bool kbd = any({"repeat_delay", "repeat_rate"});
  const bool tp = any({"tap", "natural_scroll", "dwt", "touch_accel"});
  const bool mouse = has("mouse_accel");
  const bool misc = (has("focus_follows_mouse") && on("focus_follows_mouse")) || (has("warp_mouse") && on("warp_mouse"));
  if (kbd || tp || mouse || misc) {
    o += "\ninput {\n";
    if (kbd) {
      o += "    keyboard {\n";
      if (has("repeat_delay")) o += "        repeat-delay " + num(v["repeat_delay"]) + "\n";
      if (has("repeat_rate")) o += "        repeat-rate " + num(v["repeat_rate"]) + "\n";
      o += "    }\n";
    }
    if (tp) {  // niri replaces the whole touchpad block, so this one lists every flag the user turned on
      o += "    touchpad {\n";
      if (on("tap") && has("tap")) o += "        tap\n";
      if (on("natural_scroll") && has("natural_scroll")) o += "        natural-scroll\n";
      if (on("dwt") && has("dwt")) o += "        dwt\n";
      if (has("touch_accel")) o += "        accel-speed " + num(v["touch_accel"]) + "\n";
      o += "    }\n";
    }
    if (mouse) o += "    mouse {\n        accel-speed " + num(v["mouse_accel"]) + "\n    }\n";
    if (has("focus_follows_mouse") && on("focus_follows_mouse")) o += "    focus-follows-mouse\n";
    if (has("warp_mouse") && on("warp_mouse")) o += "    warp-mouse-to-focus\n";
    o += "}\n";
  }
  for (auto& [name, fields] : outs) {
    o += "\noutput \"" + name + "\" {\n";
    if (fields.count("mode")) o += "    mode \"" + fields["mode"] + "\"\n";
    if (fields.count("scale")) o += "    scale " + num(fields["scale"]) + "\n";
    if (fields.count("transform")) o += "    transform \"" + fields["transform"] + "\"\n";
    o += "}\n";
  }
  return o;
}

NiriValues niri_parse(const std::string& text) {
  NiriValues v;
  for (auto& line : split(text, '\n')) {
    if (line.rfind("// ps:", 0) != 0) continue;
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(6, eq - 6), val = trim(line.substr(eq + 1));
    std::string why;
    if (niri_check_out_key(k, val, why)) {
      if (why.empty()) v[k] = val;
      continue;
    }
    for (auto& f : niri_schema())
      if (k == f.key && niri_check_value(f, val).empty()) v[k] = val;
  }
  return v;
}

// ---- store ------------------------------------------------------------------------------------------------------------
static void mkdirs(const std::string& p) {
  for (size_t i = 1; i <= p.size(); ++i)
    if (i == p.size() || p[i] == '/') ::mkdir(p.substr(0, i).c_str(), 0755);
}
static bool exists(const std::string& p) {
  struct stat st;
  return ::stat(p.c_str(), &st) == 0;
}

NiriValues NiriConfigStore::load_explicit() const {
  std::string t;
  if (read_file(managed_path(), t)) return niri_parse(t);
  return {};
}

NiriValues NiriConfigStore::load() const {
  NiriValues v = niri_defaults();
  for (auto& [k, val] : load_explicit()) v[k] = val;
  return v;
}

NiriApplyResult NiriConfigStore::reset_all() {
  NiriValues unset;
  for (auto& [k, val] : load_explicit()) unset[k] = "";
  if (unset.empty()) {
    NiriApplyResult r;
    r.ok = true;
    return r;
  }
  return apply(unset);
}

int NiriConfigStore::validate_file(const std::string& path, std::string& err) const {
  int outp[2];
  if (::pipe(outp) < 0) return -1;
  pid_t pid = ::fork();
  if (pid < 0) return -1;
  if (pid == 0) {
    ::dup2(outp[1], 1);
    ::dup2(outp[1], 2);
    ::close(outp[0]);
    ::close(outp[1]);
    ::execlp(niri_.c_str(), niri_.c_str(), "validate", "-c", path.c_str(), (char*)nullptr);
    ::_exit(127);
  }
  ::close(outp[1]);
  std::string out;
  char buf[512];
  ssize_t n;
  while ((n = ::read(outp[0], buf, sizeof buf)) > 0 && out.size() < 8192) out.append(buf, size_t(n));
  ::close(outp[0]);
  int st = 0;
  ::waitpid(pid, &st, 0);
  if (WIFEXITED(st) && WEXITSTATUS(st) == 127) {
    err = "niri binary not found, cannot validate";
    return -1;
  }
  if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return 1;
  err = trim(out);
  if (err.empty()) err = "niri validate failed";
  return 0;
}

std::string NiriConfigStore::stamp_backup(const std::string& src, const std::string& prefix) const {
  std::string t;
  if (!read_file(src, t)) return "";
  mkdirs(backup_dir_);
  timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  tm lt;
  localtime_r(&ts.tv_sec, &lt);
  char name[96];
  std::strftime(name, sizeof name, "%Y%m%d-%H%M%S", &lt);
  std::string full = prefix + "-" + name + "-" + std::to_string(ts.tv_nsec / 1000000) + ".kdl";
  return write_file_atomic(backup_dir_ + "/" + full, t) ? full : "";
}

void NiriConfigStore::prune() const {
  auto l = backups();  // newest first
  for (size_t i = 30; i < l.size(); ++i) ::unlink((backup_dir_ + "/" + l[i]).c_str());
}

std::vector<std::string> NiriConfigStore::backups() const {
  std::vector<std::string> out;
  if (DIR* d = ::opendir(backup_dir_.c_str())) {
    while (auto* e = ::readdir(d)) {
      std::string n = e->d_name;
      if (n.size() > 4 && n.substr(n.size() - 4) == ".kdl") out.push_back(n);
    }
    ::closedir(d);
  }
  std::sort(out.begin(), out.end(), std::greater<>());
  return out;
}

NiriApplyResult NiriConfigStore::apply(const NiriValues& in) {
  NiriApplyResult r;
  NiriValues v = load_explicit();
  for (auto& [k, val] : in) {
    if (val.empty()) {  // empty value = forget this override, back to whatever config.kdl says
      v.erase(k);
      continue;
    }
    const NiriField* f = nullptr;
    for (auto& x : niri_schema())
      if (k == x.key) f = &x;
    std::string owhy;
    if (!f && niri_check_out_key(k, val, owhy)) {
      if (!owhy.empty()) {
        r.error = k + ": " + owhy;
        return r;
      }
      v[k] = val;
      continue;
    }
    if (!f) {
      r.error = "unknown setting '" + k + "'";
      return r;
    }
    if (std::string why = niri_check_value(*f, val); !why.empty()) {
      r.error = std::string(f->label) + ": " + why;
      return r;
    }
    v[k] = val;
  }
  const std::string text = niri_render(v);
  mkdirs(cfg_dir_);
  const std::string cand = cfg_dir_ + "/.pokeshell.candidate.kdl";
  if (!write_file_atomic(cand, text)) {
    r.error = "cannot write " + cand;
    return r;
  }
  std::string verr;
  int vr = validate_file(cand, verr);
  ::unlink(cand.c_str());
  if (vr == 0) {
    r.error = "niri rejected the config: " + verr;
    return r;
  }
  if (vr < 0) {
    r.error = verr + " (nothing was written)";
    return r;
  }
  r.validated = true;
  had_previous_ = exists(managed_path());
  last_backup_.clear();
  if (had_previous_) last_backup_ = stamp_backup(managed_path(), "pokeshell");
  if (!write_file_atomic(managed_path(), text)) {
    r.error = "cannot write " + managed_path();
    return r;
  }
  pending_ = true;
  prune();
  r.ok = true;
  r.backup = last_backup_;
  return r;
}

bool NiriConfigStore::rollback(std::string* err) {
  if (!pending_) {
    if (err) *err = "nothing to roll back";
    return false;
  }
  pending_ = false;
  if (!had_previous_) {
    ::unlink(managed_path().c_str());
    return true;
  }
  std::string t;
  if (last_backup_.empty() || !read_file(backup_dir_ + "/" + last_backup_, t) || !write_file_atomic(managed_path(), t)) {
    if (err) *err = "backup missing, cannot roll back";
    return false;
  }
  return true;
}

bool NiriConfigStore::restore(const std::string& name, std::string* err) {
  if (name.find('/') != std::string::npos || name.find("..") != std::string::npos || name.rfind("pokeshell-", 0) != 0) {
    if (err) *err = "invalid backup name (only pokeshell-* backups can be restored)";
    return false;
  }
  std::string t;
  if (!read_file(backup_dir_ + "/" + name, t)) {
    if (err) *err = "no such backup";
    return false;
  }
  std::string verr;
  const std::string cand = cfg_dir_ + "/.pokeshell.candidate.kdl";
  write_file_atomic(cand, t);
  int vr = validate_file(cand, verr);
  ::unlink(cand.c_str());
  if (vr == 0) {
    if (err) *err = "backup no longer validates: " + verr;
    return false;
  }
  if (vr < 0) {
    if (err) *err = verr;
    return false;
  }
  had_previous_ = exists(managed_path());
  last_backup_ = had_previous_ ? stamp_backup(managed_path(), "pokeshell") : "";
  if (!write_file_atomic(managed_path(), t)) {
    if (err) *err = "cannot write " + managed_path();
    return false;
  }
  pending_ = true;
  return true;
}

NiriConfigStore::Include NiriConfigStore::include_state() const {
  std::string t;
  if (!read_file(main_path(), t)) return Include::NoConfig;
  for (auto& l : split(t, '\n')) {
    std::string s = trim(l);
    if (s.rfind("//", 0) == 0) continue;
    if (s.rfind("include", 0) == 0 && s.find("pokeshell.kdl") != std::string::npos) return Include::Present;
  }
  return Include::Missing;
}

bool NiriConfigStore::enable_include(std::string* err) {
  if (include_state() == Include::Present) return true;
  std::string t;
  if (!read_file(main_path(), t)) {
    if (err) *err = "config.kdl not found at " + main_path();
    return false;
  }
  if (!exists(managed_path()) && !write_file_atomic(managed_path(), niri_render({}))) {
    if (err) *err = "cannot create " + managed_path();
    return false;
  }
  if (stamp_backup(main_path(), "config").empty()) {
    if (err) *err = "could not back up config.kdl, refusing to touch it";
    return false;
  }
  if (!t.empty() && t.back() != '\n') t += '\n';
  t += "\n// Added by PokeShell. Keep this LAST so its values apply; your own settings above stay untouched.\ninclude \"pokeshell.kdl\"\n";
  if (!write_file_atomic(main_path(), t)) {
    if (err) *err = "cannot write config.kdl";
    return false;
  }
  return true;
}

}  // namespace ps
