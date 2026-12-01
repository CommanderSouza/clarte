#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

namespace clarte {

// Choices restored on the next start.
struct Settings {
  std::size_t mode = 0;
  std::size_t base = 2; // index into programmerBases
  std::size_t category = 0;
  bool radians = false;
  bool fraction = false;

  bool operator==(const Settings&) const = default;
};

Settings parseSettings(const std::string& text);
std::string serializeSettings(const Settings& settings);
Settings loadSettings(const std::filesystem::path& file);
bool saveSettings(const std::filesystem::path& file, const Settings& settings);
std::filesystem::path defaultSettingsFile();

} // namespace clarte
