#include "reaper/undo.h"

#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#include <string>
#include <vector>

#ifndef UNDO_STATE_ALL
#define UNDO_STATE_ALL -1
#endif

namespace rpos {
namespace {

struct UndoFrame {
  std::string description;
  int flags = UNDO_STATE_ALL;
};

thread_local std::vector<UndoFrame> g_undo_stack;

}  // namespace

UndoBlock::UndoBlock(const char* description, int flags) {
  if (g_undo_stack.empty() && Undo_BeginBlock2) {
    Undo_BeginBlock2(nullptr);
  }
  g_undo_stack.push_back({description ? description : "AI", flags});
}

UndoBlock::~UndoBlock() {
  if (g_undo_stack.empty()) {
    return;
  }
  UndoFrame frame = std::move(g_undo_stack.back());
  g_undo_stack.pop_back();
  if (g_undo_stack.empty() && Undo_EndBlock2) {
    Undo_EndBlock2(nullptr, frame.description.c_str(), frame.flags);
  }
}

bool undo_group_active() {
  return !g_undo_stack.empty();
}

void commit_undo(const char* description, int flags) {
  if (undo_group_active()) {
    return;
  }
  if (Undo_OnStateChangeEx2) {
    Undo_OnStateChangeEx2(nullptr, description ? description : "AI", flags, -1);
  }
}

void commit_item_undo(const char* description, MediaItem* item) {
  if (undo_group_active()) {
    if (item && UpdateItemInProject) {
      UpdateItemInProject(item);
    }
    return;
  }
  if (CSurf_FlushUndo) {
    CSurf_FlushUndo(true);
  }
  if (item && Undo_OnStateChange_Item) {
    Undo_OnStateChange_Item(nullptr, description ? description : "AI", item);
    return;
  }
  commit_undo(description, 4 /* UNDO_STATE_ITEMS */);
}

const char* current_undo_label() {
  if (!Undo_CanUndo2) {
    return nullptr;
  }
  return Undo_CanUndo2(nullptr);
}

const char* current_redo_label() {
  if (!Undo_CanRedo2) {
    return nullptr;
  }
  return Undo_CanRedo2(nullptr);
}

bool perform_undo() {
  if (!Undo_DoUndo2) {
    return false;
  }
  return Undo_DoUndo2(nullptr) != 0;
}

bool perform_redo() {
  if (!Undo_DoRedo2) {
    return false;
  }
  return Undo_DoRedo2(nullptr) != 0;
}

}  // namespace rpos
