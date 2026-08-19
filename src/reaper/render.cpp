#include "reaper/render.h"

#include "reaper/project.h"
#include "utility/uuid.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace rpos {
namespace {

constexpr int kRenderLastSettings = 42230;
constexpr int kPollMs = 100;
constexpr int kPollMaxMs = 8000;
// 24-bit PCM WAV. Same blob as a stock RPP <RENDER_CFG> (little-endian "evaw").
constexpr const char* kWavPcm24 = "ZXZhdxgAAA==";

void sleep_ms(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

std::string cstr_from_buf(const std::vector<char>& buf) {
  if (buf.empty()) {
    return {};
  }
  return std::string(buf.data());
}

std::string get_info_string(const char* desc) {
  if (!GetSetProjectInfo_String || !desc) {
    return {};
  }
  std::vector<char> buf(4096, '\0');
  GetSetProjectInfo_String(nullptr, desc, buf.data(), false);
  return cstr_from_buf(buf);
}

bool set_info_string(const char* desc, const std::string& value) {
  if (!GetSetProjectInfo_String || !desc) {
    return false;
  }
  std::vector<char> buf(value.begin(), value.end());
  buf.push_back('\0');
  return GetSetProjectInfo_String(nullptr, desc, buf.data(), true);
}

double get_info(const char* desc) {
  if (!GetSetProjectInfo || !desc) {
    return 0.0;
  }
  return GetSetProjectInfo(nullptr, desc, 0.0, false);
}

void set_info(const char* desc, double value) {
  if (!GetSetProjectInfo || !desc) {
    return;
  }
  GetSetProjectInfo(nullptr, desc, value, true);
}

struct SavedRender {
  bool valid = false;
  double settings = 0;
  double bounds = 0;
  double start = 0;
  double end = 0;
  double srate = 0;
  double channels = 0;
  double addtoproj = 0;
  double dither = 0;
  double tailflag = 0;
  double tailms = 0;
  double normalize = 0;
  double srateuse = 0;
  std::string file;
  std::string pattern;
  std::string format;
  std::string format2;
};

SavedRender capture_render() {
  SavedRender saved;
  if (!GetSetProjectInfo || !GetSetProjectInfo_String) {
    return saved;
  }
  saved.settings = get_info("RENDER_SETTINGS");
  saved.bounds = get_info("RENDER_BOUNDSFLAG");
  saved.start = get_info("RENDER_STARTPOS");
  saved.end = get_info("RENDER_ENDPOS");
  saved.srate = get_info("RENDER_SRATE");
  saved.channels = get_info("RENDER_CHANNELS");
  saved.addtoproj = get_info("RENDER_ADDTOPROJ");
  saved.dither = get_info("RENDER_DITHER");
  saved.tailflag = get_info("RENDER_TAILFLAG");
  saved.tailms = get_info("RENDER_TAILMS");
  saved.normalize = get_info("RENDER_NORMALIZE");
  saved.srateuse = get_info("RENDER_SRATEUSE");
  saved.file = get_info_string("RENDER_FILE");
  saved.pattern = get_info_string("RENDER_PATTERN");
  saved.format = get_info_string("RENDER_FORMAT");
  saved.format2 = get_info_string("RENDER_FORMAT2");
  saved.valid = true;
  return saved;
}

void restore_render(const SavedRender& saved) {
  if (!saved.valid) {
    return;
  }
  set_info("RENDER_SETTINGS", saved.settings);
  set_info("RENDER_BOUNDSFLAG", saved.bounds);
  set_info("RENDER_STARTPOS", saved.start);
  set_info("RENDER_ENDPOS", saved.end);
  set_info("RENDER_SRATE", saved.srate);
  set_info("RENDER_CHANNELS", saved.channels);
  set_info("RENDER_ADDTOPROJ", saved.addtoproj);
  set_info("RENDER_DITHER", saved.dither);
  set_info("RENDER_TAILFLAG", saved.tailflag);
  set_info("RENDER_TAILMS", saved.tailms);
  set_info("RENDER_NORMALIZE", saved.normalize);
  set_info("RENDER_SRATEUSE", saved.srateuse);
  set_info_string("RENDER_FILE", saved.file);
  set_info_string("RENDER_PATTERN", saved.pattern);
  set_info_string("RENDER_FORMAT2", saved.format2);
  set_info_string("RENDER_FORMAT", saved.format);
}

std::optional<std::filesystem::path> find_output(const std::filesystem::path& dir, const std::string& stem) {
  std::error_code ec;
  const auto exact = dir / (stem + ".wav");
  if (std::filesystem::exists(exact, ec) && !ec) {
    const auto size = std::filesystem::file_size(exact, ec);
    if (!ec && size > 44) {
      return exact;
    }
  }
  if (!std::filesystem::exists(dir, ec) || ec) {
    return std::nullopt;
  }
  std::optional<std::filesystem::path> best;
  std::filesystem::file_time_type best_time{};
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (ec || !entry.is_regular_file(ec) || ec) {
      continue;
    }
    const auto name = entry.path().filename().string();
    if (name.rfind(stem, 0) != 0) {
      continue;
    }
    auto ext = entry.path().extension().string();
    for (char& c : ext) {
      if (c >= 'A' && c <= 'Z') {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }
    if (ext != ".wav") {
      continue;
    }
    const auto size = entry.file_size(ec);
    if (ec || size <= 44) {
      continue;
    }
    const auto written = entry.last_write_time(ec);
    if (ec) {
      continue;
    }
    if (!best || written > best_time) {
      best = entry.path();
      best_time = written;
    }
  }
  return best;
}

}  // namespace

std::optional<std::string> render_master_range(double start_seconds, double end_seconds, std::string* error) {
  auto fail = [&](const char* message) -> std::optional<std::string> {
    if (error) {
      *error = message;
    }
    return std::nullopt;
  };
  if (!GetSetProjectInfo || !GetSetProjectInfo_String || !Main_OnCommand || !GetResourcePath) {
    return fail("REAPER render APIs are unavailable.");
  }
  if (!(end_seconds > start_seconds + 0.05) || start_seconds < 0.0) {
    return fail("render range is empty.");
  }

  transport_stop();

  const char* resource = GetResourcePath();
  if (!resource || !resource[0]) {
    return fail("GetResourcePath returned empty.");
  }
  const std::filesystem::path dir = std::filesystem::path(resource) / "reaper-ai" / "renders";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    return fail("could not create reaper-ai/renders.");
  }

