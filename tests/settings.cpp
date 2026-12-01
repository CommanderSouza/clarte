#include "settings.h"

#include <cstdlib>
#include <print>

using namespace clarte;

int main() {
  int failures = 0;
  const auto check = [&failures](bool condition, const char* what) {
    if (!condition) {
      std::println(stderr, "FAIL: {}", what);
      ++failures;
    }
  };
  const Settings settings{.mode = 2, .base = 3, .category = 4, .radians = true, .fraction = true};
  check(parseSettings(serializeSettings(settings)) == settings, "round-trip keeps every field");
  check(parseSettings("garbage") == Settings{}, "garbage gives defaults");
  const auto clamped = parseSettings(R"({"mode": 9, "base": 7, "radians": true})");
  check(clamped.mode == 0 && clamped.base == 2 && clamped.radians, "out-of-range indexes fall back");
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
