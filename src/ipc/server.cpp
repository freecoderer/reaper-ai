#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>

#include "ipc/server.h"

#include "commands/validator.h"
#include "executor/dispatcher.h"
#include "protocol/json_codec.h"
#include "utility/log.h"
#include "utility/version.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>

namespace rpos {
namespace {

std::atomic<bool> g_stop{false};
std::thread g_accept_thread;
SOCKET g_listen = INVALID_SOCKET;
bool g_wsa_started = false;

bool send_all(SOCKET sock, const std::string& data) {
  std::size_t offset = 0;
  while (offset < data.size()) {
    const int chunk = static_cast<int>(
        (std::min)(data.size() - offset, static_cast<std::size_t>(64 * 1024)));
    const int sent = send(sock, data.data() + offset, chunk, 0);
    if (sent <= 0) {
      return false;
    }
    offset += static_cast<std::size_t>(sent);
  }
  return true;
}

bool recv_line(SOCKET sock, std::string& leftover, std::string& line) {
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
    const int n = recv(sock, buf, sizeof(buf), 0);
    if (n <= 0) {
      return false;
    }
    leftover.append(buf, buf + n);
    if (static_cast<int>(leftover.size()) > kMaxMessageBytes) {
      return false;
    }
  }
}

void handle_client(SOCKET client) {
  BOOL nodelay = TRUE;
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
            validated.command.type == CommandType::TransformSection ||
            validated.command.type == CommandType::ApplyMix) {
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
    const int ready = select(0, &fds, nullptr, nullptr, &tv);
    if (ready == SOCKET_ERROR) {
      break;
    }
    if (ready == 0 || !FD_ISSET(g_listen, &fds)) {
      continue;
    }

    const SOCKET client = accept(g_listen, nullptr, nullptr);
    if (client == INVALID_SOCKET) {
      if (g_stop.load()) {
        break;
      }
      continue;
    }
    handle_client(client);
  }
}

}  // namespace

bool start_ipc_server(unsigned port) {
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    log_info("WSAStartup failed");
    return false;
  }
  g_wsa_started = true;

  g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (g_listen == INVALID_SOCKET) {
    log_info("socket() failed");
    return false;
  }

  BOOL reuse = TRUE;
  setsockopt(g_listen, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<u_short>(port));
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
  if (g_wsa_started) {
    WSACleanup();
    g_wsa_started = false;
  }
}

}  // namespace rpos
