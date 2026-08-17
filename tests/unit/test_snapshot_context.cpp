#include "state/context.h"

#include <cstdio>
#include <nlohmann/json.hpp>

#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                                     \
    }                                                                               \
  } while (0)

int main() {
  nlohmann::json snapshot = {
      {"kind", "ProjectSnapshot"},
      {"tempo", 120.0},
      {"timeSignature", {{"numerator", 4}, {"denominator", 4}}},
      {"lengthSeconds", 32.0},
      {"transport", {{"playing", false}}},
      {"selection", {{"trackIds", nlohmann::json::array({"track_g"})}, {"itemIds", nlohmann::json::array({"item_1"})}}},
      {"tracks",
       nlohmann::json::array(
           {nlohmann::json{{"id", "track_g"},
                           {"name", "Guitar"},
                           {"volume", 0.8},
                           {"pan", -0.2},
                           {"mute", false},
                           {"solo", false},
                           {"items",
                            nlohmann::json::array({nlohmann::json{
                                {"id", "item_1"},
                                {"name", "take"},
                                {"type", "midi"},
                                {"startSeconds", 0.0},
                                {"lengthSeconds", 8.0},
                                {"notes", nlohmann::json::array({nlohmann::json{{"pitch", 60}},
                                                                nlohmann::json{{"pitch", 64}}})}}})},
                           {"fx", nlohmann::json::array({nlohmann::json{{"id", "fx_1"}, {"name", "ReaVerbate"}}})},
                           {"sends", nlohmann::json::array()},
                           {"automation", nlohmann::json::array({nlohmann::json{{"id", "env_1"}}})}},
            nlohmann::json{{"id", "track_layer"},
                           {"name", "AI Layer"},
                           {"volume", 1.0},
                           {"pan", 0.0},
                           {"mute", false},
                           {"solo", false},
                           {"items", nlohmann::json::array()},
                           {"fx", nlohmann::json::array()},
                           {"sends", nlohmann::json::array()},
                           {"automation", nlohmann::json::array()}}})},
      {"sections",
       nlohmann::json::array({nlohmann::json{{"id", "section_v"},
                                             {"name", "Verse"},
                                             {"type", "verse"},
                                             {"startSeconds", 0.0},
                                             {"endSeconds", 16.0}},
                              nlohmann::json{{"id", "section_c"},
                                             {"name", "Chorus"},
                                             {"type", "chorus"},
                                             {"startSeconds", 16.0},
                                             {"endSeconds", 32.0}}})},
      {"plugins", nlohmann::json::array({nlohmann::json{{"pluginId", "p1"}, {"name", "ReaEQ"}, {"capabilities", {"eq"}}}})},
      {"history", {{"transactions", nlohmann::json::array({nlohmann::json{{"transactionId", "txn_1"}}})}}},
      {"analysis",
       {{"sourceKind", "midi"},
        {"harmony", {{"key", {{"root", "C"}, {"mode", "major"}}}, {"chords", nlohmann::json::array()}}},
        {"notes", nlohmann::json::array({nlohmann::json{{"pitch", 60}}})}}},
  };

  const nlohmann::json compact = rpos::compact_project_context(snapshot);
  CHECK(compact["kind"] == "ProjectContext");
  CHECK(compact["readOnly"] == true);
  CHECK(compact["tracks"].size() == 2);
  CHECK(compact["tracks"][0]["items"][0]["noteCount"] == 2);
  CHECK(!compact["tracks"][0]["items"][0].contains("notes"));
  CHECK(compact["tracks"][0]["automationEnvelopeCount"] == 1);
  CHECK(compact["arrangement"]["layerTracks"].size() == 1);
  CHECK(compact.contains("analysis"));
  CHECK(!compact["analysis"].contains("notes"));

  const nlohmann::json selected = rpos::selected_project_context(snapshot);
  CHECK(selected["kind"] == "SelectedContext");
  CHECK(selected["emptySelection"] == false);
  CHECK(selected["tracks"].size() == 1);
  CHECK(selected["tracks"][0]["id"] == "track_g");

  const nlohmann::json section = rpos::section_project_context(snapshot, "", "chorus", 1);
  CHECK(section["kind"] == "SectionContext");
  CHECK(section["section"]["id"] == "section_c");
  CHECK(section["tracks"].empty());

  nlohmann::json overlapping = snapshot;
  overlapping["tracks"][0]["items"][0]["startSeconds"] = 16.0;
  overlapping["tracks"][0]["items"][0]["lengthSeconds"] = 8.0;
  const nlohmann::json chorus = rpos::section_project_context(overlapping, "section_c", "", -1);
  CHECK(chorus["tracks"].size() == 1);

  const auto missing = rpos::find_section_json(snapshot, "section_nope", "", -1);
  CHECK(!missing.has_value());

  std::printf("snapshot_tests: ok\n");
  return 0;
}
