#include "history.h"

#include <filesystem>
#include <glib.h>
#include <memory>
#include <sqlite3.h>

namespace clarte {
namespace {

using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

Statement prepare(sqlite3* db, const char* sql) {
  sqlite3_stmt* statement = nullptr;
  sqlite3_prepare_v2(db, sql, -1, &statement, nullptr);
  return Statement(statement, sqlite3_finalize);
}

std::string textAt(sqlite3_stmt* statement, int column) {
  const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(statement, column));
  return text ? std::string(text, sqlite3_column_bytes(statement, column)) : std::string{};
}

bool execute(sqlite3* db, const char* sql) {
  if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK) {
    return true;
  }
  g_warning("Clarté history: %s", sqlite3_errmsg(db));
  return false;
}

} // namespace

History::History() {
  const auto directory = std::filesystem::path(g_get_user_state_dir()) / "clarte";
  if (g_mkdir_with_parents(directory.c_str(), 0700) == 0
      && sqlite3_open((directory / "history.sqlite3").c_str(), &m_db) == SQLITE_OK) {
    sqlite3_busy_timeout(m_db, 100);
  } else {
    g_warning("Clarté history: could not open history; using this session only");
    sqlite3_close(m_db);
    sqlite3_open(":memory:", &m_db);
  }
  constexpr auto schema = R"sql(
    CREATE TABLE IF NOT EXISTS history (
      id INTEGER PRIMARY KEY,
      expression TEXT NOT NULL,
      result TEXT NOT NULL,
      base INTEGER NOT NULL,
      flags INTEGER NOT NULL
    );
    CREATE TRIGGER IF NOT EXISTS limit_history AFTER INSERT ON history BEGIN
      DELETE FROM history WHERE id <= (
        SELECT id FROM history ORDER BY id DESC LIMIT 1 OFFSET 100
      );
    END;
  )sql";
  if (!execute(m_db, schema) && sqlite3_db_filename(m_db, "main")) {
    sqlite3_close(m_db);
    sqlite3_open(":memory:", &m_db);
    execute(m_db, schema);
  }
}

History::~History() { sqlite3_close(m_db); }

std::vector<HistoryEntry> History::recent() const {
  auto statement = prepare(m_db, "SELECT expression, result, base, flags FROM history ORDER BY id DESC LIMIT 100");
  std::vector<HistoryEntry> entries;
  while (statement && sqlite3_step(statement.get()) == SQLITE_ROW) {
    const int flags = sqlite3_column_int(statement.get(), 3);
    entries.push_back({textAt(statement.get(), 0), textAt(statement.get(), 1), sqlite3_column_int(statement.get(), 2),
                       (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0});
  }
  return entries;
}

bool History::add(const HistoryEntry& entry) {
  const int flags = entry.programmer | (entry.radians << 1) | (entry.fraction << 2) | (entry.approximate << 3);
  // Pressing Enter again on the same calculation doesn't fill the list with copies.
  auto latest = prepare(m_db, "SELECT expression, result, base, flags FROM history ORDER BY id DESC LIMIT 1");
  if (latest && sqlite3_step(latest.get()) == SQLITE_ROW && textAt(latest.get(), 0) == entry.expression
      && textAt(latest.get(), 1) == entry.result && sqlite3_column_int(latest.get(), 2) == entry.base
      && sqlite3_column_int(latest.get(), 3) == flags) {
    return true;
  }
  auto statement = prepare(m_db, "INSERT INTO history (expression, result, base, flags) VALUES (?, ?, ?, ?)");
  if (!statement) {
    return false;
  }
  auto* row = statement.get();
  sqlite3_bind_text(row, 1, entry.expression.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(row, 2, entry.result.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(row, 3, entry.base);
  sqlite3_bind_int(row, 4, flags);
  return sqlite3_step(row) == SQLITE_DONE;
}

bool History::clear() { return execute(m_db, "DELETE FROM history"); }

} // namespace clarte
