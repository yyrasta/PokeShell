// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include <utility>
#include <vector>

namespace ps {

// Single-threaded observer list. Subscribers may disconnect (or connect) during emit.
class Signal {
 public:
  using Fn = std::function<void()>;
  int connect(Fn f) {
    slots_.emplace_back(next_, std::move(f));
    return next_++;
  }
  void disconnect(int id) {
    for (auto& s : slots_)
      if (s.first == id) s.second = nullptr;
  }
  void emit() {
    ++depth_;
    for (size_t i = 0; i < slots_.size(); ++i)
      if (slots_[i].second) slots_[i].second();
    if (--depth_ == 0) std::erase_if(slots_, [](auto& s) { return !s.second; });
  }

 private:
  std::vector<std::pair<int, Fn>> slots_;
  int next_ = 1;
  int depth_ = 0;
};

}  // namespace ps
