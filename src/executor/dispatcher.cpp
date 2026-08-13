#include "executor/dispatcher.h"

#include "executor/handlers.h"
#include "protocol/messages.h"
#include "utility/log.h"
#include "utility/queue.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace rpos {
namespace {

struct Completer {
  std::mutex mu;
  std::condition_variable cv;
  std::optional<Response> result;
  bool abandoned = false;

  void complete(Response response) {
    std::lock_guard<std::mutex> lock(mu);
    if (abandoned) {
      return;
    }
    result = std::move(response);
    cv.notify_one();
  }

  Response wait(std::chrono::milliseconds timeout, const std::string& request_id) {
    std::unique_lock<std::mutex> lock(mu);
    if (!cv.wait_for(lock, timeout, [this] { return result.has_value(); })) {
      abandoned = true;
      return make_error(request_id, kErrorTimeout, "Timed out waiting for REAPER main thread.");
    }
    return std::move(*result);
  }
};

struct WorkItem {
  Command command;
  std::shared_ptr<Completer> completer;
};

ThreadQueue<WorkItem> g_queue;

}  // namespace

Response submit_and_wait(const Command& command, std::chrono::milliseconds timeout) {
  auto completer = std::make_shared<Completer>();
  g_queue.push(WorkItem{command, completer});
  return completer->wait(timeout, command.request_id);
}

void dispatch_pending() {
  WorkItem item;
  while (g_queue.try_pop(item)) {
    Response response;
    try {
      response = execute_command(item.command);
    } catch (...) {
      response = make_error(item.command.request_id, kErrorInternal, "Unhandled executor exception.");
    }
    const char* status = response.success ? "ok" : "error";
    log_info(std::string("exec ") + item.command.request_id + " -> " + status);
    if (item.completer) {
      item.completer->complete(std::move(response));
    }
  }
}

}  // namespace rpos
