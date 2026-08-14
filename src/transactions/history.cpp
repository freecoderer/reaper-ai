#include "transactions/history.h"

namespace rpos {
namespace {

constexpr std::size_t kMaxHistory = 64;
std::vector<TransactionRecord> g_history;

}  // namespace

void record_transaction(TransactionRecord record) {
  if (record.status.empty()) {
    record.status = "committed";
  }
  g_history.push_back(std::move(record));
  while (g_history.size() > kMaxHistory) {
    g_history.erase(g_history.begin());
  }
}

nlohmann::json history_json() {
  nlohmann::json transactions = nlohmann::json::array();
  for (const TransactionRecord& record : g_history) {
    transactions.push_back({
        {"transactionId", record.id},
        {"instruction", record.instruction},
        {"undoLabel", record.undo_label},
        {"status", record.status},
        {"commandTypes", record.command_types},
        {"affectedIds", record.affected_ids},
    });
  }
  return {{"transactions", std::move(transactions)}};
}

void mark_history_undone(const std::string& undo_label) {
  for (auto it = g_history.rbegin(); it != g_history.rend(); ++it) {
    if (it->status == "committed" && it->undo_label == undo_label) {
      it->status = "undone";
      return;
    }
  }
}

void mark_history_redone(const std::string& redo_label) {
  for (auto it = g_history.rbegin(); it != g_history.rend(); ++it) {
    if (it->status == "undone" && it->undo_label == redo_label) {
      it->status = "committed";
      return;
    }
  }
}

}  // namespace rpos