  std::string uuid = make_uuid();
  uuid.erase(std::remove(uuid.begin(), uuid.end(), '-'), uuid.end());
  const std::string stem = "mix_" + uuid.substr(0, 12);
  const auto expected = dir / (stem + ".wav");
  std::filesystem::remove(expected, ec);

  std::string dir_str = dir.string();
  if (!dir_str.empty() && dir_str.back() != '\\' && dir_str.back() != '/') {
    dir_str.push_back(static_cast<char>(std::filesystem::path::preferred_separator));
  }

  const SavedRender saved = capture_render();
  struct Restore {
    SavedRender saved;
    ~Restore() { restore_render(saved); }
  } restore{saved};

  // 0 = Master mix. 1 = Master mix + stems (would require a track selection).
  set_info("RENDER_SETTINGS", 0.0);
  set_info("RENDER_BOUNDSFLAG", 0.0);
  set_info("RENDER_STARTPOS", start_seconds);
  set_info("RENDER_ENDPOS", end_seconds);
  set_info("RENDER_SRATE", 48000.0);
  set_info("RENDER_SRATEUSE", 0.0);
  set_info("RENDER_CHANNELS", 2.0);
  set_info("RENDER_ADDTOPROJ", 0.0);
  set_info("RENDER_DITHER", 0.0);
  set_info("RENDER_TAILFLAG", 0.0);
  set_info("RENDER_TAILMS", 0.0);
  set_info("RENDER_NORMALIZE", 0.0);
  if (!set_info_string("RENDER_FILE", dir_str) || !set_info_string("RENDER_PATTERN", stem)) {
    return fail("could not set render path.");
  }
  set_info_string("RENDER_FORMAT2", "");
  // RENDER_FORMAT must be last (REAPER bug: earlier sets can ignore it).
  if (!set_info_string("RENDER_FORMAT", kWavPcm24)) {
    return fail("could not set WAV render format.");
  }

  Main_OnCommand(kRenderLastSettings, 0);
  if (UpdateTimeline) {
    UpdateTimeline();
  }

  std::optional<std::filesystem::path> found;
  int waited = 0;
  while (waited <= kPollMaxMs) {
    found = find_output(dir, stem);
    if (found) {
      break;
    }
    sleep_ms(kPollMs);
    waited += kPollMs;
  }
  if (!found) {
    const std::string file = get_info_string("RENDER_FILE");
    const std::string pattern = get_info_string("RENDER_PATTERN");
    const double start = get_info("RENDER_STARTPOS");
    const double end = get_info("RENDER_ENDPOS");
    std::string message = "native render did not produce a WAV file. file=";
    message += file;
    message += " pattern=";
    message += pattern;
    message += " start=";
    message += std::to_string(start);
    message += " end=";
    message += std::to_string(end);
    return fail(message.c_str());
  }
  return found->string();
}

}  // namespace rpos
