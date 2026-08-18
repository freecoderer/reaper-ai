#pragma once

namespace rpos {

inline constexpr const char* kExtensionName = "reaper_production_os";
inline constexpr const char* kExtensionVersion = "0.18.0";
inline constexpr unsigned kIpcPort = 19847;
inline constexpr int kMaxMessageBytes = 1024 * 1024;
inline constexpr int kExecuteTimeoutMs = 5000;
inline constexpr int kAnalyzeTimeoutMs = 20000;

}  // namespace rpos
