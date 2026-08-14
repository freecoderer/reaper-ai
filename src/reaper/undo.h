#pragma once

class MediaItem;

namespace rpos {

class UndoBlock {
 public:
  explicit UndoBlock(const char* description, int flags = -1);
  ~UndoBlock();

  UndoBlock(const UndoBlock&) = delete;
  UndoBlock& operator=(const UndoBlock&) = delete;

 private:
  const char* description_;
  int flags_;
};

bool undo_group_active();
void commit_undo(const char* description, int flags);
void commit_item_undo(const char* description, MediaItem* item);
const char* current_undo_label();
const char* current_redo_label();
bool perform_undo();
bool perform_redo();

}  // namespace rpos
