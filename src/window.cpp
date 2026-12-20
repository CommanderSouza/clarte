#include "window.h"

#include "clarte_config.h"
#include "clipboard.h"
#include "core/deferred_call.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "editing.h"
#include "render/render_context.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <format>
#include <linux/input-event-codes.h>
#include <stdexcept>
#include <xkbcommon/xkbcommon.h>

namespace clarte {
namespace {

constexpr float contentMaxWidth = 540.0F;
constexpr float displayHeight = 144.0F;
constexpr float menuWidth = 260.0F;
constexpr auto tabularFigures = "tnum=1";

struct ModeInfo {
  const char* name;
  const char* glyph;
  const char* hint;
};

constexpr ModeInfo modes[] = {
    {"Basic", "calculator", "Enter to calculate  ·  Esc to clear"},
    {"Scientific", "math-function", "Functions, constants and complex numbers"},
    {"Programmer", "binary", "Integer arithmetic in the selected base"},
    {"Financial", "coin", "Select a function to see its arguments"},
    {"Convert", "arrows-exchange", "Pick units, or choose Expression for a custom conversion"},
};

std::unique_ptr<Button> iconButton(Button** out, const char* glyph, const char* tooltip, std::function<void()> click) {
  return ui::button({.out = out, .glyph = glyph, .glyphSize = Style::baseGlyphSize,
                     .controlHeight = Style::controlHeightSm, .variant = ButtonVariant::Ghost, .tooltip = tooltip,
                     .minWidth = Style::controlHeightSm, .onClick = std::move(click)});
}

std::unique_ptr<ScrollView> panel(ScrollView** out) {
  auto view = std::make_unique<ScrollView>();
  *out = view.get();
  view->setFill(clearColorSpec());
  view->setRadius(0);
  view->setViewportPaddingH(0);
  view->setViewportPaddingV(0);
  view->content()->setGap(Style::spaceSm);
  view->content()->setAlign(FlexAlign::Stretch);
  view->setVisible(false);
  return view;
}

std::unique_ptr<Label> heading(std::string text) {
  return ui::label({.text = std::move(text), .fontSize = Style::fontSizeTitle, .fontWeight = FontWeight::SemiBold,
                    .color = colorSpecFromRole(ColorRole::OnSurface)});
}

std::unique_ptr<Label> caption(std::string text, int lines = 1) {
  return ui::label({.text = std::move(text), .fontSize = Style::fontSizeCaption,
                    .color = colorSpecFromRole(ColorRole::OnSurfaceVariant), .maxLines = lines,
                    .ellipsize = TextEllipsize::End});
}

std::unique_ptr<Flex> card() {
  return ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceXs, .padding = Style::spaceMd,
                     .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow), .styleRadius = Style::radiusLg});
}

// A container whose children are all placed by hand in prepareFrame(). It must not lay its
// children out on its own: an automatic pass sizes lists and scroll views to their full content
// height, which throws away their scroll position.
class ManualBox final : public Box {
protected:
  void doLayout(Renderer&) override {}
};
class ManualNode final : public Node {
protected:
  void doLayout(Renderer&) override {}
};

// Clarté never downloads rates, so say how old the ones it used are.
std::string ratesNote(std::time_t published) {
  std::tm date{};
  char text[32];
  if (published <= 0 || !localtime_r(&published, &date) || std::strftime(text, sizeof text, "%-d %b %Y", &date) == 0) {
    return "Currency conversion uses cached exchange rates.";
  }
  return std::format("Exchange rates from {}.", text);
}

void place(Renderer& renderer, Node& node, float x, float y, float width, float height) {
  node.arrange(renderer, {x, y, width, height});
}

} // namespace

Window::Window(WaylandConnection& connection, RenderContext& renderer, TextInputService& textInput, Clipboard& clipboard)
    : m_connection(connection), m_clipboard(clipboard), m_dropdown(connection, renderer), m_surface(connection) {
  m_settings = loadSettings(m_settingsFile);
  m_mode = static_cast<Mode>(std::min<std::size_t>(m_settings.mode, ModeCount - 1));
  m_baseIndex = std::min(m_settings.base, programmerBases.size() - 1);
  m_radians = m_settings.radians;
  m_fraction = m_settings.fraction;
  build();
  m_surface.setDebugName("clarte");
  m_surface.setRenderContext(&renderer);
  m_surface.setAnimationManager(&m_animations);
  m_surface.setSceneRoot(m_root.get());
  m_surface.setPrepareFrameCallback([this](bool, bool) { layout(); });
  m_surface.setConfigureCallback([this](std::uint32_t, std::uint32_t) { m_surface.requestLayout(); });
  m_surface.setClosedCallback([this] { m_running = false; });
  if (!m_surface.initialize(nullptr, {.width = 460, .height = 680, .minWidth = 380, .minHeight = 600,
                                      .title = "Clarté", .appId = CLARTE_APP_ID})) {
    throw std::runtime_error("could not create the Wayland window");
  }
  m_dropdown.setParent(m_surface.xdgSurface(), m_surface.wlSurface(), nullptr);
  m_input.setSceneRoot(m_root.get());
  m_input.setTextInputContext(m_surface.wlSurface(), &textInput);
  m_input.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
    m_connection.setCursorShape(serial, shape);
  });
  m_connection.setPointerEventCallback([this](const PointerEvent& event) { pointer(event); });
  m_connection.setKeyboardEventCallback([this](const KeyboardEvent& event) { key(event); });
  m_connection.setKeyboardFocusCallback([this](wl_surface* surface, bool entered) {
    if (surface != m_surface.wlSurface()) {
      return;
    }
    if (!entered) {
      m_input.setFocus(nullptr);
    } else if (m_panel == Panel::Keypad && m_menuKind == Menu::None && !m_input.focusedArea()) {
      focusInput();
    }
  });
  const auto mode = m_mode;
  m_mode = ModeCount; // force setMode to apply everything
  setMode(mode);
}

