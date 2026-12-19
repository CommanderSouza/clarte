#include "history.h"

#include <cstdlib>
#include <filesystem>
#include <glib.h>
#include <print>
#include <string>

using namespace clarte;

int main() {
  // Meson points XDG_STATE_HOME into the build directory; refuse to run anywhere else.
  const std::filesystem::path state = g_get_user_state_dir();
  if (state.string().find("test-home") == std::string::npos) {
    std::println(stderr, "history test needs the private test home, got {}", state.string());
    return EXIT_FAILURE;
  }
  std::filesystem::remove_all(state / "clarte");

  int failures = 0;
  const auto check = [&failures](bool condition, const char* what) {
    if (!condition) {
      std::println(stderr, "FAIL: {}", what);
      ++failures;
    }
  };
  History history;
  check(history.recent().empty(), "a new history is empty");
  check(history.add({.expression = "2 + 2", .result = "4"}), "add an entry");
  check(history.add({.expression = "2 + 2", .result = "4"}), "add the same entry again");
  check(history.recent().size() == 1, "the same calculation twice in a row is kept once");
  check(history.add({.expression = "2 + 2", .result = "4", .radians = true}), "add with other settings");
  check(history.recent().size() == 2, "a change of settings is a new entry");
  for (int i = 0; i < 120; ++i) {
    history.add({.expression = std::to_string(i), .result = std::to_string(i)});
  }
  const auto entries = history.recent();
  check(entries.size() == 100, "at most 100 entries are kept");
  check(!entries.empty() && entries.front().expression == "119", "newest entry comes first");
  {
    History again;
    check(again.recent().size() == 100, "entries survive reopening");
  }
  check(history.clear() && history.recent().empty(), "clear removes everything");
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
