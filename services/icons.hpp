// SPDX-License-Identifier: MIT
// Freedesktop icon theme lookup (icon-theme-spec 0.13 "FindBestIcon"), with theme inheritance, flatpak exports,
// pixmaps, and the user's GTK icon theme. Pure file lookup: no rendering, no allocation while idle.
#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace ps {

class IconTheme {
 public:
  // "" = auto: $POKESHELL_ICON_THEME, then gtk-4.0/gtk-3.0 settings.ini, then Adwaita.
  void set_theme(const std::string& name);
  const std::string& theme_name() const { return name_; }
  // Absolute path of the best match for `icon` at `size` logical px (.svg or .png), or "".
  std::string find(const std::string& icon, int size);
  void clear_cache();
  // Names of installed themes that actually contain application icons (for the settings app).
  static std::vector<std::string> installed_themes();
  static std::vector<std::string> search_roots();
  // Exposed for tests.
  static std::string detect_gtk_theme(const std::string& settings_ini_text);

 private:
  struct Dir {
    std::string rel;
    int size = 48, minsz = 48, maxsz = 48, threshold = 2;
    enum Type { Fixed, Scalable, Threshold } type = Threshold;
    bool apps = false;
  };
  struct Theme {
    std::string name;
    std::vector<std::string> bases;  // absolute dirs "<root>/<name>"
    std::vector<Dir> dirs;
    std::vector<std::string> inherits;
  };
  const Theme* load(const std::string& name);
  std::vector<std::string> chain();
  static int distance(const Dir& d, int size);

  std::string name_;
  bool resolved_ = false;
  std::unordered_map<std::string, Theme> themes_;
  std::unordered_map<std::string, std::string> cache_;
  std::vector<std::string> chain_;
};

}  // namespace ps
