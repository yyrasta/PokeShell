// SPDX-License-Identifier: MIT
// Minimal JSON (RFC 8259 subset: no surrogate-pair joining beyond BMP escapes) for Hyprland IPC replies and the
// shell's own control socket. Replaces the yyjson/simdjson open decision D2: payloads are tiny and not hot.
#pragma once
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace ps {

class Json {
 public:
  using Array = std::vector<Json>;
  using Object = std::map<std::string, Json>;
  Json() = default;
  Json(std::nullptr_t) {}
  Json(bool b) : v_(b) {}
  Json(double d) : v_(d) {}
  Json(int i) : v_(double(i)) {}
  Json(long i) : v_(double(i)) {}
  Json(const char* s) : v_(std::string(s)) {}
  Json(std::string s) : v_(std::move(s)) {}
  Json(Array a) : v_(std::move(a)) {}
  Json(Object o) : v_(std::move(o)) {}

  bool is_null() const { return std::holds_alternative<std::monostate>(v_); }
  bool is_bool() const { return std::holds_alternative<bool>(v_); }
  bool is_num() const { return std::holds_alternative<double>(v_); }
  bool is_str() const { return std::holds_alternative<std::string>(v_); }
  bool is_arr() const { return std::holds_alternative<Array>(v_); }
  bool is_obj() const { return std::holds_alternative<Object>(v_); }

  bool as_bool(bool d = false) const { return is_bool() ? std::get<bool>(v_) : d; }
  double as_num(double d = 0) const { return is_num() ? std::get<double>(v_) : d; }
  int as_int(int d = 0) const { return is_num() ? int(std::get<double>(v_)) : d; }
  const std::string& as_str() const {
    static const std::string e;
    return is_str() ? std::get<std::string>(v_) : e;
  }
  const Array& arr() const {
    static const Array e;
    return is_arr() ? std::get<Array>(v_) : e;
  }
  const Object& obj() const {
    static const Object e;
    return is_obj() ? std::get<Object>(v_) : e;
  }
  Array& arr_mut() {
    if (!is_arr()) v_ = Array{};
    return std::get<Array>(v_);
  }
  Object& obj_mut() {
    if (!is_obj()) v_ = Object{};
    return std::get<Object>(v_);
  }
  const Json& operator[](const std::string& k) const {
    static const Json null;
    if (!is_obj()) return null;
    auto it = std::get<Object>(v_).find(k);
    return it == std::get<Object>(v_).end() ? null : it->second;
  }
  Json& set(const std::string& k, Json v) { return obj_mut()[k] = std::move(v); }
  void push(Json v) { arr_mut().push_back(std::move(v)); }

  std::string dump() const;
  static std::optional<Json> parse(std::string_view text);

 private:
  std::variant<std::monostate, bool, double, std::string, Array, Object> v_;
};

}  // namespace ps
