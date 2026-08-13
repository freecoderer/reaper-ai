#pragma once

#include <nlohmann/json.hpp>
#include <optional>
#include <string>

#include "commands/types.h"

namespace rpos {

inline constexpr const char* kErrorInvalidJson = "INVALID_JSON";
inline constexpr const char* kErrorInvalidRequest = "INVALID_REQUEST";
inline constexpr const char* kErrorUnknownCommand = "UNKNOWN_COMMAND";
inline constexpr const char* kErrorValidation = "VALIDATION_ERROR";
inline constexpr const char* kErrorNothingToUndo = "NOTHING_TO_UNDO";
inline constexpr const char* kErrorTimeout = "TIMEOUT";
inline constexpr const char* kErrorReaperApi = "REAPER_API_ERROR";
inline constexpr const char* kErrorInternal = "INTERNAL_ERROR";

struct ErrorInfo {
  std::string code;
  std::string message;
};

struct Response {
  std::string request_id;
  bool success = false;
  nlohmann::json result = nlohmann::json::object();
  std::optional<ErrorInfo> error;
};

inline Response make_ok(std::string request_id, nlohmann::json result) {
  Response r;
  r.request_id = std::move(request_id);
  r.success = true;
  r.result = std::move(result);
  return r;
}

inline Response make_error(std::string request_id, std::string code, std::string message) {
  Response r;
  r.request_id = std::move(request_id);
  r.success = false;
  r.error = ErrorInfo{std::move(code), std::move(message)};
  return r;
}

struct DecodeResult {
  bool ok = false;
  Command command;
  Response error;
};

}  // namespace rpos