Window::~Window() {
  m_resultTimer.stop();
  if (m_pending.valid()) {
    m_pending.wait();
  }
  storeSettings();
  m_connection.setPointerEventCallback({});
  m_connection.setKeyboardEventCallback({});
  m_connection.setKeyboardFocusCallback({});
  m_dropdown.closeSelectDropdown();
  m_input.setSceneRoot(nullptr);
  m_input.setTextInputContext(nullptr, nullptr);
  m_surface.setSceneRoot(nullptr);
}

// ── Scene ────────────────────────────────────────────────────────────────────

void Window::build() {
  m_root = std::make_unique<ManualBox>();
  m_root->setFill(colorSpecFromRole(ColorRole::Surface));
  m_root->setAnimationManager(&m_animations);
  m_root->setPopupContext(&m_dropdown);
  buildDisplay();
  buildTools();
  buildKeys();
  buildPanels();
  buildHeader();
  buildMenu();
  buildConfirm();
}

void Window::buildHeader() {
  auto header = ui::box({.out = &m_header, .fill = colorSpecFromRole(ColorRole::SurfaceContainer)});
  header->addChild(ui::row({.out = &m_headerLeft, .align = FlexAlign::Center, .gap = Style::spaceXs},
                           ui::button({.out = &m_modeButton, .text = "Basic", .glyph = "calculator",
                                       .fontSize = Style::fontSizeBody, .glyphSize = Style::baseGlyphSize,
                                       .controlHeight = Style::controlHeightSm, .variant = ButtonVariant::Ghost,
                                       .tooltip = "Mode (Ctrl+1 to Ctrl+5)", .paddingH = Style::spaceSm,
                                       .onClick = [this] {
                                         setMenu(m_menuKind == Menu::Modes ? Menu::None : Menu::Modes);
                                       }})));
  header->addChild(ui::row(
      {.out = &m_headerRight, .align = FlexAlign::Center, .gap = Style::spaceXs},
      iconButton(&m_historyButton, "history", "History (Ctrl+H)",
                 [this] { show(m_panel == Panel::History ? Panel::Keypad : Panel::History); }),
      iconButton(&m_menuButton, "dots-vertical", "Main menu (F10)",
                 [this] { setMenu(m_menuKind == Menu::Main ? Menu::None : Menu::Main); })));
  header->addChild(ui::label({.out = &m_title, .text = "", .fontSize = Style::fontSizeBody,
                             .fontWeight = FontWeight::SemiBold, .color = colorSpecFromRole(ColorRole::OnSurface),
                             .maxLines = 1, .textAlign = TextAlign::Center, .ellipsize = TextEllipsize::End}));
  m_root->addChild(std::move(header));
}

void Window::buildDisplay() {
  auto display = ui::box({.out = &m_display, .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow),
                          .styleRadius = Style::radiusXl});
  display->addChild(ui::input({
      .out = &m_expression, .fontSize = Style::fontSizeTitle,
      .controlHeight = Style::controlHeight, .horizontalPadding = 0.0F, .frameVisible = false,
      .minLayoutWidth = 0.0F, .textAlign = TextAlign::End,
      .onChange = [this](const std::string& text) {
        if (text.size() > maxExpressionBytes) {
          m_expression->setValue(m_lastInput);
          updateStatus("The expression is too long.", true);
          return;
        }
        m_lastInput = text;
        markEdited();
        m_fresh = false;
        updateStatus();
      },
      .onSubmit = [this](const std::string&) { submit(); },
  }));
  display->addChild(ui::label({.out = &m_resultLabel, .text = "0", .fontSize = 40.0F,
                               .fontWeight = FontWeight::SemiBold, .fontFeatures = tabularFigures,
                               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant, 0.6F), .maxLines = 1,
                               .textAlign = TextAlign::End, .ellipsize = TextEllipsize::Middle}));
  display->addChild(ui::label({.out = &m_status, .fontSize = Style::fontSizeCaption,
                               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant), .maxLines = 1,
                               .ellipsize = TextEllipsize::End}));
  display->addChild(iconButton(&m_copy, "copy", "Copy result (Ctrl+Shift+C)", [this] { copyResult(); }));
  m_copy->setEnabled(false);
  m_root->addChild(std::move(display));
}

