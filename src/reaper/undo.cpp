#include "reaper/undo.h"

#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#ifndef UNDO_STATE_ALL
#define UNDO_STATE_ALL -1
#endif

namespace rpos {

UndoBlock::UndoBlock(const char* description) : description_(description ? description : "AI") {
  if (Undo_BeginBlock2) {
    Undo_BeginBlock2(nullptr);
  }
}

UndoBlock::~UndoBlock() {
  if (Undo_EndBlock2) {
    const int flags = UNDO_STATE_ALL;
    Undo_EndBlock2(nullptr, description_, flags);
  }
}

const char* current_undo_label() {
  if (!Undo_CanUndo2) {
    return nullptr;
  }
  return Undo_CanUndo2(nullptr);
}

bool perform_undo() {
  if (!Undo_DoUndo2) {
    return false;
  }
  return Undo_DoUndo2(nullptr) != 0;
}

}  // namespace rpos
