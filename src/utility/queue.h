#pragma once

#include <mutex>
#include <queue>
#include <utility>

namespace rpos {

template <typename T>
class ThreadQueue {
 public:
  void push(T item) {
    std::lock_guard<std::mutex> lock(mu_);
    q_.push(std::move(item));
  }

  bool try_pop(T& out) {
    std::lock_guard<std::mutex> lock(mu_);
    if (q_.empty()) {
      return false;
    }
    out = std::move(q_.front());
    q_.pop();
    return true;
  }

 private:
  std::mutex mu_;
  std::queue<T> q_;
};

}  // namespace rpos