void Window::buildPanels() {
  m_root->addChild(panel(&m_historyView));
  m_root->addChild(panel(&m_helpView));
  auto& content = *m_helpView->content();
  content.addChild(heading("Keyboard Shortcuts"));
  const auto group = [&content](std::initializer_list<std::pair<const char*, const char*>> rows) {
    auto box = card();
    for (const auto& [action, keys] : rows) {
      box->addChild(ui::row({.align = FlexAlign::Center, .gap = Style::spaceMd},
                            ui::label({.text = action, .fontSize = Style::fontSizeCaption,
                                       .color = colorSpecFromRole(ColorRole::OnSurface), .flexGrow = 1.0F}),
                            ui::label({.text = keys, .fontSize = Style::fontSizeCaption,
                                       .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                                       .textAlign = TextAlign::End})));
    }
    content.addChild(std::move(box));
  };
  group({{"Calculate", "Enter or ="},
         {"Clear, or close a panel", "Esc"},
         {"Select the expression", "Ctrl+L"},
         {"Undo / redo typing", "Ctrl+Z / Ctrl+Shift+Z"}});
  group({{"Basic … Convert mode", "Ctrl+1 … Ctrl+5"},
         {"History", "Ctrl+H"},
         {"Main menu", "F10"},
         {"Shortcuts", "F1"}});
  group({{"Copy selection (or result) / paste", "Ctrl+C / Ctrl+V"},
         {"Copy the result", "Ctrl+Shift+C"},
         {"Close window", "Ctrl+W"}});
  content.addChild(heading("Expressions"));
  auto tips = card();
  for (const auto* text : {
           "Use parentheses for grouping and ans for the last answer. Operators include * / ^ ! and %.",
           "Scientific: asin(0.5), sinh(1), factor(60), mod(10, 3) or sqrt(-1).",
           "Programmer: & | xor ~ << and >>. Prefix literals with 0x or 0b to mix bases.",
           "Financial: rates are per period; use % for percentages.",
           "Convert: pick units, or type any conversion such as 5 km to mi.",
       }) {
    tips->addChild(caption(text, 3));
  }
  content.addChild(std::move(tips));
}

void Window::buildConfirm() {
  auto shade = ui::box({.out = &m_shade, .fill = colorSpecFromRole(ColorRole::Scrim, 0.45F), .visible = false});
  shade->setZIndex(20);
  shade->addChild(ui::inputArea({.acceptedButtons = InputArea::buttonMask(BTN_LEFT),
                                 .onPress = [this](const InputArea::PointerData& event) {
                                   if (event.pressed) {
                                     closeConfirm();
                                   }
                                 }}));
  shade->addChild(ui::column(
      {.out = &m_confirm, .align = FlexAlign::Stretch, .gap = Style::spaceMd, .padding = Style::spaceLg,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh), .styleRadius = Style::radiusLg},
      ui::label({.text = "Clear history?", .fontSize = Style::fontSizeTitle, .fontWeight = FontWeight::SemiBold,
                 .color = colorSpecFromRole(ColorRole::OnSurface)}),
      ui::label({.text = "Every saved calculation is removed. This cannot be undone.",
                 .fontSize = Style::fontSizeBody, .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                 .maxLines = 0}),
      ui::row({.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm},
              ui::button({.text = "Cancel", .controlHeight = Style::controlHeightSm, .variant = ButtonVariant::Ghost,
                          .tooltip = "Esc", .onClick = [this] { closeConfirm(); }}),
              ui::button({.text = "Clear", .controlHeight = Style::controlHeightSm,
                          .variant = ButtonVariant::Destructive, .onClick = [this] {
                            closeConfirm();
                            clearHistory();
                          }}))));
  m_root->addChild(std::move(shade));
}

void Window::buildMenu() {
  auto dismiss = ui::inputArea({.out = &m_menuDismiss, .acceptedButtons = InputArea::buttonMask(BTN_LEFT),
                                .visible = false, .onPress = [this](const InputArea::PointerData& event) {
                                  if (event.pressed) {
                                    setMenu(Menu::None);
                                  }
                                }});
  dismiss->setZIndex(10);
  m_root->addChild(std::move(dismiss));
  auto frame = ui::box({.out = &m_menuFrame, .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
                        .styleRadius = Style::radiusLg, .visible = false});
  frame->setZIndex(11);
  auto menu = std::make_unique<ContextMenuControl>();
  m_menu = menu.get();
  menu->setCompact(true);
  menu->setMenuWidth(menuWidth);
  menu->setOnActivate([this](const ContextMenuControlEntry& entry) {
    const int id = entry.id;
    setMenu(Menu::None);
    runMenu(id);
  });
  frame->addChild(std::move(menu));
  m_root->addChild(std::move(frame));
}

