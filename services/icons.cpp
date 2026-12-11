// SPDX-License-Identifier: MIT
#include "services/icons.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>
#include <set>

#include "core/util.hpp"

namespace ps {

namespace {
bool exists(const std::string& p) {
  struct stat st;
  return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
bool is_dir(const std::string& p) {
  struct stat st;
  return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

using Ini = std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>>;
Ini parse_ini(const std::string& text) {
  Ini out;
  for (auto& raw : split(text, '\n')) {
    std::string l = trim(raw);
    if (l.empty() || l[0] == '#' || l[0] == ';') continue;
    if (l[0] == '[' && l.back() == ']') {
      out.push_back({l.substr(1, l.size() - 2), {}});
    } else if (!out.empty()) {
      auto eq = l.find('=');
      if (eq == std::string::npos) continue;
      out.back().second.push_back({trim(l.substr(0, eq)), trim(l.substr(eq + 1))});
    }
  }
  return out;
}
std::string ini_get(const std::vector<std::pair<std::string, std::string>>& kv, const std::string& k, const std::string& def = "") {
  for (auto& [a, b] : kv)
    if (a == k) return b;
  return def;
}
}  // namespace

std::vector<std::string> IconTheme::search_roots() {
  std::vector<std::string> r;
  std::string home = env_or("HOME", "");
  std::string xdg_data = env_or("XDG_DATA_HOME", home + "/.local/share");
  r.push_back(xdg_data + "/icons");
  r.push_back(home + "/.icons");
  r.push_back(home + "/.local/share/flatpak/exports/share/icons");
  r.push_back("/var/lib/flatpak/exports/share/icons");
  for (auto& d : split(env_or("XDG_DATA_DIRS", "/usr/local/share:/usr/share"), ':'))
    if (!d.empty()) r.push_back(d + "/icons");
  r.push_back("/usr/share/icons");
  std::vector<std::string> uniq;
  for (auto& x : r)
    if (std::find(uniq.begin(), uniq.end(), x) == uniq.end() && is_dir(x)) uniq.push_back(x);
  return uniq;
}

std::string IconTheme::detect_gtk_theme(const std::string& text) {
  for (auto& [sec, kv] : parse_ini(text)) {
    (void)sec;
    std::string v = ini_get(kv, "gtk-icon-theme-name");
    if (!v.empty()) {
      if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'')) v = v.substr(1, v.size() - 2);
      return v;
    }
  }
  return "";
}

void IconTheme::set_theme(const std::string& name) {
  name_ = name;
  resolved_ = false;
  clear_cache();
  themes_.clear();
}

void IconTheme::clear_cache() {
  cache_.clear();
  chain_.clear();
  resolved_ = false;
}

const IconTheme::Theme* IconTheme::load(const std::string& name) {
  auto it = themes_.find(name);
  if (it != themes_.end()) return &it->second;
  Theme t;
  t.name = name;
  std::string index_text;
  for (auto& root : search_roots()) {
    std::string base = root + "/" + name;
    if (!is_dir(base)) continue;
    t.bases.push_back(base);
    if (index_text.empty()) read_file(base + "/index.theme", index_text);
  }
  if (!index_text.empty()) {
    Ini ini = parse_ini(index_text);
    std::vector<std::string> dir_names;
    for (auto& [sec, kv] : ini) {
      if (sec != "Icon Theme") continue;
      for (auto& d : split(ini_get(kv, "Directories") + "," + ini_get(kv, "ScaledDirectories"), ','))
        if (!d.empty()) dir_names.push_back(trim(d));
      for (auto& i : split(ini_get(kv, "Inherits"), ','))
        if (!trim(i).empty()) t.inherits.push_back(trim(i));
    }
    for (auto& [sec, kv] : ini) {
      if (std::find(dir_names.begin(), dir_names.end(), sec) == dir_names.end()) continue;
      Dir d;
      d.rel = sec;
      d.size = std::atoi(ini_get(kv, "Size", "48").c_str());
      d.minsz = std::atoi(ini_get(kv, "MinSize", std::to_string(d.size)).c_str());
      d.maxsz = std::atoi(ini_get(kv, "MaxSize", std::to_string(d.size)).c_str());
      d.threshold = std::atoi(ini_get(kv, "Threshold", "2").c_str());
      std::string ty = ini_get(kv, "Type", "Threshold");
      d.type = ty == "Fixed" ? Dir::Fixed : ty == "Scalable" ? Dir::Scalable : Dir::Threshold;
      std::string ctx = lower(ini_get(kv, "Context"));
      d.apps = ctx == "applications" || sec.find("apps") != std::string::npos;
      t.dirs.push_back(std::move(d));
    }
  }
  return &themes_.emplace(name, std::move(t)).first->second;
}

int IconTheme::distance(const Dir& d, int size) {
  switch (d.type) {
    case Dir::Fixed: return std::abs(d.size - size);
    case Dir::Scalable:
      if (size < d.minsz) return d.minsz - size;
      if (size > d.maxsz) return size - d.maxsz;
      return 0;
    case Dir::Threshold:
      if (size < d.size - d.threshold) return d.size - d.threshold - size;
      if (size > d.size + d.threshold) return size - d.size - d.threshold;
      return 0;
  }
  return 0;
}

std::vector<std::string> IconTheme::chain() {
  if (resolved_) return chain_;
  std::string want = name_;
  if (want.empty()) want = env_or("POKESHELL_ICON_THEME", "");
  if (want.empty()) {
    std::string cfg = env_or("XDG_CONFIG_HOME", env_or("HOME", "") + "/.config");
    for (const char* v : {"gtk-4.0", "gtk-3.0"}) {
      std::string txt;
      if (read_file(cfg + "/" + v + "/settings.ini", txt)) want = detect_gtk_theme(txt);
      if (!want.empty()) break;
    }
  }
  if (want.empty()) want = "Adwaita";
  chain_.clear();
  std::vector<std::string> queue = {want};
  std::set<std::string> seen;
  for (size_t i = 0; i < queue.size() && i < 24; ++i) {
    if (!seen.insert(queue[i]).second) continue;
    chain_.push_back(queue[i]);
    if (const Theme* t = load(queue[i]))
      for (auto& in : t->inherits) queue.push_back(in);
  }
  if (!seen.count("hicolor")) chain_.push_back("hicolor");
  resolved_ = true;
  return chain_;
}

std::string IconTheme::find(const std::string& icon, int size) {
  if (icon.empty()) return "";
  if (icon[0] == '/') return exists(icon) ? icon : "";
  const std::string key = icon + "@" + std::to_string(size);
  if (auto it = cache_.find(key); it != cache_.end()) return it->second;
  std::string found;
  // Some desktop files carry an extension in Icon=.
  std::string base = icon;
  for (const char* ext : {".png", ".svg", ".xpm"})
    if (base.size() > 4 && base.compare(base.size() - 4, 4, ext) == 0) base.resize(base.size() - 4);

  for (auto& tn : chain()) {
    const Theme* t = load(tn);
    if (!t) continue;
    std::vector<const Dir*> order;
    for (auto& d : t->dirs) order.push_back(&d);
    std::stable_sort(order.begin(), order.end(), [&](const Dir* a, const Dir* b) {
      int da = distance(*a, size), db = distance(*b, size);
      if (da != db) return da < db;
      if (a->apps != b->apps) return a->apps;
      return a->type == Dir::Scalable && b->type != Dir::Scalable;  // prefer vectors on ties
    });
    for (const Dir* d : order) {
      for (auto& bdir : t->bases) {
        for (const char* ext : {".svg", ".png"}) {
          std::string p = bdir + "/" + d->rel + "/" + base + ext;
          if (exists(p)) {
            found = p;
            goto done;
          }
        }
      }
    }
    // Theme without a usable index.theme: probe common layouts.
    if (t->dirs.empty()) {
      for (auto& bdir : t->bases)
        for (const char* sub : {"scalable/apps", "apps/scalable", "48x48/apps", "64x64/apps", "128x128/apps", "256x256/apps", "32x32/apps"})
          for (const char* ext : {".svg", ".png"}) {
            std::string p = bdir + "/" + sub + "/" + base + ext;
            if (exists(p)) {
              found = p;
              goto done;
            }
          }
    }
  }
  for (const char* ext : {".svg", ".png"}) {
    std::string p = "/usr/share/pixmaps/" + base + ext;
    if (exists(p)) {
      found = p;
      break;
    }
  }
done:
  cache_[key] = found;
  return found;
}

std::vector<std::string> IconTheme::installed_themes() {
  std::set<std::string> names;
  for (auto& root : search_roots()) {
    DIR* d = opendir(root.c_str());
    if (!d) continue;
    while (dirent* e = readdir(d)) {
      std::string n = e->d_name;
      if (n[0] == '.' || n == "default" || n == "hicolor" || n == "locolor" || n.rfind("LoginIcons", 0) == 0) continue;
      std::string idx;
      if (read_file(root + "/" + n + "/index.theme", idx) && idx.find("Directories") != std::string::npos &&
          idx.find("Hidden=true") == std::string::npos)
        names.insert(n);
    }
    closedir(d);
  }
  return {names.begin(), names.end()};
}

}  // namespace ps
