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
inline constexpr const char* kErrorNothingToRedo = "NOTHING_TO_REDO";
inline constexpr const char* kErrorTrackNotFound = "TRACK_NOT_FOUND";
inline constexpr const char* kErrorMarkerNotFound = "MARKER_NOT_FOUND";
inline constexpr const char* kErrorRegionNotFound = "REGION_NOT_FOUND";
inline constexpr const char* kErrorItemNotFound = "ITEM_NOT_FOUND";
inline constexpr const char* kErrorNoteNotFound = "NOTE_NOT_FOUND";
inline constexpr const char* kErrorNotMidiItem = "NOT_MIDI_ITEM";
inline constexpr const char* kErrorSectionNotFound = "SECTION_NOT_FOUND";
inline constexpr const char* kErrorTimeout = "TIMEOUT";
inline constexpr const char* kErrorReaperApi = "REAPER_API_ERROR";
inline constexpr const char* kErrorInternal = "INTERNAL_ERROR";
inline constexpr const char* kErrorNoSource = "NO_SOURCE";
inline constexpr const char* kErrorEmptyItem = "EMPTY_ITEM";
inline constexpr const char* kErrorAudioRead = "AUDIO_READ_ERROR";
inline constexpr const char* kErrorFileNotFound = "FILE_NOT_FOUND";
inline constexpr const char* kErrorFxNotFound = "FX_NOT_FOUND";
inline constexpr const char* kErrorPluginNotFound = "PLUGIN_NOT_FOUND";
inline constexpr const char* kErrorParamNotFound = "PARAM_NOT_FOUND";
inline constexpr const char* kErrorCapabilityNotFound = "CAPABILITY_NOT_FOUND";
inline constexpr const char* kErrorCapabilityGap = "CAPABILITY_GAP";
inline constexpr const char* kErrorRenderFailed = "RENDER_FAILED";
inline constexpr const char* kErrorSilentRender = "SILENT_RENDER";
inline constexpr const char* kErrorDspGraphInvalid = "DSP_GRAPH_INVALID";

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