// ── Layout ───────────────────────────────────────────────────────────────────

void Window::layout() {
  auto& renderer = m_surface.renderTarget().renderer();
  const auto width = static_cast<float>(m_surface.width());
  const auto height = static_cast<float>(m_surface.height());
  m_root->arrange(renderer, {0, 0, width, height});
  layoutHeader(renderer, width);

  const float bodyWidth = std::min(width - 2 * Style::spaceLg, contentMaxWidth);
  const float x = (width - bodyWidth) / 2;
  float y = headerHeight + Style::spaceMd;
  const float bottom = height - Style::spaceLg;
  constexpr float maxRow = 76.0F;
  constexpr float maxKeypad = 5 * maxRow + 4 * Style::spaceSm;
  // Height the keypad cannot use goes to the display, up to a limit, so no empty band opens up.
  float display = displayHeight;
  if (m_panel == Panel::Keypad) {
    const float tools = toolsHeight();
    const float used = displayHeight + Style::spaceMd + (tools > 0 ? tools + Style::spaceMd : 0.0F) + maxKeypad;
    display += std::clamp(bottom - y - used, 0.0F, 72.0F);
  }
  layoutDisplay(renderer, {x, y, bodyWidth, display});
  y += display + Style::spaceMd;

  if (m_panel == Panel::Keypad) {
    const float tools = toolsHeight();
    if (tools > 0) {
      layoutTools(renderer, {x, y, bodyWidth, tools});
      y += tools + Style::spaceMd;
    }
    const float available = std::max(1.0F, bottom - y);
    const float keypadHeight = std::min(available, maxKeypad);
    // Spare height goes above the keys, so they stay anchored to the bottom edge like a real keypad.
    const float top = y + available - keypadHeight;
    place(renderer, *m_keypad, x, top, bodyWidth, keypadHeight);
    layoutKeys(renderer, {0, 0, bodyWidth, keypadHeight});
  } else {
    auto* view = m_panel == Panel::History ? m_historyView : m_helpView;
    place(renderer, *view, x, y, bodyWidth, std::max(1.0F, bottom - y));
  }

  if (m_shade->visible()) {
    constexpr float dialogWidth = 360.0F;
    const float dialog = std::min(dialogWidth, width - 2 * Style::spaceLg);
    place(renderer, *m_shade, 0, 0, width, height);
    place(renderer, *m_shade->children().front(), 0, 0, width, height);
    const auto size = m_confirm->measure(renderer, {.minWidth = dialog, .maxWidth = dialog});
    place(renderer, *m_confirm, (width - dialog) / 2, std::max(Style::spaceLg, (height - size.height) / 2), dialog,
          size.height);
  }
  if (m_menuFrame->visible()) {
    auto* anchor = m_menuKind == Menu::Modes ? m_modeButton : m_menuButton;
    float ax = 0.0F;
    float ay = 0.0F;
    Node::absolutePosition(anchor, ax, ay);
    const float menuX = m_menuKind == Menu::Modes ? ax : std::max(0.0F, ax + anchor->width() - menuWidth);
    const float menuHeight = m_menu->preferredHeight();
    place(renderer, *m_menuDismiss, 0, 0, width, height);
    place(renderer, *m_menuFrame, std::min(menuX, width - menuWidth), ay + anchor->height(), menuWidth, menuHeight);
    place(renderer, *m_menu, 0, 0, menuWidth, menuHeight);
  }
}

void Window::layoutHeader(Renderer& renderer, float width) {
  place(renderer, *m_header, 0, 0, width, headerHeight);
  const float pad = Style::spaceSm;
  const float left = m_headerLeft->measure(renderer, {}).width;
  const float right = m_headerRight->measure(renderer, {}).width;
  place(renderer, *m_headerLeft, pad, 0, left, headerHeight);
  place(renderer, *m_headerRight, width - pad - right, 0, right, headerHeight);
  const float reserve = pad * 2 + std::max(left, right);
  m_title->setMaxWidth(std::max(1.0F, width - 2 * reserve));
  m_title->setVisible(width - 2 * reserve > 48.0F);
  m_title->measure(renderer);
  place(renderer, *m_title, reserve, (headerHeight - m_title->height()) / 2, m_title->maxWidth(), m_title->height());
}

