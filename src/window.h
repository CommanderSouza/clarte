#pragma once

#include "core/timer_manager.h"
#include "engine.h"
#include "history.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "settings.h"
#include "ui/controls/select_dropdown_popup.h"
#include "wayland/toplevel_surface.h"

#include <array>
#include <future>
#include <memory>
#include <string_view>
#include <vector>

class Box;
class Button;
class ContextMenuControl;
class Flex;
class InputArea;
class Input;
class Label;
class RenderContext;
class Renderer;
class ScrollView;
class Segmented;
class Select;
class TextInputService;
struct KeyboardEvent;
struct LayoutRect;
struct PointerEvent;

namespace clarte {

class Clipboard;

class Window {
public:
  Window(WaylandConnection& connection, RenderContext& renderer, TextInputService& textInput, Clipboard& clipboard);
  ~Window();
  bool running() const { return m_running; }

private:
  enum Mode : std::size_t { Basic, Scientific, Programmer, Financial, Conversion, ModeCount };
  enum class Panel { Keypad, History, Help };
  enum class Menu { None, Modes, Main };
  enum MenuAction : int { CopyResult = 100, ClearExpression, Fractions, Radians, ShowHistory, ClearHistory, Shortcuts };

  static constexpr float headerHeight = 46.0F;

  // window.cpp
  void build();
  void buildHeader();
  void buildDisplay();
  void buildPanels();
  void buildMenu();
  void buildConfirm();
  void layout();
  void layoutHeader(Renderer& renderer, float width);
  void layoutDisplay(Renderer& renderer, const LayoutRect& rect);
  void pointer(const PointerEvent& event);
  void key(const KeyboardEvent& event);
  void show(Panel panel);
  void setMode(Mode mode);
  void setMenu(Menu menu);
  void runMenu(int id);
  void setRadians(bool radians);
  void setFraction(bool fraction);
  void storeSettings();
  void askClearHistory();
  void closeConfirm();
  void clearHistory();
  void updateResult();
  void markEdited();
  void updateResultTone();
  void updateHistory();
  void updateStatus(std::string text = {}, bool error = false);
  void copyResult();
  void focusInput();
  void replace(std::string_view text);
  void insert(std::string_view text, bool continuation = false);
  void insertFunction(std::string_view name, std::string_view signature = {});
  void backspace();
  void clear();
  void negate();
  void submit();
  void finish();
  void recall(const HistoryEntry& entry);

  // keypads.cpp
  void buildKeys();
  void buildTools();
  void layoutKeys(Renderer& renderer, const LayoutRect& rect);
  void layoutTools(Renderer& renderer, const LayoutRect& rect);
  float toolsHeight() const;
  void setBase(std::size_t index);
  void updateBaseKeys();
  void updateUnits(bool resetSelection = true);
  void swapUnits();
  void useExpressionCategory();

  WaylandConnection& m_connection;
  Clipboard& m_clipboard;
  AnimationManager m_animations;
  SelectDropdownPopup m_dropdown;
  std::unique_ptr<Box> m_root;
  ToplevelSurface m_surface;
  InputDispatcher m_input;
  History m_history;
  std::filesystem::path m_settingsFile = defaultSettingsFile();
  Settings m_settings;
  std::unique_ptr<Engine> m_engine;
  std::future<Result> m_pending;
  Timer m_resultTimer;
  Evaluation m_request;
  Result m_result;
  std::size_t m_editRevision = 0;
  std::size_t m_submissionRevision = 0;
  std::size_t m_resultRevision = 0;
  std::string m_lastInput;
  std::string m_hint;
  Mode m_mode = Basic;
  Panel m_panel = Panel::Keypad;
  Menu m_menuKind = Menu::None;
  std::size_t m_baseIndex = 2;
  bool m_running = true;
  bool m_radians = false;
  bool m_fraction = false;
  bool m_fresh = false;

  // Header
  Box* m_header = nullptr;
  Flex* m_headerLeft = nullptr;
  Flex* m_headerRight = nullptr;
  Label* m_title = nullptr;
  Button* m_modeButton = nullptr;
  Button* m_historyButton = nullptr;
  Button* m_menuButton = nullptr;

  // Display
  Box* m_display = nullptr;
  Input* m_expression = nullptr;
  Label* m_resultLabel = nullptr;
  Label* m_status = nullptr;
  Button* m_copy = nullptr;

  // Keypad and mode tools
  Node* m_keypad = nullptr;
  std::vector<Button*> m_keys;
  Button* m_equals = nullptr;
  std::array<Button*, 16> m_digits{};
  std::array<Button*, 3> m_decimalKeys{};
  std::array<Node*, ModeCount> m_tools{};
  std::array<std::vector<Button*>, ModeCount> m_toolKeys;
  Segmented* m_angles = nullptr;
  Button* m_exact = nullptr;
  Box* m_baseCard = nullptr;
  std::array<Box*, programmerBases.size()> m_baseRows{};
  std::array<Label*, programmerBases.size()> m_baseLabels{};
  std::array<Label*, programmerBases.size()> m_baseValues{};
  std::array<InputArea*, programmerBases.size()> m_baseHits{};
  Select* m_category = nullptr;
  Select* m_from = nullptr;
  Select* m_to = nullptr;
  Button* m_swap = nullptr;

  // Panels and menus
  ScrollView* m_historyView = nullptr;
  ScrollView* m_helpView = nullptr;
  InputArea* m_menuDismiss = nullptr;
  Box* m_menuFrame = nullptr;
  ContextMenuControl* m_menu = nullptr;
  Box* m_shade = nullptr;
  Flex* m_confirm = nullptr;
};

} // namespace clarte
