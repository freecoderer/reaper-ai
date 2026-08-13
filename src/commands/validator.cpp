#include "commands/validator.h"

namespace rpos {

namespace {

constexpr std::size_t kMaxTrackNameBytes = 256;

bool contains_nul(const std::string& value) {
  return value.find('\0') != std::string::npos;
}

}  // namespace

DecodeResult validate_command(const Command& command) {
  if (command.request_id.empty()) {
    return DecodeResult{false, {}, make_error("", kErrorInvalidRequest, "requestId must be a non-empty string.")};
  }

  switch (command.type) {
    case CommandType::Ping:
    case CommandType::GetProjectState:
    case CommandType::Undo:
      return DecodeResult{true, command, {}};
    case CommandType::CreateTrack: {
      const std::string& name = command.create_track.name;
      if (name.empty() || name.size() > kMaxTrackNameBytes || contains_nul(name)) {
        return DecodeResult{
            false,
            {},
            make_error(command.request_id, kErrorValidation,
                       "create_track.name must be 1-256 characters without NUL.")};
      }
      return DecodeResult{true, command, {}};
    }
  }

  return DecodeResult{
      false, {}, make_error(command.request_id, kErrorUnknownCommand, "Unknown command type.")};
}

}  // namespace rpos
