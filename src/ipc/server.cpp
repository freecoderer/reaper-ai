#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "ipc/server.h"

#include "commands/validator.h"
#include "executor/dispatcher.h"
#include "protocol/json_codec.h"
#include "utility/log.h"
#include "utility/version.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace rpos {
namespace {

#ifdef _WIN32
using socket_t = SOCKET;
#else
using socket_t = int;
constexpr socket_t INVALID_SOCKET = -1;
constexpr int SOCKET_ERROR = -1;
inline int closesocket(socket_t sock) { return close(sock); }
#endif

std::atomic<bool> g_stop{false};
std::thread g_accept_thread;
socket_t g_listen = INVALID_SOCKET;
#ifdef _WIN32
bool g_wsa_started = false;
#endif

bool send_all(socket_t sock, const std::string& data) {
  std::size_t offset = 0;
  while (offset < data.size()) {
    const int chunk = static_cast<int>(
        (std::min)(data.size() - offset, static_cast<std::size_t>(64 * 1024)));
    const int sent = static_cast<int>(send(sock, data.data() + offset, chunk, 0));
    if (sent <= 0) {
      return false;
    }
    offset += static_cast<std::size_t>(sent);
  }
  return true;
}

bool recv_line(socket_t sock, std::string& leftover, std::string& line) {
  while (true) {
    const auto pos = leftover.find('\n');
    if (pos != std::string::npos) {
      line.assign(leftover, 0, pos);
      leftover.erase(0, pos + 1);
      return true;
    }
    if (static_cast<int>(leftover.size()) > kMaxMessageBytes) {
      return false;
    }
    char buf[4096];
    const int n = static_cast<int>(recv(sock, buf, sizeof(buf), 0));
    if (n <= 0) {
      return false;
    }
    leftover.append(buf, buf + n);
    if (static_cast<int>(leftover.size()) > kMaxMessageBytes) {
      return false;
    }
  }
}

void handle_client(socket_t client) {
  int nodelay = 1;
  setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

  std::string leftover;
  while (!g_stop.load()) {
    std::string line;
    if (!recv_line(client, leftover, line)) {
      break;
    }
    if (line.empty()) {
      continue;
    }

    DecodeResult decoded = parse_request_line(line);
    Response response;
    if (!decoded.ok) {
      response = decoded.error;
    } else {
      DecodeResult validated = validate_command(decoded.command);
      if (!validated.ok) {
        response = validated.error;
      } else {
        int timeout_ms = kExecuteTimeoutMs;
        if (validated.command.type == CommandType::AnalyzeSource ||
            validated.command.type == CommandType::CreateAccompaniment ||
            validated.command.type == CommandType::CreateMidiPart ||
            validated.command.type == CommandType::TransformSection ||
            validated.command.type == CommandType::ExecuteTransaction ||
            validated.command.type == CommandType::ApplyMix ||
            validated.command.type == CommandType::ApplySound ||
            validated.command.type == CommandType::ApplyEffectAutomation ||
            validated.command.type == CommandType::GetAutomation ||
            validated.command.type == CommandType::GetInstalledPlugins ||
            validated.command.type == CommandType::InsertFx ||
            validated.command.type == CommandType::GetProjectSnapshot ||
            validated.command.type == CommandType::GetSelectedContext ||
            validated.command.type == CommandType::GetSectionContext ||
            validated.command.type == CommandType::RunReaScript ||
            validated.command.type == CommandType::InsertGeneratedFx ||
            validated.command.type == CommandType::SetEffectMacro) {
          timeout_ms = kAnalyzeTimeoutMs;
        }
        if (validated.command.type == CommandType::AnalyzeMix) {
          timeout_ms = kRenderTimeoutMs;
        }
        if (validated.command.type == CommandType::CompareMix) {
          timeout_ms = kCompareMixTimeoutMs;
        }
        if (validated.command.type == CommandType::ApplyMaster) {
          timeout_ms = kMasterTimeoutMs;
        }
        if (validated.command.type == CommandType::InstallPlugin) {
          timeout_ms = kInstallTimeoutMs;
        }
        if (validated.command.type == CommandType::GetPluginAllowlist) {
          timeout_ms = kAnalyzeTimeoutMs;
        }
        response = submit_and_wait(validated.command, std::chrono::milliseconds(timeout_ms));
      }
    }

    if (!send_all(client, serialize_response(response))) {
      break;
    }
  }

  closesocket(client);
}

void accept_loop() {
  while (!g_stop.load()) {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(g_listen, &fds);
    timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 200000;
#ifdef _WIN32
    const int nfds = 0;
#else
    const int nfds = static_cast<int>(g_listen) + 1;
#endif
    const int ready = select(nfds, &fds, nullptr, nullptr, &tv);
    if (ready == SOCKET_ERROR) {
#ifndef _WIN32
      if (errno == EINTR) {
        continue;
      }
#endif
      break;
    }
    if (ready == 0 || !FD_ISSET(g_listen, &fds)) {
      continue;
    }

    const socket_t client = accept(g_listen, nullptr, nullptr);
    if (client == INVALID_SOCKET) {
      if (g_stop.load()) {
        break;
      }
#ifndef _WIN32
      if (errno == EINTR) {
        continue;
      }
#endif
      continue;
    }
    handle_client(client);
  }
}

}  // namespace

bool start_ipc_server(unsigned port) {
#ifdef _WIN32
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    log_info("WSAStartup failed");
    return false;
  }
  g_wsa_started = true;
#endif

  g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (g_listen == INVALID_SOCKET) {
    log_info("socket() failed");
    return false;
  }

  int reuse = 1;
  setsockopt(g_listen, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<std::uint16_t>(port));
  if (inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1) {
    log_info("inet_pton failed");
    closesocket(g_listen);
    g_listen = INVALID_SOCKET;
    return false;
  }

  if (bind(g_listen, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
    log_info("bind() failed on 127.0.0.1:" + std::to_string(port));
    closesocket(g_listen);
    g_listen = INVALID_SOCKET;
    return false;
  }

  if (listen(g_listen, SOMAXCONN) == SOCKET_ERROR) {
    log_info("listen() failed");
    closesocket(g_listen);
    g_listen = INVALID_SOCKET;
    return false;
  }

  g_stop.store(false);
  g_accept_thread = std::thread(accept_loop);
  return true;
}

void stop_ipc_server() {
  g_stop.store(true);
  if (g_listen != INVALID_SOCKET) {
    closesocket(g_listen);
    g_listen = INVALID_SOCKET;
  }
  if (g_accept_thread.joinable()) {
    g_accept_thread.join();
  }
#ifdef _WIN32
  if (g_wsa_started) {
    WSACleanup();
    g_wsa_started = false;
  }
#endif
}

}  // namespace rpos