void Window::layoutDisplay(Renderer& renderer, const LayoutRect& rect) {
  place(renderer, *m_display, rect.x, rect.y, rect.width, rect.height);
  const float pad = Style::spaceLg;
  const float inner = rect.width - 2 * pad;
  place(renderer, *m_expression, pad, Style::spaceSm, inner, Style::controlHeight);
  // Long results shrink before they ellipsize.
  const auto length = m_resultLabel->text().size();
  m_resultLabel->setFontSize(length > 30 ? 22.0F : length > 18 ? 30.0F : 40.0F);
  const float footer = rect.height - Style::controlHeightSm - Style::spaceSm;
  const float resultTop = Style::spaceSm + Style::controlHeight;
  // Without a width limit a long result runs off the left edge instead of shortening.
  m_resultLabel->setMaxWidth(std::max(1.0F, inner));
  m_resultLabel->measure(renderer);
  place(renderer, *m_resultLabel, pad, resultTop + std::max(0.0F, (footer - resultTop - 54.0F) / 2), inner, 54.0F);
  place(renderer, *m_copy, rect.width - Style::spaceSm - Style::controlHeightSm, footer, Style::controlHeightSm,
        Style::controlHeightSm);
  m_status->setMaxWidth(std::max(1.0F, inner - Style::controlHeightSm));
  m_status->measure(renderer);
  place(renderer, *m_status, pad, footer + (Style::controlHeightSm - m_status->height()) / 2,
        inner - Style::controlHeightSm, m_status->height());
}

// ── Input ────────────────────────────────────────────────────────────────────

void Window::pointer(const PointerEvent& event) {
  if (m_dropdown.onPointerEvent(event) || (event.surface && event.surface != m_surface.wlSurface())) {
    return;
  }
  const auto x = static_cast<float>(event.sx);
  const auto y = static_cast<float>(event.sy);
  switch (event.type) {
  case PointerEvent::Type::Enter: m_input.pointerEnter(x, y, event.serial); break;
  case PointerEvent::Type::Leave: m_input.pointerLeave(); break;
  case PointerEvent::Type::Motion: m_input.pointerMotion(x, y, event.serial); break;
  case PointerEvent::Type::Button:
    if (event.pressed && m_dropdown.isSelectDropdownOpen()) {
      m_dropdown.closeSelectDropdown();
      return;
    }
    if (event.pressed && m_input.inputAreaAt(x, y) == m_expression->inputArea()) {
      m_fresh = false;
    }
    if (!m_input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch)
        && event.pressed && y < headerHeight) {
      if (event.button == BTN_LEFT) {
        m_surface.beginMove(event.serial);
      } else if (event.button == BTN_RIGHT) {
        m_surface.showWindowMenu(event.serial, static_cast<int>(x), static_cast<int>(y));
      }
    }
    break;
  case PointerEvent::Type::Axis:
    m_input.pointerAxis(x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120,
                        event.axisLines, event.axisGestureSerial);
    break;
  }
}

void Window::key(const KeyboardEvent& event) {
  if (m_dropdown.isSelectDropdownOpen()) {
    m_dropdown.onKeyboardEvent(event);
    return;
  }
  if (!event.pressed) {
    return;
  }
  if (m_shade->visible()) {
    if (event.sym == XKB_KEY_Escape) {
      closeConfirm();
    } else if (KeySymbol::isEnter(event.sym) && !event.repeat) {
      closeConfirm();
      clearHistory();
    }
    return;
  }
  if (m_menuKind != Menu::None) {
    if (event.sym == XKB_KEY_Escape || event.sym == XKB_KEY_F10) {
      setMenu(Menu::None);
    } else if (event.sym == XKB_KEY_Up || event.sym == XKB_KEY_Down) {
      m_menu->moveHighlight(event.sym == XKB_KEY_Up ? -1 : 1);
    } else if (KeySymbol::isEnterOrSpace(event.sym) && !event.repeat) {
      m_menu->activateHighlighted();
    }
    return;
  }
  const auto sym = xkb_keysym_to_lower(event.sym);
  const bool ctrl = event.modifiers & KeyMod::Ctrl;
  const bool shift = event.modifiers & KeyMod::Shift;
  const bool otherModifier = event.modifiers & (KeyMod::Alt | KeyMod::Super);
  if (!event.preedit && !m_expression->composing() && !otherModifier) {
    if (ctrl && !event.repeat) {
      switch (sym) {
      case XKB_KEY_q: case XKB_KEY_w: m_surface.close(); return;
      case XKB_KEY_l: show(Panel::Keypad); m_expression->selectAll(); m_fresh = false; return;
      case XKB_KEY_h: show(m_panel == Panel::History ? Panel::Keypad : Panel::History); return;
      case XKB_KEY_c:
        if (shift || m_input.focusedArea() != m_expression->inputArea()) {
          copyResult();
          return;
        }
        if (const auto state = m_expression->textInputState(); state.cursor == state.anchor) {
          // Nothing selected: copy the result, as most calculators do.
          copyResult();
          return;
        }
        break;
      default:
        if (!shift && sym >= XKB_KEY_1 && sym <= XKB_KEY_5) {
          setMode(static_cast<Mode>(sym - XKB_KEY_1));
          return;
        }
        break;
      }
    }
    if (!ctrl && !event.repeat && sym == XKB_KEY_F1) {
      show(m_panel == Panel::Help ? Panel::Keypad : Panel::Help);
      return;
    }
    if (!ctrl && !event.repeat && sym == XKB_KEY_F10) {
      setMenu(Menu::Main);
      return;
    }
    if (!ctrl && sym == XKB_KEY_Escape) {
      if (m_panel != Panel::Keypad) {
        show(Panel::Keypad);
      } else {
        clear();
      }
      return;
    }
    if (!ctrl && (sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab)) {
      m_input.cycleTabFocus(shift);
      return;
    }
    if (!ctrl && KeySymbol::isEnter(sym)
        && (!m_input.focusedArea() || m_input.focusedArea() == m_expression->inputArea())) {
      if (!event.repeat) {
        submit();
      }
      return;
    }
    if (!ctrl && (sym == XKB_KEY_KP_Decimal || sym == XKB_KEY_KP_Separator)) {
      // Some layouts, such as Brazilian ABNT2, put a comma on the keypad's decimal key.
      // Expressions use a decimal point, so the key always types one.
      if (m_panel != Panel::Keypad) {
        show(Panel::Keypad);
      }
      insert(".");
      return;
    }
    const bool typing = !ctrl && event.utf32 >= 33 && event.utf32 != 127;
    if (typing && event.utf32 == '=') {
      if (!event.repeat) {
        show(Panel::Keypad);
        submit();
      }
      return;
    }
    if (typing && m_panel != Panel::Keypad) {
      show(Panel::Keypad);
    }
    if (typing) {
      focusInput();
      const auto code = event.utf32;
      const bool op = (code < 128 && std::string_view("+-*/^%&|<>!").contains(static_cast<char>(code)))
                      || code == U'×' || code == U'÷' || code == U'−';
      if (m_fresh) {
        replace(op ? "ans" : "");
      }
    } else if (sym == XKB_KEY_Left || sym == XKB_KEY_Right || sym == XKB_KEY_Home || sym == XKB_KEY_End
               || sym == XKB_KEY_BackSpace || sym == XKB_KEY_Delete) {
      m_fresh = false;
    }
  }
  m_input.keyEvent(event.sym, event.utf32, event.modifiers, true, event.preedit);
}

