#include "app/main_loop.h"
#include "noctalia_corners.h"
#include "app/palette_watcher.h"
#include "clarte_config.h"
#include "clipboard.h"
#include "core/application_identity.h"
#include "core/files/resource_paths.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "engine.h"
#include "event_loop/deferred_call_poll_source.h"
#include "event_loop/glib_poll_source.h"
#include "event_loop/timer_poll_source.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "render/text/system_font.h"
#include "ui/controls/input.h"
#include "ui/palette_file.h"
#include "ui/style.h"
#include "wayland/key_repeat_poll_source.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "window.h"

#include <clocale>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <print>
#include <stdexcept>
#include <string>
#include <string_view>

namespace fs = std::filesystem;

int main(int argc, char* argv[]) {
  const std::string_view first = argc > 1 ? argv[1] : "";
  constexpr auto usage = "Usage: clarte [-e|--evaluate EXPRESSION… | -V|--version | -h|--help]";
  if (argc == 2 && (first == "--help" || first == "-h")) {
    std::println("{}\nClarté is a native Wayland calculator. --evaluate runs without a window.", usage);
    return EXIT_SUCCESS;
  }
  if (argc == 2 && (first == "--version" || first == "-V")) {
    std::println("Clarté {}", CLARTE_VERSION);
    return EXIT_SUCCESS;
  }
  try {
    std::setlocale(LC_CTYPE, "");
    if (argc >= 3 && (first == "--evaluate" || first == "-e")) {
      // Accept the expression quoted or as separate words: clarte -e 5 km to mi
      std::string expression = argv[2];
      for (int i = 3; i < argc; ++i) {
        expression.append(" ").append(argv[i]);
      }
      clarte::Engine engine;
      const auto result = engine.evaluate({.expression = std::move(expression)});
      if (!result.error.empty()) {
        std::println(stderr, "clarte: {}", result.error);
        return EXIT_FAILURE;
      }
      std::println("{}", result.text);
      return EXIT_SUCCESS;
    }
    if (argc != 1) {
      std::println(stderr, "{}", usage);
      return EXIT_FAILURE;
    }
    std::signal(SIGPIPE, SIG_IGN);
    g_set_prgname(CLARTE_APP_ID);
    g_set_application_name("Clarté");
    setApplicationIdentity({.name = "clarte", .envPrefix = "CLARTE"});
    initLogLevelFromEnvironment();

    const auto bin = fs::read_symlink("/proc/self/exe").parent_path();
    auto assets = fs::path(CLARTE_INSTALL_ASSETS_DIR);
    for (const auto& candidate : {bin / "assets", bin.parent_path() / "share/clarte/assets"}) {
      if (fs::is_regular_file(candidate / "fonts/noctalia-tabler.ttf")
          && fs::is_regular_file(candidate / "fonts/tabler.json")) {
        assets = candidate;
        break;
      }
    }
    paths::setAssetRoots({.application = assets, .library = assets});
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](std::uint32_t sym, std::uint32_t modifiers) {
      return modifiers == 0 && KeySymbol::isEnterOrSpace(sym);
    });
    KeybindMatcher::setMatcher(KeybindAction::Cancel, [](std::uint32_t sym, std::uint32_t modifiers) {
      return modifiers == 0 && sym == XKB_KEY_Escape;
    });
    for (const auto& [action, sym] : {std::pair{KeybindAction::Left, XKB_KEY_Left},
                                     std::pair{KeybindAction::Right, XKB_KEY_Right},
                                     std::pair{KeybindAction::Up, XKB_KEY_Up},
                                     std::pair{KeybindAction::Down, XKB_KEY_Down}}) {
      KeybindMatcher::setMatcher(action, [sym](std::uint32_t key, std::uint32_t modifiers) {
        return modifiers == 0 && key == static_cast<std::uint32_t>(sym);
      });
    }
    Input::setValidateKeyMatcher([](std::uint32_t sym, std::uint32_t modifiers) {
      return modifiers == 0 && KeySymbol::isEnter(sym);
    });

    GlibPollSource glib;
    noctalia::CornerWatcher corners;
    setPalette(luciole::defaultPalette(luciole::ColorScheme::Dark));
    luciole::PaletteWatcher palette(luciole::ColorScheme::Auto);
    TextInputService textInput;
    WaylandConnection connection;
    auto& clipboard = connection.extension<clarte::Clipboard>();
    if (!connection.connect()) {
      throw std::runtime_error("could not connect to Wayland: " + connection.describeDisplayError());
    }
    connection.setTextInputService(&textInput);
    clipboard.start();
    Input::setTextClipboard(&clipboard);
    struct ClipboardBinding {
      ~ClipboardBinding() { Input::setTextClipboard(nullptr); }
    } clipboardBinding;

    GlSharedContext graphics;
    graphics.initialize(connection.display());
    RenderContext renderer;
    renderer.initialize(graphics);
    text::refreshSystemFont();
    renderer.setTextFontFamily(text::resolveFontFamily(""));
    renderer.setTextScale(text::currentSystemFont().textScale(Style::fontSizeBody));

    clarte::Window window(connection, renderer, textInput, clipboard);
    TimerPollSource timers;
    DeferredCallPollSource deferred;
    KeyRepeatPollSource repeat(connection);
    MainLoop loop(connection, {&glib, &timers, &deferred, &repeat}, [&window] { return window.running(); });
    loop.run();
  } catch (const std::exception& error) {
    std::println(stderr, "clarte: {}", error.what());
    return EXIT_FAILURE;
  }
}
