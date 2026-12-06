// SPDX-License-Identifier: MIT
#include "core/util.hpp"

#include <fcntl.h>
#include <sys/stat.h>

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace ps {

static LogLevel g_level = LogLevel::Info;
void log_set_level(LogLevel l) { g_level = l; }
void logf(LogLevel l, const char* tag, const char* fmt, ...) {
  if (l < g_level) return;
  static const char* names[] = {"debug", "info", "warn", "error"};
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  std::fprintf(stderr, "[%s] %s: %s\n", names[int(l)], tag, buf);
}

uint64_t mono_ms() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000 + uint64_t(ts.tv_nsec) / 1000000;
}

std::string env_or(const char* name, const std::string& fallback) {
  const char* v = std::getenv(name);
  return (v && *v) ? v : fallback;
}
std::string runtime_dir() { return env_or("XDG_RUNTIME_DIR", "/tmp"); }
std::string expand_home(const std::string& p) {
  if (!p.empty() && p[0] == '~') return env_or("HOME", "") + p.substr(1);
  return p;
}

bool read_file(const std::string& path, std::string& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

bool write_file_atomic(const std::string& path, const std::string& data) {
  std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << data;
    if (!f) return false;
  }
  return ::rename(tmp.c_str(), path.c_str()) == 0;
}

std::vector<std::string> split(std::string_view s, char sep) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i <= s.size()) {
    size_t j = s.find(sep, i);
    if (j == std::string_view::npos) j = s.size();
    out.emplace_back(s.substr(i, j - i));
    i = j + 1;
  }
  return out;
}
std::string trim(std::string_view s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(uint8_t(s[a]))) ++a;
  while (b > a && std::isspace(uint8_t(s[b - 1]))) --b;
  return std::string(s.substr(a, b - a));
}
std::string lower(std::string_view s) {
  std::string o(s);
  for (auto& c : o) c = char(std::tolower(uint8_t(c)));
  return o;
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
bool Color::parse(std::string_view s) {
  if (s.empty() || s[0] != '#' || (s.size() != 7 && s.size() != 9)) return false;
  int v[8];
  for (size_t i = 1; i < s.size(); ++i)
    if ((v[i - 1] = hexv(s[i])) < 0) return false;
  r = float(v[0] * 16 + v[1]) / 255.f;
  g = float(v[2] * 16 + v[3]) / 255.f;
  b = float(v[4] * 16 + v[5]) / 255.f;
  a = s.size() == 9 ? float(v[6] * 16 + v[7]) / 255.f : 1.f;
  return true;
}
std::string Color::hex() const {
  char b8[16];
  auto q = [](float f) { return int(std::clamp(f, 0.f, 1.f) * 255.f + 0.5f); };
  std::snprintf(b8, sizeof b8, "#%02x%02x%02x%02x", q(r), q(g), q(b), q(a));
  return b8;
}

}  // namespace ps