// ── State ────────────────────────────────────────────────────────────────────

void Window::show(Panel panel) {
  m_dropdown.closeSelectDropdown();
  m_panel = panel;
  m_input.setFocus(nullptr);
  m_keypad->setVisible(panel == Panel::Keypad);
  for (std::size_t index = 0; index < m_tools.size(); ++index) {
    if (m_tools[index]) {
      m_tools[index]->setVisible(panel == Panel::Keypad && index == m_mode);
    }
  }
  m_historyView->setVisible(panel == Panel::History);
  m_helpView->setVisible(panel == Panel::Help);
  m_historyButton->setSelected(panel == Panel::History);
  if (panel == Panel::History) {
    updateHistory();
  } else if (panel == Panel::Keypad) {
    focusInput();
  }
  m_surface.requestLayout();
}

void Window::setMode(Mode mode) {
  if (mode != m_mode) {
    m_mode = mode;
    m_modeButton->setText(modes[mode].name);
    m_modeButton->setGlyph(modes[mode].glyph);
    markEdited();
    m_fresh = false;
    m_hint.clear();
    updateBaseKeys();
    updateStatus();
    storeSettings();
  }
  show(Panel::Keypad);
}

void Window::setMenu(Menu menu) {
  m_menuKind = menu;
  if (menu == Menu::Modes) {
    std::vector<ContextMenuControlEntry> entries;
    for (std::size_t i = 0; i < ModeCount; ++i) {
      entries.push_back({.id = static_cast<int>(i), .label = modes[i].name, .radio = true,
                         .toggleState = i == m_mode ? 1 : 0, .glyph = modes[i].glyph,
                         .shortcut = std::format("Ctrl+{}", i + 1)});
    }
    m_menu->setEntries(std::move(entries));
    m_menu->setHighlightedIndex(m_mode);
  } else if (menu == Menu::Main) {
    m_menu->setEntries({
        {.id = CopyResult, .label = "Copy Result", .enabled = !m_result.text.empty(), .glyph = "copy",
         .shortcut = "Ctrl+Shift+C"},
        {.id = ClearExpression, .label = "Clear", .glyph = "eraser", .shortcut = "Esc"},
        {.label = "", .separator = true},
        {.id = Radians, .label = "Angles in Radians", .checkmark = true, .toggleState = m_radians ? 1 : 0, .glyph = "angle"},
        {.id = Fractions, .label = "Exact Fractions", .checkmark = true, .toggleState = m_fraction ? 1 : 0, .glyph = "divide"},
        {.label = "", .separator = true},
        {.id = ShowHistory, .label = "History", .glyph = "history", .shortcut = "Ctrl+H"},
        {.id = ClearHistory, .label = "Clear History", .glyph = "trash"},
        {.id = Shortcuts, .label = "Keyboard Shortcuts", .glyph = "keyboard", .shortcut = "F1"},
    });
    m_menu->setHighlightedIndex(0);
  }
  m_input.setFocus(nullptr);
  m_menuDismiss->setVisible(menu != Menu::None);
  m_menuFrame->setVisible(menu != Menu::None);
  m_modeButton->setSelected(menu == Menu::Modes);
  m_menuButton->setSelected(menu == Menu::Main);
  if (menu == Menu::None && m_panel == Panel::Keypad) {
    focusInput();
  }
  m_surface.requestLayout();
}

