#include "commands/validator.h"
#include "protocol/json_codec.h"

#include <cstdio>
#include <string>

#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                                     \
    }                                                                               \
  } while (0)

int main() {
  using rpos::parse_request_line;
  using rpos::serialize_response;
  using rpos::validate_command;

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_ping","command":{"type":"ping"}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.request_id == "req_ping");
    CHECK(decoded.command.type == rpos::CommandType::Ping);
    const auto validated = validate_command(decoded.command);
    CHECK(validated.ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_1","command":{"type":"create_track","parameters":{"name":"AI Test Track"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateTrack);
    CHECK(decoded.command.create_track.name == "AI Test Track");
    const auto validated = validate_command(decoded.command);
    CHECK(validated.ok);
  }

  {
    const auto decoded = parse_request_line("not-json");
    CHECK(!decoded.ok);
    CHECK(decoded.error.error.has_value());
    CHECK(decoded.error.error->code == rpos::kErrorInvalidJson);
  }

  {
    const auto decoded = parse_request_line(R"({"command":{"type":"ping"}})");
    CHECK(!decoded.ok);
    CHECK(decoded.error.error->code == rpos::kErrorInvalidRequest);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_x","command":{"type":"drop_tables"}})");
    CHECK(!decoded.ok);
    CHECK(decoded.error.error->code == rpos::kErrorUnknownCommand);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_empty","command":{"type":"create_track","parameters":{"name":""}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const std::string too_long(257, 'a');
    const auto decoded = parse_request_line(
        std::string(R"({"requestId":"req_long","command":{"type":"create_track","parameters":{"name":")") +
        too_long + R"("}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto response = rpos::make_ok("req_1", {{"ok", true}});
    const std::string encoded = serialize_response(response);
    CHECK(encoded.find("\"success\":true") != std::string::npos);
    CHECK(encoded.find("\"requestId\":\"req_1\"") != std::string::npos);
    CHECK(!encoded.empty() && encoded.back() == '\n');
  }

  {
    const auto response =
        rpos::make_error("req_2", rpos::kErrorUnknownCommand, "Unknown command type: nope.");
    const std::string encoded = serialize_response(response);
    CHECK(encoded.find("\"success\":false") != std::string::npos);
    CHECK(encoded.find("UNKNOWN_COMMAND") != std::string::npos);
  }

  std::printf("protocol_tests: ok\n");
  return 0;
}
