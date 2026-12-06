// SPDX-License-Identifier: MIT
#include "core/json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ps {
namespace {

struct P {
  std::string_view s;
  size_t i = 0;
  int depth = 0;
  void ws() {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
  }
  bool lit(const char* w) {
    size_t n = std::char_traits<char>::length(w);
    if (s.substr(i, n) == w) {
      i += n;
      return true;
    }
    return false;
  }
  static void utf8(std::string& o, unsigned cp) {
    if (cp < 0x80) o += char(cp);
    else if (cp < 0x800) {
      o += char(0xC0 | (cp >> 6));
      o += char(0x80 | (cp & 0x3F));
    } else {
      o += char(0xE0 | (cp >> 12));
      o += char(0x80 | ((cp >> 6) & 0x3F));
      o += char(0x80 | (cp & 0x3F));
    }
  }
  bool str(std::string& o) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    while (i < s.size()) {
      char c = s[i++];
      if (c == '"') return true;
      if (c != '\\') {
        o += c;
        continue;
      }
      if (i >= s.size()) return false;
      char e = s[i++];
      switch (e) {
        case 'n': o += '\n'; break;
        case 't': o += '\t'; break;
        case 'r': o += '\r'; break;
        case 'b': o += '\b'; break;
        case 'f': o += '\f'; break;
        case '/': case '\\': case '"': o += e; break;
        case 'u': {
          if (i + 4 > s.size()) return false;
          unsigned cp = 0;
          for (int k = 0; k < 4; ++k) {
            char h = s[i++];
            cp <<= 4;
            if (h >= '0' && h <= '9') cp |= unsigned(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= unsigned(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= unsigned(h - 'A' + 10);
            else return false;
          }
          utf8(o, cp);
          break;
        }
        default: return false;
      }
    }
    return false;
  }
  bool val(Json& out) {
    if (++depth > 64) return false;
    struct D { int& d; ~D() { --d; } } guard{depth};
    ws();
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '{') {
      ++i;
      Json::Object o;
      ws();
      if (i < s.size() && s[i] == '}') {
        ++i;
        out = Json(std::move(o));
        return true;
      }
      for (;;) {
        ws();
        std::string k;
        if (!str(k)) return false;
        ws();
        if (i >= s.size() || s[i++] != ':') return false;
        Json v;
        if (!val(v)) return false;
        o.emplace(std::move(k), std::move(v));
        ws();
        if (i >= s.size()) return false;
        if (s[i] == ',') { ++i; continue; }
        if (s[i] == '}') { ++i; break; }
        return false;
      }
      out = Json(std::move(o));
      return true;
    }
    if (c == '[') {
      ++i;
      Json::Array a;
      ws();
      if (i < s.size() && s[i] == ']') {
        ++i;
        out = Json(std::move(a));
        return true;
      }
      for (;;) {
        Json v;
        if (!val(v)) return false;
        a.push_back(std::move(v));
        ws();
        if (i >= s.size()) return false;
        if (s[i] == ',') { ++i; continue; }
        if (s[i] == ']') { ++i; break; }
        return false;
      }
      out = Json(std::move(a));
      return true;
    }
    if (c == '"') {
      std::string t;
      if (!str(t)) return false;
      out = Json(std::move(t));
      return true;
    }
    if (lit("true")) { out = Json(true); return true; }
    if (lit("false")) { out = Json(false); return true; }
    if (lit("null")) { out = Json(); return true; }
    char* end = nullptr;
    std::string tmp(s.substr(i, 40));
    double d = std::strtod(tmp.c_str(), &end);
    if (end == tmp.c_str()) return false;
    i += size_t(end - tmp.c_str());
    out = Json(d);
    return true;
  }
};

void esc(std::string& o, const std::string& s) {
  o += '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) {
          char b[8];
          std::snprintf(b, sizeof b, "\\u%04x", c);
          o += b;
        } else o += char(c);
    }
  }
  o += '"';
}

void dump_to(std::string& o, const Json& j) {
  if (j.is_null()) o += "null";
  else if (j.is_bool()) o += j.as_bool() ? "true" : "false";
  else if (j.is_num()) {
    double d = j.as_num();
    char b[40];
    if (std::floor(d) == d && std::fabs(d) < 1e15) std::snprintf(b, sizeof b, "%lld", (long long)d);
    else std::snprintf(b, sizeof b, "%.10g", d);
    o += b;
  } else if (j.is_str()) esc(o, j.as_str());
  else if (j.is_arr()) {
    o += '[';
    bool first = true;
    for (auto& v : j.arr()) {
      if (!first) o += ',';
      first = false;
      dump_to(o, v);
    }
    o += ']';
  } else {
    o += '{';
    bool first = true;
    for (auto& [k, v] : j.obj()) {
      if (!first) o += ',';
      first = false;
      esc(o, k);
      o += ':';
      dump_to(o, v);
    }
    o += '}';
  }
}

}  // namespace

std::string Json::dump() const {
  std::string o;
  dump_to(o, *this);
  return o;
}

std::optional<Json> Json::parse(std::string_view text) {
  P p{text};
  Json out;
  if (!p.val(out)) return std::nullopt;
  p.ws();
  if (p.i != text.size()) return std::nullopt;
  return out;
}

}  // namespace ps
