// SPDX-License-Identifier: MIT
#pragma once
#include <unistd.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace ps {

struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
  bool empty() const { return w <= 0 || h <= 0; }
  bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
  bool intersects(const Rect& o) const { return !(o.x >= x + w || o.x + o.w <= x || o.y >= y + h || o.y + o.h <= y); }
  static Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    float x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    float x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
    return {x0, y0, x1 - x0, y1 - y0};
  }
  bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};
struct Size {
  float w = 0, h = 0;
};

struct Color {
  float r = 0, g = 0, b = 0, a = 1;
  Color with_alpha(float na) const { return {r, g, b, na}; }
  Color mix(const Color& o, float t) const { return {r + (o.r - r) * t, g + (o.g - g) * t, b + (o.b - b) * t, a + (o.a - a) * t}; }
  // "#rrggbb" or "#rrggbbaa"; returns false on malformed input (leaves *this untouched)
  bool parse(std::string_view s);
  std::string hex() const;
};

class Fd {
 public:
  Fd() = default;
  explicit Fd(int fd) : fd_(fd) {}
  Fd(Fd&& o) noexcept : fd_(o.release()) {}
  Fd& operator=(Fd&& o) noexcept {
    if (this != &o) reset(o.release());
    return *this;
  }
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  ~Fd() { reset(); }
  int get() const { return fd_; }
  explicit operator bool() const { return fd_ >= 0; }
  int release() {
    int f = fd_;
    fd_ = -1;
    return f;
  }
  void reset(int fd = -1) {
    if (fd_ >= 0) ::close(fd_);
    fd_ = fd;
  }

 private:
  int fd_ = -1;
};

enum class LogLevel { Debug, Info, Warn, Error };
void log_set_level(LogLevel l);
void logf(LogLevel l, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
#define LOGD(tag, ...) ::ps::logf(::ps::LogLevel::Debug, tag, __VA_ARGS__)
#define LOGI(tag, ...) ::ps::logf(::ps::LogLevel::Info, tag, __VA_ARGS__)
#define LOGW(tag, ...) ::ps::logf(::ps::LogLevel::Warn, tag, __VA_ARGS__)
#define LOGE(tag, ...) ::ps::logf(::ps::LogLevel::Error, tag, __VA_ARGS__)

uint64_t mono_ms();
std::string env_or(const char* name, const std::string& fallback);
std::string runtime_dir();
std::string expand_home(const std::string& p);
bool read_file(const std::string& path, std::string& out);
bool write_file_atomic(const std::string& path, const std::string& data);
std::vector<std::string> split(std::string_view s, char sep);
std::string trim(std::string_view s);
std::string lower(std::string_view s);

}  // namespace ps
