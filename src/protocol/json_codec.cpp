#include "protocol/json_codec.h"

#include <nlohmann/json.hpp>

namespace rpos {

using nlohmann::json;

DecodeResult parse_request_line(const std::string& raw_line) {
  std::string line = raw_line;
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }

  json j = json::parse(line, nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    return DecodeResult{false, {}, make_error("", kErrorInvalidJson, "Request is not a JSON object.")};
  }

  std::string request_id;
  if (j.contains("requestId") && j["requestId"].is_string()) {
    request_id = j["requestId"].get<std::string>();
  }
  if (request_id.empty()) {
    return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "requestId must be a non-empty string.")};
  }

  if (!j.contains("command") || !j["command"].is_object()) {
    return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "command must be an object.")};
  }

  const json& command_json = j["command"];
  if (!command_json.contains("type") || !command_json["type"].is_string()) {
    return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "command.type must be a string.")};
  }

  const std::string type = command_json["type"].get<std::string>();
  json params = json::object();
  if (command_json.contains("parameters")) {
    if (!command_json["parameters"].is_object()) {
      return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "command.parameters must be an object.")};
    }
    params = command_json["parameters"];
  }

  Command command;
  command.request_id = request_id;

  if (type == "ping") {
    command.type = CommandType::Ping;
    return DecodeResult{true, command, {}};
  }
  if (type == "get_project_state") {
    command.type = CommandType::GetProjectState;
    return DecodeResult{true, command, {}};
  }
  if (type == "undo") {
    command.type = CommandType::Undo;
    return DecodeResult{true, command, {}};
  }
  if (type == "create_track") {
    command.type = CommandType::CreateTrack;
    if (params.contains("name") && params["name"].is_string()) {
      command.create_track.name = params["name"].get<std::string>();
    }
    return DecodeResult{true, command, {}};
  }

  return DecodeResult{
      false, {}, make_error(request_id, kErrorUnknownCommand, "Unknown command type: " + type + ".")};
}

std::string serialize_response(const Response& response) {
  json j;
  j["requestId"] = response.request_id;
  j["success"] = response.success;
  if (response.success) {
    j["result"] = response.result;
  } else if (response.error) {
    j["error"] = json{
        {"code", response.error->code},
        {"message", response.error->message},
    };
  }
  return j.dump() + "\n";
}

}  // namespace rpos