void Window::runMenu(int id) {
  if (id >= 0 && id < static_cast<int>(ModeCount)) {
    setMode(static_cast<Mode>(id));
    return;
  }
  switch (id) {
  case CopyResult: copyResult(); break;
  case ClearExpression: show(Panel::Keypad); clear(); break;
  case Radians: setRadians(!m_radians); break;
  case Fractions: setFraction(!m_fraction); break;
  case ShowHistory: show(Panel::History); break;
  case ClearHistory: askClearHistory(); break;
  case Shortcuts: show(Panel::Help); break;
  default: break;
  }
}

void Window::setRadians(bool radians) {
  m_radians = radians;
  m_angles->setSelectedIndex(radians ? 1 : 0);
  markEdited();
  storeSettings();
  updateStatus(radians ? "Trigonometry uses radians." : "Trigonometry uses degrees.");
}

void Window::setFraction(bool fraction) {
  m_fraction = fraction;
  m_exact->setSelected(fraction);
  markEdited();
  storeSettings();
  updateStatus(fraction ? "Rational results show as fractions." : "Rational results show as decimals.");
}

void Window::storeSettings() {
  Settings settings{.mode = m_mode >= ModeCount ? 0 : static_cast<std::size_t>(m_mode), .base = m_baseIndex,
                    .category = m_category ? m_category->selectedIndex() : 0, .radians = m_radians,
                    .fraction = m_fraction};
  if (settings != m_settings) {
    m_settings = settings;
    saveSettings(m_settingsFile, settings);
  }
}

void Window::askClearHistory() {
  m_input.setFocus(nullptr);
  m_shade->setVisible(true);
  m_surface.requestLayout();
}

void Window::closeConfirm() {
  m_shade->setVisible(false);
  if (m_panel == Panel::Keypad) {
    focusInput();
  }
  m_surface.requestLayout();
}

void Window::clearHistory() {
  if (m_history.clear()) {
    updateStatus("History cleared.");
    if (m_panel == Panel::History) {
      updateHistory();
    }
  } else {
    updateStatus("Could not clear history.", true);
  }
}

void Window::updateHistory() {
  auto& content = *m_historyView->content();
  while (!content.children().empty()) {
    content.removeChild(content.children().back().get());
  }
  const auto entries = m_history.recent();
  content.addChild(ui::row(
      {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceMd},
      heading("History"),
      ui::button({.text = "Clear", .glyph = "trash", .fontSize = Style::fontSizeCaption,
                  .controlHeight = Style::controlHeightSm, .enabled = !entries.empty(),
                  .variant = ButtonVariant::Ghost, .onClick = [this] {
                    DeferredCall::callLater([this] {
                      askClearHistory();
                    });
                  }})));
  if (entries.empty()) {
    content.addChild(ui::column({.align = FlexAlign::Center, .gap = Style::spaceSm, .paddingV = Style::spaceLg * 2},
                                ui::glyph({.glyph = "history", .glyphSize = 40.0F,
                                           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant, 0.6F)}),
                                caption("Finished calculations appear here.")));
  }
  for (const auto& entry : entries) {
    const auto info = entry.programmer ? std::format("  ·  base {}", entry.base) : std::string{};
    content.addChild(ui::button({
        .text = std::format("{}{}\n{} {}", entry.expression, info, entry.approximate ? "≈" : "=", entry.result),
        .fontSize = Style::fontSizeBody, .controlHeight = 56.0F, .contentAlign = ButtonContentAlign::Start,
        .variant = ButtonVariant::Ghost, .tooltip = "Use this expression again",
        .styleRadius = Style::radiusLg, .onClick = [this, entry] { recall(entry); },
        .configure = [](Button& button) {
          button.label()->setMaxLines(2);
          button.label()->setEllipsize(TextEllipsize::End);
          button.label()->setFontFeatures(tabularFigures);
        },
    }));
  }
  m_historyView->setScrollOffset(0);
  m_surface.requestLayout();
}

void Window::recall(const HistoryEntry& entry) {
  // Stay in the current mode where the expression works there. Only programmer entries
  // need Programmer mode, and Programmer mode can't run anything else.
  setMode(entry.programmer ? Programmer : m_mode == Programmer ? Scientific : m_mode);
  if (m_mode == Conversion) {
    // The entry already holds its units, so it runs as a typed conversion.
    useExpressionCategory();
  }
  if (m_radians != entry.radians) {
    setRadians(entry.radians);
  }
  if (m_fraction != entry.fraction) {
    setFraction(entry.fraction);
  }
  if (entry.programmer) {
    const auto found = std::ranges::find(programmerBases, entry.base);
    if (found != programmerBases.end()) {
      setBase(static_cast<std::size_t>(found - programmerBases.begin()));
    }
  }
  replace(entry.expression);
  focusInput();
}

