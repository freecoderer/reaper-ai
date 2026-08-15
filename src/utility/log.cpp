#include "utility/log.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace rpos {
namespace {

std::mutex g_log_mu;
std::ofstream g_log_file;

std::string timestamp() {
  using clock = std::chrono::system_clock;
  const auto now = clock::now();
  const std::time_t t = clock::to_time_t(now);
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &t);
#else
  localtime_r(&t, &local);
#endif
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &local);
  return buf;
}

void write_line(const std::string& message) {
  const std::string line = timestamp() + " " + message;
  {
    std::lock_guard<std::mutex> lock(g_log_mu);
    if (g_log_file.is_open()) {
      g_log_file << line << '\n';
      g_log_file.flush();
    }
  }
#ifdef _WIN32
  OutputDebugStringA((line + "\n").c_str());
#endif
}

}  // namespace

void log_init(const char* resource_path) {
  std::lock_guard<std::mutex> lock(g_log_mu);
  if (g_log_file.is_open()) {
    g_log_file.close();
  }
  std::string path = "reaper_production_os.log";
  if (resource_path && resource_path[0] != '\0') {
#ifdef _WIN32
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    path = std::string(resource_path);
    if (path.back() != '/' && path.back() != '\\') {
      path.push_back(sep);
    }
    path += "reaper_production_os.log";
  }
  g_log_file.open(path, std::ios::out | std::ios::app);
}

void log_info(const std::string& message) {
  write_line(message);
}

void log_shutdown() {
  std::lock_guard<std::mutex> lock(g_log_mu);
  if (g_log_file.is_open()) {
    g_log_file.close();
  }
}

}  // namespace rpos
