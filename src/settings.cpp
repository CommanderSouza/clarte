#include "settings.h"

#include <fstream>
#include <glib.h>
#include <nlohmann/json.hpp>
#include <sstream>

namespace clarte {
namespace {
using Json = nlohmann::json;

std::size_t index(const Json& root, const char* key, std::size_t count, std::size_t fallback) {
  const auto it = root.find(key);
  if (it == root.end() || !it->is_number_unsigned()) {
    return fallback;
  }
  const auto value = it->get<std::size_t>();
  return value < count ? value : fallback;
}
} // namespace

Settings parseSettings(const std::string& text) {
  Settings settings;
  const auto root = Json::parse(text, nullptr, false);
  if (!root.is_object()) {
    return settings;
  }
  settings.mode = index(root, "mode", 5, 0);
  settings.base = index(root, "base", 4, 2);
  settings.category = index(root, "category", 64, 0);
  settings.radians = root.value("radians", false);
  settings.fraction = root.value("fraction", false);
  return settings;
}

std::string serializeSettings(const Settings& settings) {
  const Json root = {{"mode", settings.mode},         {"base", settings.base},
                     {"category", settings.category}, {"radians", settings.radians},
                     {"fraction", settings.fraction}};
  return root.dump(1) + "\n";
}

Settings loadSettings(const std::filesystem::path& file) {
  std::ifstream input(file);
  if (!input) {
    return {};
  }
  std::stringstream text;
  text << input.rdbuf();
  return parseSettings(text.str());
}

bool saveSettings(const std::filesystem::path& file, const Settings& settings) {
  const auto content = serializeSettings(settings);
  g_mkdir_with_parents(file.parent_path().c_str(), 0700);
  GError* error = nullptr;
  if (!g_file_set_contents_full(file.c_str(), content.data(), static_cast<gssize>(content.size()),
                                G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error)) {
    g_warning("Clarté: could not save %s: %s", file.c_str(), error->message);
    g_clear_error(&error);
    return false;
  }
  return true;
}

std::filesystem::path defaultSettingsFile() {
  return std::filesystem::path(g_get_user_state_dir()) / "clarte" / "settings.json";
}

} // namespace clarte
