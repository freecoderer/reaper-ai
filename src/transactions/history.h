#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace rpos {

struct TransactionRecord {
  std::string id;
  std::string instruction;
  std::string undo_label;
  std::string status;
  std::vector<std::string> command_types;
  std::vector<std::string> affected_ids;
};

void record_transaction(TransactionRecord record);
nlohmann::json history_json();
void mark_history_undone(const std::string& undo_label);
void mark_history_redone(const std::string& redo_label);

}  // namespace rpos
