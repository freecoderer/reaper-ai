#pragma once

namespace rpos {

class UndoBlock {
 public:
  explicit UndoBlock(const char* description);
  ~UndoBlock();

  UndoBlock(const UndoBlock&) = delete;
  UndoBlock& operator=(const UndoBlock&) = delete;

 private:
  const char* description_;
};

const char* current_undo_label();
bool perform_undo();

}  // namespace rpos
