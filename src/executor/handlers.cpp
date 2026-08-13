#include "executor/handlers.h"

#include "reaper/project.h"
#include "reaper/undo.h"
#include "state/inspector.h"
#include "utility/version.h"

namespace rpos {

namespace {

Response handle_ping(const Command& command) {
  return make_ok(command.request_id, {
      {"ok", true},
      {"extension", kExtensionName},
      {"version", kExtensionVersion},
  });
}

Response handle_create_track(const Command& command) {
  auto created = insert_named_track(command.create_track.name);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not create the track.");
  }
  return make_ok(command.request_id, {
      {"trackId", created->id},
      {"index", created->index},
      {"name", created->name},
  });
}

Response handle_get_project_state(const Command& command) {
  return make_ok(command.request_id, inspect_project_state());
}

Response handle_undo(const Command& command) {
  const char* label = current_undo_label();
  if (!label) {
    return make_error(command.request_id, kErrorNothingToUndo, "Nothing to undo.");
  }
  const std::string label_copy = label;
  if (!perform_undo()) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER undo failed.");
  }
  return make_ok(command.request_id, {
      {"undone", true},
      {"label", label_copy},
  });
}

}  // namespace

Response execute_command(const Command& command) {
  switch (command.type) {
    case CommandType::Ping:
      return handle_ping(command);
    case CommandType::CreateTrack:
      return handle_create_track(command);
    case CommandType::GetProjectState:
      return handle_get_project_state(command);
    case CommandType::Undo:
      return handle_undo(command);
  }
  return make_error(command.request_id, kErrorUnknownCommand, "Unknown command type.");
}

}  // namespace rpos
