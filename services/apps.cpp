// SPDX-License-Identifier: MIT
#include "services/apps.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include <algorithm>
#include <cstring>
#include <map>

namespace ps {

static bool is_file(const std::string& p) {
  struct stat st;
  return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string Apps::strip_field_codes(const std::string& exec) {
  std::string o;
  for (size_t i = 0; i < exec.size(); ++i) {
    if (exec[i] == '%' && i + 1 < exec.size()) {
      char c = exec[i + 1];
      if (c == '%') o += '%';
      ++i;  // %f %F %u %U %i %c %k and the rest: dropped
      continue;
    }
    o += exec[i];
  }
  return trim(o);
}

bool Apps::parse_desktop(const std::string& text, const std::string& id, const std::string& lang, AppEntry& out) {
  bool in_entry = false, hidden = false, is_app = false;
  AppEntry a;
  a.id = id;
  bool localized_name = false;
  for (auto& raw : split(text, '\n')) {
    std::string line = trim(raw);
    if (line.empty() || line[0] == '#') continue;
    if (line[0] == '[') {
      in_entry = line == "[Desktop Entry]";
      continue;
    }
    if (!in_entry) continue;
    size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
    if (k == "Type") is_app = v == "Application";
    else if (k == "Name" && !localized_name) a.name = v;
    else if (!lang.empty() && k == "Name[" + lang + "]") {
      a.name = v;
      localized_name = true;
    } else if (k == "GenericName") a.generic = v;
    else if (k == "Comment") a.comment = v;
    else if (k == "Exec") a.exec = strip_field_codes(v);
    else if (k == "Icon") a.icon = v;
    else if (k == "Keywords") a.keywords = v;
    else if (k == "Terminal") a.terminal = v == "true";
    else if ((k == "NoDisplay" || k == "Hidden") && v == "true") hidden = true;
  }
  if (!is_app || hidden || a.name.empty() || a.exec.empty()) return false;
  out = std::move(a);
  return true;
}

void Apps::reload(const std::vector<std::string>& extra) {
  std::vector<std::string> dirs;
  std::string home = env_or("HOME", "");
  dirs.push_back(env_or("XDG_DATA_HOME", home + "/.local/share") + "/applications");
  for (auto& d : split(env_or("XDG_DATA_DIRS", "/usr/local/share:/usr/share"), ':'))
    if (!d.empty()) dirs.push_back(d + "/applications");
  for (auto& e : extra) dirs.push_back(expand_home(e));
  std::string lang = env_or("LANG", "");
  lang = lang.substr(0, lang.find_first_of("._"));
  std::map<std::string, AppEntry> found;  // first directory wins (user overrides system)
  for (auto& d : dirs) {
    DIR* dir = opendir(d.c_str());
    if (!dir) continue;
    while (auto* e = readdir(dir)) {
      std::string n = e->d_name;
      if (n.size() < 9 || n.compare(n.size() - 8, 8, ".desktop") != 0) continue;
      std::string id = n.substr(0, n.size() - 8);
      if (found.count(id)) continue;
      std::string txt;
      AppEntry a;
      if (read_file(d + "/" + n, txt) && parse_desktop(txt, id, lang, a)) found.emplace(id, std::move(a));
    }
    closedir(dir);
  }
  apps_.clear();
  for (auto& [id, a] : found) apps_.push_back(std::move(a));
  std::sort(apps_.begin(), apps_.end(), [](auto& x, auto& y) { return lower(x.name) < lower(y.name); });
}

int Apps::fuzzy_score(const std::string& q, const std::string& t) {
  if (q.empty()) return 1;
  std::string lq = lower(q), lt = lower(t);
  if (lt == lq) return 1000;
  if (lt.compare(0, lq.size(), lq) == 0) return 800 - int(lt.size() - lq.size());
  // word-prefix
  size_t p = 0;
  while ((p = lt.find(' ', p)) != std::string::npos) {
    ++p;
    if (lt.compare(p, lq.size(), lq) == 0) return 600 - int(p);
  }
  if (size_t s = lt.find(lq); s != std::string::npos) return 400 - int(s);
  // subsequence with a gap penalty
  size_t qi = 0;
  int score = 100, last = -1;
  for (size_t i = 0; i < lt.size() && qi < lq.size(); ++i)
    if (lt[i] == lq[qi]) {
      if (last >= 0) score -= int(i) - last - 1;
      last = int(i);
      ++qi;
    }
  return qi == lq.size() ? std::max(1, score) : 0;
}

int Apps::usage_of(const std::string& id) const {
  for (auto& u : usage_)
    if (u.first == id) return u.second;
  return 0;
}
void Apps::bump_usage(const std::string& id) {
  for (auto& u : usage_)
    if (u.first == id) {
      ++u.second;
      return;
    }
  usage_.emplace_back(id, 1);
}
void Apps::load_usage(const std::string& path) {
  std::string txt;
  usage_.clear();
  if (!read_file(path, txt)) return;
  for (auto& l : split(txt, '\n')) {
    size_t sp = l.rfind(' ');
    if (sp == std::string::npos) continue;
    usage_.emplace_back(l.substr(0, sp), std::atoi(l.c_str() + sp + 1));
  }
}
void Apps::save_usage(const std::string& path) const {
  std::string o;
  for (auto& u : usage_) o += u.first + " " + std::to_string(u.second) + "\n";
  write_file_atomic(path, o);
}

std::vector<size_t> Apps::search(const std::string& q, size_t limit) const {
  std::vector<std::pair<int, size_t>> scored;
  for (size_t i = 0; i < apps_.size(); ++i) {
    const auto& a = apps_[i];
    int s = 0;
    if (q.empty()) s = 1;
    else {
      s = fuzzy_score(q, a.name) * 3;
      s = std::max(s, fuzzy_score(q, a.generic) * 2);
      s = std::max(s, fuzzy_score(q, a.id));
      s = std::max(s, fuzzy_score(q, a.keywords) / 2);
      s = std::max(s, fuzzy_score(q, a.comment) / 4);
    }
    if (s > 0) scored.emplace_back(s * 4 + std::min(usage_of(a.id), 30), i);
  }
  std::stable_sort(scored.begin(), scored.end(), [&](auto& x, auto& y) {
    if (x.first != y.first) return x.first > y.first;
    return lower(apps_[x.second].name) < lower(apps_[y.second].name);
  });
  std::vector<size_t> out;
  for (auto& s : scored) {
    if (out.size() >= limit) break;
    out.push_back(s.second);
  }
  return out;
}

const AppEntry* Apps::find(const std::string& key) const {
  std::string k = lower(key);
  for (auto& a : apps_)
    if (lower(a.id) == k) return &a;
  for (auto& a : apps_)
    if (lower(a.name) == k) return &a;
  return nullptr;
}

bool Apps::spawn_shell(const std::string& cmd) {
  pid_t pid = fork();
  if (pid < 0) return false;
  if (pid == 0) {
    setsid();
    pid_t p2 = fork();  // double fork: the shell never accumulates zombies
    if (p2 != 0) _exit(p2 < 0 ? 1 : 0);
    int null = ::open("/dev/null", 0);
    dup2(null, 0);
    execl("/bin/sh", "sh", "-c", cmd.c_str(), nullptr);
    _exit(127);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

bool Apps::launch(const AppEntry& a, const std::string& terminal) {
  std::string cmd = a.exec;
  if (a.terminal) cmd = terminal + " -e " + cmd;
  return spawn_shell("exec " + cmd);
}

std::string Apps::icon_png(const std::string& icon, int size) {
  if (icon.empty()) return "";
  if (icon[0] == '/') return is_file(icon) && icon.size() > 4 && icon.substr(icon.size() - 4) == ".png" ? icon : "";
  static const char* themes[] = {"hicolor", "Adwaita", "Papirus", "breeze", "gnome"};
  static const int sizes[] = {64, 48, 96, 128, 256, 32, 72, 24, 22, 16};
  std::string home = env_or("HOME", "");
  std::vector<std::string> roots = {home + "/.local/share/icons", "/usr/share/icons"};
  (void)size;
  for (auto& r : roots)
    for (auto* th : themes)
      for (int s : sizes) {
        std::string p = r + "/" + th + "/" + std::to_string(s) + "x" + std::to_string(s) + "/apps/" + icon + ".png";
        if (is_file(p)) return p;
      }
  std::string px = "/usr/share/pixmaps/" + icon + ".png";
  return is_file(px) ? px : "";
}
std::string Apps::icon_svg(const std::string& icon) {
  if (icon.empty()) return "";
  if (icon[0] == '/') return icon.size() > 4 && icon.substr(icon.size() - 4) == ".svg" && is_file(icon) ? icon : "";
  static const char* themes[] = {"hicolor", "Adwaita", "Papirus", "breeze"};
  std::string home = env_or("HOME", "");
  for (auto& r : {home + "/.local/share/icons", std::string("/usr/share/icons")})
    for (auto* th : themes) {
      std::string p = r + "/" + th + "/scalable/apps/" + icon + ".svg";
      if (is_file(p)) return p;
    }
  std::string px = "/usr/share/pixmaps/" + icon + ".svg";
  return is_file(px) ? px : "";
}

}  // namespace ps
