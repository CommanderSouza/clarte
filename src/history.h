#pragma once

#include <string>
#include <vector>

struct sqlite3;

namespace clarte {

struct HistoryEntry {
  std::string expression;
  std::string result;
  int base = 10;
  bool programmer = false;
  bool radians = false;
  bool fraction = false;
  bool approximate = false;
};

class History {
public:
  History();
  ~History();
  History(const History&) = delete;
  History& operator=(const History&) = delete;

  std::vector<HistoryEntry> recent() const;
  bool add(const HistoryEntry& entry);
  bool clear();

private:
  sqlite3* m_db = nullptr;
};

} // namespace clarte
