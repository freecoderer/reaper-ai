#pragma once

#include <string>

namespace rpos {

enum class CommandType {
  Ping,
  CreateTrack,
  GetProjectState,
  Undo,
};

struct CreateTrackParams {
  std::string name;
};

struct Command {
  std::string request_id;
  CommandType type{};
  CreateTrackParams create_track;
};

}  // namespace rpos
