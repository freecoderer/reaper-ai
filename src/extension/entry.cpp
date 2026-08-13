#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include "executor/dispatcher.h"
#include "ipc/server.h"
#include "utility/log.h"
#include "utility/version.h"

#include <string>

namespace {

void timer_tick() {
  rpos::dispatch_pending();
}

void shutdown_extension() {
  rpos::stop_ipc_server();
  if (plugin_register) {
    plugin_register("-timer", reinterpret_cast<void*>(timer_tick));
  }
  rpos::log_info("unloaded");
  rpos::log_shutdown();
}

}  // namespace

extern "C" REAPER_PLUGIN_DLL_EXPORT int REAPER_PLUGIN_ENTRYPOINT(REAPER_PLUGIN_HINSTANCE,
                                                                reaper_plugin_info_t* rec) {
  if (!rec) {
    shutdown_extension();
    return 0;
  }

  if (rec->caller_version != REAPER_PLUGIN_VERSION || !rec->GetFunc) {
    return 0;
  }

  if (REAPERAPI_LoadAPI(rec->GetFunc) != 0) {
    return 0;
  }

  const char* resource_path = GetResourcePath ? GetResourcePath() : nullptr;
  rpos::log_init(resource_path);
  rpos::log_info(std::string("loaded ") + rpos::kExtensionName + " " + rpos::kExtensionVersion);

  if (plugin_register) {
    plugin_register("timer", reinterpret_cast<void*>(timer_tick));
  }

  if (!rpos::start_ipc_server(rpos::kIpcPort)) {
    rpos::log_info("IPC bind failed on 127.0.0.1:19847");
    if (ShowConsoleMsg) {
      ShowConsoleMsg("reaper_production_os: IPC bind failed on 127.0.0.1:19847\n");
    }
  } else {
    rpos::log_info("IPC listening on 127.0.0.1:19847");
  }

  if (ShowConsoleMsg) {
    ShowConsoleMsg("reaper_production_os: loaded\n");
  }
  return 1;
}
