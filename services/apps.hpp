// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>

#include "core/config.hpp"

namespace ps {

struct AppEntry {
  std::string id, name, generic, comment, exec, icon, keywords, categories;  // categories: ';'-separated XDG list
  bool terminal = false;
};

class Apps {
 public:
  void reload(const std::vector<std::string>& extra_dirs = {});
  const std::vector<AppEntry>& list() const { return apps_; }
  // Ranked search; empty query => most used first, then alphabetical.
  std::vector<size_t> search(const std::string& query, size_t limit = 64) const;
  const AppEntry* find(const std::string& id_or_class) const;
  void bump_usage(const std::string& id);
  int usage(const std::string& id) const { return usage_of(id); }
  // Launcher categories: Internet, Development, Office, Media, Games, System, Other
  static std::string category_of(const AppEntry& a);
  void load_usage(const std::string& path);
  void save_usage(const std::string& path) const;
  // Fork/exec detached; returns false if the command cannot be started.
  static bool launch(const AppEntry& a, const std::string& terminal);
  static bool spawn_shell(const std::string& cmdline);

  static bool parse_desktop(const std::string& text, const std::string& id, const std::string& lang, AppEntry& out);
  static std::string strip_field_codes(const std::string& exec);
  static int fuzzy_score(const std::string& query, const std::string& text);  // 0 = no match; higher = better
  // Absolute PNG path for an icon name, or "" (SVG-only icons are reported via svg_path)
  void clear() {
    apps_.clear();
    apps_.shrink_to_fit();
  }

 private:
  std::vector<AppEntry> apps_;
  std::vector<std::pair<std::string, int>> usage_;
  int usage_of(const std::string& id) const;
};

}  // namespace ps
