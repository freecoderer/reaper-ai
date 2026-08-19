#include "plugins/download.h"

#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace rpos {

#ifndef _WIN32

bool download_https_file(const std::string& url, const std::filesystem::path& dest, std::size_t max_bytes,
                         std::string* error) {
  (void)url;
  (void)dest;
  (void)max_bytes;
  if (error) {
    *error = "HTTPS download runs only on the Windows REAPER host.";
  }
  return false;
}

#else

namespace {

std::wstring utf16(const std::string& value) {
  if (value.empty()) {
    return {};
  }
  const int needed = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
  if (needed <= 0) {
    return {};
  }
  std::wstring out(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, out.data(), needed);
  if (!out.empty() && out.back() == L'\0') {
    out.pop_back();
  }
  return out;
}

}  // namespace

bool download_https_file(const std::string& url, const std::filesystem::path& dest, std::size_t max_bytes,
                         std::string* error) {
  URL_COMPONENTS parts{};
  parts.dwStructSize = sizeof(parts);
  wchar_t host[256]{};
  wchar_t path[2048]{};
  parts.lpszHostName = host;
  parts.dwHostNameLength = 256;
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = 2048;
  const std::wstring wide = utf16(url);
  if (wide.empty() ||
      !WinHttpCrackUrl(wide.c_str(), static_cast<DWORD>(wide.size()), 0, &parts)) {
    if (error) {
      *error = "url could not be parsed.";
    }
    return false;
  }
  if (parts.nScheme != INTERNET_SCHEME_HTTPS) {
    if (error) {
      *error = "url must be https://.";
    }
    return false;
  }

  HINTERNET session = WinHttpOpen(L"reaper-production-os/0.19", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) {
    if (error) {
      *error = "WinHTTP session failed.";
    }
    return false;
  }
  HINTERNET connect = WinHttpConnect(session, host, parts.nPort, 0);
  if (!connect) {
    WinHttpCloseHandle(session);
    if (error) {
      *error = "WinHTTP connect failed.";
    }
    return false;
  }
  HINTERNET request = WinHttpOpenRequest(connect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
  if (!request) {
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (error) {
      *error = "WinHTTP request failed.";
    }
    return false;
  }
  BOOL sent = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
  if (!sent || !WinHttpReceiveResponse(request, nullptr)) {
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (error) {
      *error = "HTTPS GET failed.";
    }
    return false;
  }
  DWORD status = 0;
  DWORD status_size = sizeof(status);
  WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                      &status, &status_size, WINHTTP_NO_HEADER_INDEX);
  if (status != 200) {
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (error) {
      *error = "HTTPS GET returned HTTP " + std::to_string(status) + ".";
    }
    return false;
  }

  std::vector<char> bytes;
  DWORD available = 0;
  while (WinHttpQueryDataAvailable(request, &available) && available > 0) {
    if (bytes.size() + available > max_bytes) {
      WinHttpCloseHandle(request);
      WinHttpCloseHandle(connect);
      WinHttpCloseHandle(session);
      if (error) {
        *error = "download exceeds 64MiB.";
      }
      return false;
    }
    const std::size_t start = bytes.size();
    bytes.resize(start + available);
    DWORD read = 0;
    if (!WinHttpReadData(request, bytes.data() + start, available, &read)) {
      WinHttpCloseHandle(request);
      WinHttpCloseHandle(connect);
      WinHttpCloseHandle(session);
      if (error) {
        *error = "HTTPS read failed.";
      }
      return false;
    }
    bytes.resize(start + read);
  }
  WinHttpCloseHandle(request);
  WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);

  std::error_code ec;
  std::filesystem::create_directories(dest.parent_path(), ec);
  std::ofstream out(dest, std::ios::binary | std::ios::trunc);
  if (!out) {
    if (error) {
      *error = "could not write downloaded file.";
    }
    return false;
  }
  if (!bytes.empty()) {
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  }
  return true;
}

#endif

}  // namespace rpos