void Window::updateStatus(std::string text, bool error) {
  if (text.empty()) {
    text = m_hint.empty() ? modes[m_mode < ModeCount ? static_cast<std::size_t>(m_mode) : 0U].hint : m_hint;
  }
  m_status->setColor(colorSpecFromRole(error ? ColorRole::Error : ColorRole::OnSurfaceVariant));
  m_status->setText(text);
  m_expression->setInvalid(error);
  m_surface.requestLayout();
}

void Window::markEdited() {
  ++m_editRevision;
  updateResultTone();
}

// The result stays on screen while the expression or a setting changes, dimmed so it
// doesn't read as the answer to what is typed now.
void Window::updateResultTone() {
  const bool current = !m_result.text.empty() && m_resultRevision == m_editRevision;
  m_resultLabel->setColor(current ? colorSpecFromRole(ColorRole::OnSurface)
                                  : colorSpecFromRole(ColorRole::OnSurfaceVariant, 0.6F));
}

void Window::updateResult() {
  const bool empty = m_result.text.empty();
  m_resultLabel->setText(empty ? "0" : (m_result.approximate ? "≈ " : "") + m_result.text);
  updateResultTone();
  m_copy->setEnabled(!empty);
  for (std::size_t i = 0; i < m_baseValues.size(); ++i) {
    m_baseValues[i]->setText(m_result.bases[i].empty() ? "—" : m_result.bases[i]);
  }
  m_surface.requestLayout();
}

void Window::copyResult() {
  if (m_result.text.empty()) {
    return;
  }
  m_clipboard.setClipboardText(m_result.text);
  updateStatus("Result copied.");
  focusInput();
}

void Window::focusInput() {
  if (m_input.focusedArea() != m_expression->inputArea()) {
    m_input.setFocus(m_expression->inputArea());
  }
}

void Window::replace(std::string_view text) {
  m_expression->setValue(text);
  m_lastInput = text;
  m_fresh = false;
  markEdited();
}

void Window::insert(std::string_view text, bool continuation) {
  focusInput();
  if (m_fresh) {
    replace(continuation ? "ans" : "");
  }
  m_expression->textInputApplyEdit({.commitText = std::string(text), .hasCommitText = true});
}

void Window::insertFunction(std::string_view name, std::string_view signature) {
  const auto state = m_expression->textInputState();
  const auto start = std::min(state.cursor, state.anchor);
  const auto length = std::abs(state.cursor - state.anchor);
  const bool afterResult = m_fresh && takesOneValue(signature);
  const auto selection = afterResult ? std::string("ans")
                         : m_fresh   ? std::string{}
                                     : state.surroundingText.substr(start, length);
  const auto insertion = std::format("{}({})", name, selection);
  m_hint = signature;
  const auto revision = m_editRevision;
  insert(insertion);
  if (selection.empty() && m_editRevision != revision) {
    m_expression->moveCaretLeft();
  }
}

void Window::backspace() {
  focusInput();
  m_fresh = false;
  m_input.keyEvent(XKB_KEY_BackSpace, 0, 0, true);
}

void Window::clear() {
  replace("");
  m_hint.clear();
  m_result = {};
  updateResult();
  updateStatus();
  focusInput();
}

void Window::negate() {
  focusInput();
  const auto value = m_fresh ? std::string("ans") : m_expression->value();
  if (isWrappedNegation(value)) {
    replace(negationBody(value));
  } else if (value.empty()) {
    insert("−");
  } else if (value.size() + 5 <= maxExpressionBytes) {
    replace(std::format("−({})", value));
  } else {
    updateStatus("The expression is too long.", true);
    return;
  }
  updateStatus();
}

void Window::finish() {
  using namespace std::chrono_literals;
  if (m_pending.wait_for(0ms) != std::future_status::ready) {
    return;
  }
  m_resultTimer.stop();
  m_equals->setEnabled(true);
  Result result;
  try {
    result = m_pending.get();
  } catch (const std::exception&) {
    result.error = "The calculation could not be completed.";
  }
  if (!result.error.empty()) {
    if (m_submissionRevision == m_editRevision) {
      updateStatus(std::move(result.error), true);
    }
    return;
  }

  const bool saved = m_history.add({m_request.expression, result.text, m_request.base, m_request.programmer,
                                    m_request.radians, m_request.fraction, result.approximate});
  if (m_panel == Panel::History) {
    m_input.setFocus(nullptr);
    updateHistory();
  }
  if (m_submissionRevision != m_editRevision) {
    return;
  }
  m_result = std::move(result);
  m_resultRevision = m_editRevision;
  m_fresh = true;
  updateResult();
  if (!saved) {
    updateStatus("Could not save this calculation to history.", true);
  } else {
    m_hint.clear();
    updateStatus(m_result.exchangeRates ? ratesNote(m_result.exchangeRatesTime) : "");
  }
}

} // namespace clarte
