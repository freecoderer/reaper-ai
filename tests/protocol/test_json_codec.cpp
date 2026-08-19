#include "commands/validator.h"
#include "commands/refs.h"
#include "commands/section_type.h"
#include "protocol/json_codec.h"
#include "timeline/convert.h"

#include <cstdio>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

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

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_ren","command":{"type":"rename_track","parameters":{"trackId":"track_abc","name":"Bass"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::RenameTrack);
    CHECK(decoded.command.rename_track.track_id == "track_abc");
    CHECK(decoded.command.rename_track.name == "Bass");
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_vol","command":{"type":"set_track_volume","parameters":{"trackId":"track_abc","volume":0.5}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.set_track_volume.volume.has_value());
    CHECK(*decoded.command.set_track_volume.volume == 0.5);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badvol","command":{"type":"set_track_volume","parameters":{"trackId":"track_abc","volume":9}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_pan","command":{"type":"set_track_pan","parameters":{"trackId":"nope","pan":0.1}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
  }

  {
    const auto decoded = parse_request_line(R"({"requestId":"req_play","command":{"type":"play"}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::Play);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_play0","command":{"type":"play","parameters":{"startSeconds":0}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.play.start_seconds.has_value());
    CHECK(*decoded.command.play.start_seconds == 0.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_playbad","command":{"type":"play","parameters":{"startSeconds":-1}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_del","command":{"type":"delete_track","parameters":{"trackId":"track_abc"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mk","command":{"type":"create_marker","parameters":{"name":"Intro","positionSeconds":0}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateMarker);
    CHECK(decoded.command.create_marker.name == "Intro");
    CHECK(decoded.command.create_marker.position_seconds.has_value());
    CHECK(*decoded.command.create_marker.position_seconds == 0.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_rg","command":{"type":"create_region","parameters":{"name":"Verse","startSeconds":0,"endSeconds":8}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateRegion);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badrg","command":{"type":"create_region","parameters":{"name":"Verse","startSeconds":8,"endSeconds":1}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_midi","command":{"type":"create_midi_item","parameters":{"trackId":"track_abc","startSeconds":0,"lengthSeconds":8}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateMidiItem);
    CHECK(decoded.command.create_midi_item.track_id == "track_abc");
    CHECK(decoded.command.create_midi_item.time.start_seconds.has_value());
    CHECK(decoded.command.create_midi_item.time.length_seconds.has_value());
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_short","command":{"type":"create_midi_item","parameters":{"trackId":"track_abc","startSeconds":0,"lengthSeconds":0}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_dm","command":{"type":"delete_marker","parameters":{"markerId":"nope"}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_dr","command":{"type":"delete_region","parameters":{"regionId":"region_2"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_bars","command":{"type":"create_midi_item","parameters":{"trackId":"track_abc","start":{"bar":1,"beat":1,"tick":0},"lengthBars":4}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.create_midi_item.time.start.bar.has_value());
    CHECK(*decoded.command.create_midi_item.time.start.bar == 1);
    CHECK(decoded.command.create_midi_item.time.length_bars.has_value());
    CHECK(*decoded.command.create_midi_item.time.length_bars == 4.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_both","command":{"type":"create_midi_item","parameters":{"trackId":"track_abc","startSeconds":0,"start":{"bar":1},"lengthSeconds":8}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_ins","command":{"type":"insert_midi_note","parameters":{"itemId":"item_abc","pitch":62,"velocity":96,"start":{"bar":1,"beat":1},"lengthBeats":4}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::InsertMidiNote);
    CHECK(decoded.command.insert_midi_note.item_id == "item_abc");
    CHECK(decoded.command.insert_midi_note.pitch.has_value());
    CHECK(*decoded.command.insert_midi_note.pitch == 62);
    CHECK(decoded.command.insert_midi_note.time.start.bar.has_value());
    CHECK(decoded.command.insert_midi_note.time.length_beats.has_value());
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badpitch","command":{"type":"insert_midi_note","parameters":{"itemId":"item_abc","pitch":200,"start":{"bar":1},"lengthQn":1}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_getn","command":{"type":"get_midi_notes","parameters":{"itemId":"item_abc"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetMidiNotes);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_deln","command":{"type":"delete_midi_note","parameters":{"itemId":"item_abc","noteId":"note_0_62_0"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badnote","command":{"type":"delete_midi_note","parameters":{"itemId":"item_abc","noteId":"nope"}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mv","command":{"type":"move_midi_note","parameters":{"itemId":"item_abc","noteId":"note_0_62_0","start":{"bar":2,"beat":1}}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::MoveMidiNote);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_nolen","command":{"type":"move_midi_note","parameters":{"itemId":"item_abc","noteId":"note_0_62_0"}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_vel","command":{"type":"set_midi_velocity","parameters":{"itemId":"item_abc","noteId":"note_0_69_0","velocity":64}}})");
    CHECK(decoded.ok);
    CHECK(*decoded.command.set_midi_velocity.velocity == 64);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    using rpos::musical_to_qn;
    using rpos::qn_to_musical;
    const rpos::TimeSignature four_four{4, 4};
    CHECK(musical_to_qn({1, 1, 0}, four_four) == 0.0);
    CHECK(musical_to_qn({1, 2, 0}, four_four) == 1.0);
    CHECK(musical_to_qn({1, 1, 480}, four_four) == 0.5);
    CHECK(musical_to_qn({2, 1, 0}, four_four) == 4.0);
    CHECK(rpos::bars_to_qn(4.0, four_four) == 16.0);
    CHECK(rpos::beats_to_qn(4.0, 4) == 4.0);

    const rpos::MusicalPosition roundtrip = qn_to_musical(4.0, four_four);
    CHECK(roundtrip.bar == 2);
    CHECK(roundtrip.beat == 1);
    CHECK(roundtrip.tick == 0);

    const rpos::MusicalPosition half = qn_to_musical(0.5, four_four);
    CHECK(half.bar == 1);
    CHECK(half.beat == 1);
    CHECK(half.tick == 480);

    const rpos::TimeSignature six_eight{6, 8};
    CHECK(musical_to_qn({1, 2, 0}, six_eight) == 0.5);
    CHECK(musical_to_qn({2, 1, 0}, six_eight) == 3.0);
    const rpos::MusicalPosition six = qn_to_musical(3.0, six_eight);
    CHECK(six.bar == 2);
    CHECK(six.beat == 1);
    CHECK(six.tick == 0);

    for (int bar = 1; bar <= 8; ++bar) {
      for (int beat = 1; beat <= 4; ++beat) {
        const rpos::MusicalPosition original{bar, beat, 0};
        const rpos::MusicalPosition back = qn_to_musical(musical_to_qn(original, four_four), four_four);
        CHECK(rpos::musical_positions_equal(original, back));
      }
    }
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_sec","command":{"type":"create_section","parameters":{"name":"Chorus","type":"chorus","start":{"bar":1,"beat":1},"lengthBars":8}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateSection);
    CHECK(decoded.command.create_section.name == "Chorus");
    CHECK(decoded.command.create_section.section_type == "chorus");
    CHECK(decoded.command.create_section.time.start.bar.has_value());
    CHECK(*decoded.command.create_section.time.start.bar == 1);
    CHECK(decoded.command.create_section.time.length_bars.has_value());
    CHECK(*decoded.command.create_section.time.length_bars == 8.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badsec","command":{"type":"create_section","parameters":{"name":"Chorus","type":"nope","start":{"bar":1},"lengthBars":8}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_updsec","command":{"type":"update_section","parameters":{"sectionId":"section_abc","name":"Dream Verse","lengthBars":16}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::UpdateSection);
    CHECK(decoded.command.update_section.section_id == "section_abc");
    CHECK(decoded.command.update_section.name == "Dream Verse");
    CHECK(decoded.command.update_section.time.length_bars.has_value());
    CHECK(*decoded.command.update_section.time.length_bars == 16.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_updsec_empty","command":{"type":"update_section","parameters":{"sectionId":"section_abc"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_tx","command":{"type":"execute_transaction","parameters":{"instruction":"Create a chorus","commands":[{"type":"create_track","parameters":{"name":"Piano"}},{"type":"create_midi_item","parameters":{"trackId":"$0.trackId","start":{"bar":1},"lengthBars":8}}]}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::ExecuteTransaction);
    CHECK(decoded.command.execute_transaction.instruction == "Create a chorus");
    CHECK(decoded.command.execute_transaction.commands.size() == 2);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_nested","command":{"type":"execute_transaction","parameters":{"instruction":"Nope","commands":[{"type":"undo"}]}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badref","command":{"type":"execute_transaction","parameters":{"instruction":"Nope","commands":[{"type":"create_track","parameters":{"name":"Piano"}},{"type":"set_track_volume","parameters":{"trackId":"$5.trackId","volume":0.5}}]}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
  }

  {
    const auto decoded = parse_request_line(R"({"requestId":"req_hist","command":{"type":"get_history"}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetHistory);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    CHECK(rpos::infer_section_type("Chorus 1") == "chorus");
    CHECK(rpos::infer_section_type("Pre-Chorus") == "pre_chorus");
    CHECK(rpos::infer_section_type("Verse") == "verse");
    CHECK(rpos::infer_section_type("Something") == "custom");
    CHECK(rpos::normalize_section_type("pre-chorus").value_or("") == "pre_chorus");
    CHECK(!rpos::normalize_section_type("nope"));
  }

  {
    int index = -1;
    std::string field;
    CHECK(rpos::parse_result_ref("$0.trackId", &index, &field));
    CHECK(index == 0);
    CHECK(field == "trackId");
    CHECK(!rpos::parse_result_ref("track_abc", &index, &field));
    CHECK(!rpos::parse_result_ref("$0", &index, &field));

    nlohmann::json params = {{"trackId", "$0.trackId"}};
    std::string error;
    CHECK(rpos::subst_refs_for_validation(params, 1, &error));
    CHECK(params["trackId"] == "track_placeholder");

    nlohmann::json live = {{"trackId", "$0.trackId"}};
    std::vector<nlohmann::json> results = { {{"trackId", "track_abc"}} };
    CHECK(rpos::apply_result_refs(live, results, &error));
    CHECK(live["trackId"] == "track_abc");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_prog","command":{"type":"create_chord_progression","parameters":{"key":"D","mode":"major","progression":["I","V","vi","IV"],"bars":8}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateChordProgression);
    CHECK(decoded.command.create_chord_progression.key == "D");
    CHECK(decoded.command.create_chord_progression.mode == "major");
    CHECK(decoded.command.create_chord_progression.progression.size() == 4);
    CHECK(decoded.command.create_chord_progression.progression[2] == "vi");
    CHECK(decoded.command.create_chord_progression.bars.has_value());
    CHECK(*decoded.command.create_chord_progression.bars == 8.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badprog","command":{"type":"create_chord_progression","parameters":{"key":"D","progression":["I","nope"],"bars":8}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_nokey","command":{"type":"create_chord_progression","parameters":{"progression":["I","V"],"bars":8}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_tempo","command":{"type":"set_tempo","parameters":{"bpm":92}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::SetTempo);
    CHECK(decoded.command.set_tempo.bpm.has_value());
    CHECK(*decoded.command.set_tempo.bpm == 92.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badtempo","command":{"type":"set_tempo","parameters":{"bpm":0}}})");
    CHECK(decoded.ok);
    const auto validated = validate_command(decoded.command);
    CHECK(!validated.ok);
    CHECK(validated.error.error->code == rpos::kErrorValidation);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_an","command":{"type":"analyze_source","parameters":{"itemId":"item_abc"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::AnalyzeSource);
    CHECK(decoded.command.analyze_source.item_id == "item_abc");
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(R"({"requestId":"req_an0","command":{"type":"analyze_source"}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_sel","command":{"type":"select_item","parameters":{"itemId":"item_abc"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::SelectItem);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_wav","command":{"type":"create_audio_item","parameters":{"trackId":"track_abc","path":"C:\\tmp\\click.wav","startSeconds":0}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateAudioItem);
    CHECK(decoded.command.create_audio_item.path.find(".wav") != std::string::npos);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_badwav","command":{"type":"create_audio_item","parameters":{"trackId":"track_abc","path":"C:\\tmp\\click.mp3"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_acc","command":{"type":"create_accompaniment","parameters":{"itemId":"item_abc","roles":["drums"],"density":0.5}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateAccompaniment);
    CHECK(decoded.command.create_accompaniment.item_id == "item_abc");
    CHECK(decoded.command.create_accompaniment.roles.size() == 1);
    CHECK(decoded.command.create_accompaniment.roles[0] == "drums");
    CHECK(decoded.command.create_accompaniment.density.has_value());
    CHECK(*decoded.command.create_accompaniment.density == 0.5);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_acc0","command":{"type":"create_accompaniment","parameters":{"roles":["drums"]}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_accboth","command":{"type":"create_accompaniment","parameters":{"roles":["drums","bass"]}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_accbass","command":{"type":"create_accompaniment","parameters":{"roles":["bass"]}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_acckeys","command":{"type":"create_accompaniment","parameters":{"roles":["keys"]}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_accnone","command":{"type":"create_accompaniment"}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_part","command":{"type":"create_midi_part","parameters":{"role":"melody","style":"dream_pop","key":"A","mode":"minor","bars":8}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CreateMidiPart);
    CHECK(decoded.command.create_midi_part.role == "melody");
    CHECK(decoded.command.create_midi_part.style == "dream_pop");
    CHECK(decoded.command.create_midi_part.key == "A");
    CHECK(decoded.command.create_midi_part.mode == "minor");
    CHECK(decoded.command.create_midi_part.bars.has_value());
    CHECK(*decoded.command.create_midi_part.bars == 8.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_part_default","command":{"type":"create_midi_part","parameters":{"role":"bass"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_part_empty","command":{"type":"create_midi_part","parameters":{"role":"melody","trackId":""}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_part_badrole","command":{"type":"create_midi_part","parameters":{"role":"drums"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_part_style","command":{"type":"create_midi_part","parameters":{"role":"melody","style":"shoegaze"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_arr","command":{"type":"transform_section","parameters":{"transform":"increase_energy","sectionType":"chorus","occurrence":2,"amount":0.6}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::TransformSection);
    CHECK(decoded.command.transform_section.transform == "increase_energy");
    CHECK(decoded.command.transform_section.section_type == "chorus");
    CHECK(decoded.command.transform_section.occurrence.has_value());
    CHECK(*decoded.command.transform_section.occurrence == 2);
    CHECK(decoded.command.transform_section.amount.has_value());
    CHECK(*decoded.command.transform_section.amount == 0.6);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_arrid","command":{"type":"transform_section","parameters":{"transform":"add_layer","sectionId":"section_abc","layerRole":"pad"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.transform_section.layer_role == "pad");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_arrbad","command":{"type":"transform_section","parameters":{"transform":"explode","sectionType":"chorus"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_arrnone","command":{"type":"transform_section","parameters":{"transform":"increase_energy"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mix","command":{"type":"apply_mix","parameters":{"intent":"move_backward","target":"guitar","amount":0.6}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::ApplyMix);
    CHECK(decoded.command.apply_mix.intent == "move_backward");
    CHECK(decoded.command.apply_mix.target == "guitar");
    CHECK(decoded.command.apply_mix.amount.has_value());
    CHECK(*decoded.command.apply_mix.amount == 0.6);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_sound","command":{"type":"apply_sound","parameters":{"intent":"make_dreamier","target":"guitar","amount":0.6}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::ApplySound);
    CHECK(decoded.command.apply_sound.intent == "make_dreamier");
    CHECK(decoded.command.apply_sound.target == "guitar");
    CHECK(decoded.command.apply_sound.amount.has_value());
    CHECK(*decoded.command.apply_sound.amount == 0.6);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_soundcopy","command":{"type":"apply_sound","parameters":{"intent":"copy_fx_chain","source":"Guitar 1","target":"Guitar 2"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.apply_sound.source == "Guitar 1");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_soundnone","command":{"type":"apply_sound","parameters":{"intent":"make_dreamier"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mixpan","command":{"type":"apply_mix","parameters":{"intent":"set_pan","trackId":"track_abc","pan":-0.35}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.apply_mix.pan.has_value());
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mixpanbad","command":{"type":"apply_mix","parameters":{"intent":"set_pan","target":"guitar"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mixdream","command":{"type":"apply_mix","parameters":{"intent":"make_dreamier","target":"guitar"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(R"({"requestId":"req_plug","command":{"type":"get_installed_plugins"}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetInstalledPlugins);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_plugq","command":{"type":"get_installed_plugins","parameters":{"query":"ReaEQ","limit":50}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.get_installed_plugins.query == "ReaEQ");
    CHECK(decoded.command.get_installed_plugins.limit.has_value());
    CHECK(*decoded.command.get_installed_plugins.limit == 50);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insfx","command":{"type":"insert_fx","parameters":{"trackId":"track_abc","name":"ReaEQ"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::InsertFx);
    CHECK(decoded.command.insert_fx.track_id == "track_abc");
    CHECK(decoded.command.insert_fx.name == "ReaEQ");
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insfxbad","command":{"type":"insert_fx","parameters":{"trackId":"track_abc"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_chain","command":{"type":"get_fx_chain","parameters":{"trackId":"track_abc"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetFxChain);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_fxp","command":{"type":"get_fx_parameters","parameters":{"trackId":"track_abc","fxId":"fx_guid"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.fx_slot.fx_id == "fx_guid");
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_fxpnone","command":{"type":"get_fx_parameters","parameters":{"trackId":"track_abc"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_setfx","command":{"type":"set_fx_parameter","parameters":{"trackId":"track_abc","index":0,"paramName":"Gain","value":0.25}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::SetFxParameter);
    CHECK(decoded.command.set_fx_parameter.param_name == "Gain");
    CHECK(decoded.command.set_fx_parameter.value.has_value());
    CHECK(*decoded.command.set_fx_parameter.value == 0.25);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_enfx","command":{"type":"enable_fx","parameters":{"trackId":"track_abc","index":0}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_rmfx","command":{"type":"remove_fx","parameters":{"trackId":"track_abc","fxId":"fx_guid"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::RemoveFx);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_auto","command":{"type":"apply_effect_automation","parameters":{"intent":"increase_reverb","target":"guitar","start":{"bar":1,"beat":1,"tick":0},"lengthBars":4}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::ApplyEffectAutomation);
    CHECK(decoded.command.apply_effect_automation.intent == "increase_reverb");
    CHECK(decoded.command.apply_effect_automation.target == "guitar");
    CHECK(decoded.command.apply_effect_automation.time.start.bar.has_value());
    CHECK(*decoded.command.apply_effect_automation.time.start.bar == 1);
    CHECK(decoded.command.apply_effect_automation.time.length_bars.has_value());
    CHECK(*decoded.command.apply_effect_automation.time.length_bars == 4.0);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_autochorus","command":{"type":"apply_effect_automation","parameters":{"intent":"increase_reverb","trackId":"track_abc","sectionType":"chorus","amount":0.6}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.apply_effect_automation.section_type == "chorus");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_autofb","command":{"type":"apply_effect_automation","parameters":{"intent":"rise_feedback","target":"guitar","bars":2}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_autogate","command":{"type":"apply_effect_automation","parameters":{"intent":"only_in_section","target":"guitar","sectionType":"bridge"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_autonone","command":{"type":"apply_effect_automation","parameters":{"intent":"increase_reverb","target":"guitar"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_getauto","command":{"type":"get_automation","parameters":{"trackId":"track_abc"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetAutomation);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_addpt","command":{"type":"add_automation_point","parameters":{"trackId":"track_abc","fxId":"fx_slot","paramIndex":0,"startSeconds":1.0,"value":0.4}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::AddAutomationPoint);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.add_automation_point.value.has_value());
    CHECK(*decoded.command.add_automation_point.value == 0.4);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_snap","command":{"type":"get_project_snapshot","parameters":{"attachAnalysis":false,"pluginLimit":32}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetProjectSnapshot);
    CHECK(decoded.command.get_project_snapshot.attach_analysis == false);
    CHECK(decoded.command.get_project_snapshot.plugin_limit.has_value());
    CHECK(*decoded.command.get_project_snapshot.plugin_limit == 32);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_selctx","command":{"type":"get_selected_context"}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetSelectedContext);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_secctx","command":{"type":"get_section_context","parameters":{"sectionType":"chorus","occurrence":2}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::GetSectionContext);
    CHECK(decoded.command.get_section_context.section_type == "chorus");
    CHECK(decoded.command.get_section_context.occurrence.has_value());
    CHECK(*decoded.command.get_section_context.occurrence == 2);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_secnone","command":{"type":"get_section_context","parameters":{}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_addptbad","command":{"type":"add_automation_point","parameters":{"trackId":"track_abc","fxId":"fx_slot","paramIndex":0,"startSeconds":1.0,"value":1.5}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_fxref","command":{"type":"execute_transaction","parameters":{"instruction":"Insert ReaEQ","commands":[{"type":"create_track","parameters":{"name":"FX"}},{"type":"insert_fx","parameters":{"trackId":"$0.trackId","name":"ReaEQ"}},{"type":"set_fx_parameter","parameters":{"trackId":"$0.trackId","fxId":"$1.fxId","paramIndex":0,"value":0.2}}]}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_lua","command":{"type":"run_reascript","parameters":{"jobText":"action=replace_all\ntrackName=Prototype Melody\n"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::RunReaScript);
    CHECK(decoded.command.run_reascript.job_text.find("replace_all") != std::string::npos);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_luabad","command":{"type":"run_reascript","parameters":{"script":"evil.lua","jobText":"x"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_luaempty","command":{"type":"run_reascript","parameters":{}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(R"({"requestId":"req_mixall","command":{"type":"analyze_mix"}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::AnalyzeMix);
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mixsec","command":{"type":"analyze_mix","parameters":{"scope":"section","sectionType":"chorus","occurrence":1}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.analyze_mix.target.scope == "section");
    CHECK(decoded.command.analyze_mix.target.section_type == "chorus");
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mixrange","command":{"type":"analyze_mix","parameters":{"scope":"range","startSeconds":1.0,"endSeconds":3.5}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.analyze_mix.target.end_seconds.has_value());
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_mixbad","command":{"type":"analyze_mix","parameters":{"scope":"stems"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_cmp","command":{"type":"compare_mix","parameters":{"a":{"scope":"section","sectionType":"verse"},"b":{"scope":"section","sectionType":"chorus"},"intent":"bigger"}}})");
    CHECK(decoded.ok);
    CHECK(decoded.command.type == rpos::CommandType::CompareMix);
    CHECK(decoded.command.compare_mix.has_a);
    CHECK(decoded.command.compare_mix.has_b);
    CHECK(decoded.command.compare_mix.intent == "bigger");
    CHECK(decoded.command.compare_mix.a.section_type == "verse");
    CHECK(validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_cmpnone","command":{"type":"compare_mix","parameters":{"intent":"bigger"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_cmpintent","command":{"type":"compare_mix","parameters":{"a":{"scope":"entire"},"b":{"scope":"entire"},"intent":"louder"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_master","command":{"type":"apply_master","parameters":{"intent":"streaming","keepDynamic":true}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.type == rpos::CommandType::ApplyMaster);
    CHECK(decoded.command.apply_master.intent == "streaming");
    CHECK(decoded.command.apply_master.keep_dynamic.has_value());
    CHECK(*decoded.command.apply_master.keep_dynamic);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_masterdry","command":{"type":"apply_master","parameters":{"intent":"loud","dryRun":true,"scope":"range","startSeconds":1.0,"endSeconds":4.0}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.apply_master.dry_run.has_value());
    CHECK(*decoded.command.apply_master.dry_run);
    CHECK(decoded.command.apply_master.target.scope == "range");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_masterbad","command":{"type":"apply_master","parameters":{"intent":"jazz"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_dsp","command":{"type":"validate_dsp_graph","parameters":{"graph":{"type":"effect_graph","id":"graph_gain","name":"Gain","version":1,"nodes":[{"id":"gain_1","type":"gain","parameters":{"gainDb":0}}],"connections":[["input","gain_1"],["gain_1","output"]]}}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.type == rpos::CommandType::ValidateDspGraph);
    CHECK(decoded.command.validate_dsp_graph.graph["name"] == "Gain");
    CHECK(decoded.command.validate_dsp_graph.graph["nodes"].size() == 1);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_dsptop","command":{"type":"validate_dsp_graph","parameters":{"type":"effect_graph","name":"Top Gain","version":1,"nodes":[{"id":"gain_1","type":"gain","parameters":{"gainDb":0}}],"connections":[["input","gain_1"],["gain_1","output"]]}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.validate_dsp_graph.graph["name"] == "Top Gain");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_dspempty","command":{"type":"validate_dsp_graph","parameters":{}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insgen","command":{"type":"insert_generated_fx","parameters":{"trackId":"track_abc","intent":"dark_tape_delay"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.type == rpos::CommandType::InsertGeneratedFx);
    CHECK(decoded.command.insert_generated_fx.track_id == "track_abc");
    CHECK(decoded.command.insert_generated_fx.intent == "dark_tape_delay");
    CHECK(decoded.command.insert_generated_fx.source_track_id.empty());
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insgenreact","command":{"type":"insert_generated_fx","parameters":{"trackId":"track_abc","intent":"darken_on_kick","sourceTrackId":"track_kick"}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.insert_generated_fx.intent == "darken_on_kick");
    CHECK(decoded.command.insert_generated_fx.source_track_id == "track_kick");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insgenbadsrc","command":{"type":"insert_generated_fx","parameters":{"trackId":"track_abc","intent":"darken_on_kick","sourceTrackId":"kick"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insgengraph","command":{"type":"insert_generated_fx","parameters":{"trackId":"track_abc","graph":{"type":"effect_graph","name":"Gain","version":1,"nodes":[{"id":"gain_1","type":"gain","parameters":{"gainDb":0}}],"connections":[["input","gain_1"],["gain_1","output"]]}}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.insert_generated_fx.graph["name"] == "Gain");
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insgenbad","command":{"type":"insert_generated_fx","parameters":{"trackId":"track_abc"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_macro","command":{"type":"set_effect_macro","parameters":{"trackId":"track_abc","fxId":"fx_1","macro":"Instability","amount":0.15}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.type == rpos::CommandType::SetEffectMacro);
    CHECK(decoded.command.set_effect_macro.macro == "Instability");
    CHECK(decoded.command.set_effect_macro.amount.has_value());
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_macroboth","command":{"type":"set_effect_macro","parameters":{"trackId":"track_abc","macro":"Melt","value":0.8,"delta":0.1}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_allow","command":{"type":"get_plugin_allowlist"}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.type == rpos::CommandType::GetPluginAllowlist);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_inst","command":{"type":"install_plugin","parameters":{"id":"allowlist_passthrough","dryRun":true}}})");
    CHECK(decoded.ok);
    CHECK(validate_command(decoded.command).ok);
    CHECK(decoded.command.install_plugin.id == "allowlist_passthrough");
    CHECK(decoded.command.install_plugin.dry_run);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_insturl","command":{"type":"install_plugin","parameters":{"id":"x","url":"https://example.com/a.jsfx"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  {
    const auto decoded = parse_request_line(
        R"({"requestId":"req_instq","command":{"type":"install_plugin","parameters":{"id":"x","query":"serum"}}})");
    CHECK(decoded.ok);
    CHECK(!validate_command(decoded.command).ok);
  }

  std::printf("protocol_tests: ok\n");
  return 0;
}
