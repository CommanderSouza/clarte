#include "window.h"

#include "render/render_context.h"
#include "ui/builders.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <linux/input-event-codes.h>
#include <span>

namespace clarte {
namespace {

constexpr float chipHeight = Style::controlHeightSm;
constexpr float chipGap = Style::spaceXs + 2.0F;
constexpr float keyGap = Style::spaceSm;
constexpr float baseRowHeight = 26.0F;

struct Unit {
  const char* label;
  const char* expression;
};

constexpr Unit length[] = {
    {"Meters (m)", "m"}, {"Kilometers (km)", "km"}, {"Centimeters (cm)", "cm"},
    {"Millimeters (mm)", "mm"}, {"Inches (in)", "in"}, {"Feet (ft)", "ft"},
    {"Yards (yd)", "yd"}, {"Miles (mi)", "mi"}, {"Nautical miles", "nmi"},
};
constexpr Unit mass[] = {
    {"Kilograms (kg)", "kg"}, {"Grams (g)", "g"}, {"Milligrams (mg)", "mg"},
    {"Pounds (lb)", "lb"}, {"Ounces (oz)", "oz"}, {"Metric tons (t)", "t"},
};
constexpr Unit temperature[] = {{"Celsius (°C)", "Celsius"}, {"Fahrenheit (°F)", "Fahrenheit"}, {"Kelvin (K)", "Kelvin"}};
constexpr Unit area[] = {
    {"Square meters (m²)", "m^2"}, {"Square feet (ft²)", "ft^2"},
    {"Square kilometers (km²)", "km^2"}, {"Square miles (mi²)", "mi^2"},
    {"Hectares (ha)", "ha"}, {"Acres", "acre"},
};
constexpr Unit volume[] = {
    {"Liters (L)", "L"}, {"Milliliters (mL)", "mL"}, {"US gallons", "gal"},
    {"US fluid ounces", "fl_oz"}, {"Cubic meters (m³)", "m^3"},
};
constexpr Unit speed[] = {
    {"Kilometers per hour", "km/h"}, {"Miles per hour", "mph"}, {"Meters per second", "m/s"}, {"Knots", "knot"},
};
constexpr Unit time[] = {
    {"Seconds (s)", "s"}, {"Minutes (min)", "min"}, {"Hours (h)", "h"},
    {"Days (d)", "day"}, {"Weeks", "week"},
};
constexpr Unit data[] = {
    {"Bytes (B)", "B"}, {"Kilobytes (kB)", "kB"}, {"Megabytes (MB)", "MB"}, {"Gigabytes (GB)", "GB"},
    {"Kibibytes (KiB)", "KiB"}, {"Mebibytes (MiB)", "MiB"}, {"Gibibytes (GiB)", "GiB"},
};
constexpr Unit currency[] = {
    {"US dollar (USD)", "USD"}, {"Euro (EUR)", "EUR"}, {"Brazilian real (BRL)", "BRL"},
    {"British pound (GBP)", "GBP"}, {"Canadian dollar (CAD)", "CAD"}, {"Japanese yen (JPY)", "JPY"},
    {"Swiss franc (CHF)", "CHF"}, {"Australian dollar (AUD)", "AUD"}, {"Chinese yuan (CNY)", "CNY"},
    {"Indian rupee (INR)", "INR"},
};

struct Category {
  const char* label;
  std::span<const Unit> units;
};

constexpr Category categories[] = {
    {"Length", length}, {"Mass", mass}, {"Temperature", temperature}, {"Area", area}, {"Volume", volume},
    {"Speed", speed}, {"Time", time}, {"Data size", data}, {"Currency (cached rates)", currency}, {"Expression", {}},
};
constexpr const char* baseLabels[] = {"BIN", "OCT", "DEC", "HEX"};

// Key roles, from quiet to loud: digits, functions, operators, clear, equals.
enum class Tone { Digit, Function, Operator, Clear, Equals, Chip };

Button::ButtonPalette paletteFor(Tone tone) {
  const auto states = [](ColorRole bg, float bgAlpha, ColorRole hover, float hoverAlpha, ColorRole label) {
    Button::ButtonPalette palette = Button::defaultPalette(ButtonVariant::Default);
    palette.borderWidth = 0.0F;
    palette.normal = {.bg = colorSpecFromRole(bg, bgAlpha), .border = clearColorSpec(),
                      .label = colorSpecFromRole(label)};
    palette.hover = {.bg = colorSpecFromRole(hover, hoverAlpha), .border = clearColorSpec(),
                     .label = colorSpecFromRole(label)};
    palette.pressed = {.bg = colorSpecFromRole(hover, std::min(1.0F, hoverAlpha + 0.2F)), .border = clearColorSpec(),
                       .label = colorSpecFromRole(label)};
    palette.disabled = {.bg = colorSpecFromRole(bg, bgAlpha * 0.5F), .border = clearColorSpec(),
                        .label = colorSpecFromRole(label, Style::disabledAlpha * 0.7F)};
    palette.selected = Button::ButtonStateColors{.bg = colorSpecFromRole(ColorRole::SecondaryContainer),
                                                 .border = clearColorSpec(),
                                                 .label = colorSpecFromRole(ColorRole::OnSecondaryContainer)};
    return palette;
  };
  switch (tone) {
  case Tone::Digit:
    return states(ColorRole::SurfaceContainerHigh, 1.0F, ColorRole::SurfaceContainerHighest, 1.0F,
                  ColorRole::OnSurface);
  case Tone::Function:
    return states(ColorRole::SurfaceContainer, 1.0F, ColorRole::SurfaceContainerHigh, 1.0F, ColorRole::Primary);
  case Tone::Operator:
    return states(ColorRole::SecondaryContainer, 1.0F, ColorRole::Secondary, 0.45F,
                  ColorRole::OnSecondaryContainer);
  case Tone::Clear:
    return states(ColorRole::TertiaryContainer, 1.0F, ColorRole::Tertiary, 0.45F, ColorRole::OnTertiaryContainer);
  case Tone::Equals: return states(ColorRole::Primary, 1.0F, ColorRole::Primary, 0.85F, ColorRole::OnPrimary);
  case Tone::Chip:
    return states(ColorRole::SurfaceContainer, 1.0F, ColorRole::SurfaceContainerHigh, 1.0F, ColorRole::OnSurface);
  }
  return Button::defaultPalette(ButtonVariant::Default);
}

std::unique_ptr<Button> makeKey(Button** out, std::string_view label, std::string_view glyph, std::string_view tip,
                                Tone tone, float fontSize, std::function<void()> click) {
  // Only give the button a glyph slot when it shows a glyph, so text labels stay centered.
  ui::ButtonProps props{.out = out, .fontSize = fontSize, .tooltip = std::string(tip),
                        .styleRadius = Style::radiusXl, .onClick = std::move(click)};
  if (tone == Tone::Chip) {
    // Six chips share a row; at the narrowest window "rand", "AND" and "NOT" only
    // fit without the usual side padding.
    props.paddingH = Style::spaceXs;
  }
  if (!label.empty()) {
    props.text = std::string(label);
  }
  if (!glyph.empty()) {
    props.glyph = std::string(glyph);
    props.glyphSize = 20.0F;
  }
  auto key = ui::button(std::move(props));
  key->setCustomPalette(paletteFor(tone));
  key->setContentAlign(ButtonContentAlign::Center);
  if (auto* text = key->label(); text && !label.empty()) {
    text->setFontFeatures("tnum=1");
    text->setFontWeight(tone == Tone::Digit ? FontWeight::Normal : FontWeight::SemiBold);
  }
  return key;
}

void arrangeGrid(Renderer& renderer, std::span<Button* const> buttons, std::size_t columns, float y, float width,
                 float rowHeight, float gap) {
  const float keyWidth = (width - static_cast<float>(columns - 1) * gap) / static_cast<float>(columns);
  for (std::size_t i = 0; i < buttons.size(); ++i) {
    auto* button = buttons[i];
    button->setControlHeight(rowHeight);
    button->arrange(renderer, {static_cast<float>(i % columns) * (keyWidth + gap),
                               y + static_cast<float>(i / columns) * (rowHeight + gap), keyWidth, rowHeight});
  }
}

float gridHeight(std::size_t count, std::size_t columns) {
  const auto rows = static_cast<float>((count + columns - 1) / columns);
  return rows * chipHeight + (rows - 1) * chipGap;
}

} // namespace

void Window::buildKeys() {
  auto keypad = std::make_unique<Node>();
  m_keypad = keypad.get();
  const auto add = [&](std::string_view label, std::string_view hint, Tone tone, std::function<void()> click,
                       std::string_view glyph = {}) {
    Button* key = nullptr;
    const float size = tone == Tone::Digit ? 22.0F : 20.0F;
    keypad->addChild(makeKey(&key, label, glyph, hint, tone, size, std::move(click)));
    m_keys.push_back(key);
    return key;
  };
  const auto digit = [&](int value) {
    auto text = std::to_string(value);
    m_digits[static_cast<std::size_t>(value)] = add(text, "", Tone::Digit, [this, text] { insert(text); });
  };
  const auto op = [&](const char* label, const char* text, const char* hint, Tone tone = Tone::Operator,
                      bool continuation = true) {
    return add(label, hint, tone, [this, text, continuation] { insert(text, continuation); });
  };

  add("AC", "Clear (Esc)", Tone::Clear, [this] { clear(); });
  op("(", "(", "Open parenthesis", Tone::Function, false);
  op(")", ")", "Close parenthesis", Tone::Function, false);
  m_decimalKeys[0] = op("%", "%", "Percentage", Tone::Function);
  add("", "Backspace", Tone::Function, [this] { backspace(); }, "backspace");

  digit(7); digit(8); digit(9);
  op("÷", " ÷ ", "Divide");
  op("xʸ", "^", "Raise to a power", Tone::Function);

  digit(4); digit(5); digit(6);
  op("×", " × ", "Multiply");
  m_decimalKeys[1] = add("√", "Square root", Tone::Function, [this] { insertFunction("sqrt"); });

  digit(1); digit(2); digit(3);
  op("−", " − ", "Subtract");
  op("Ans", "ans", "Previous answer", Tone::Function, false);

  add("±", "Change sign", Tone::Function, [this] { negate(); });
  digit(0);
  m_decimalKeys[2] = add(".", "Decimal point", Tone::Digit, [this] { insert("."); });
  op("+", " + ", "Add");
  m_equals = add("=", "Calculate (Enter)", Tone::Equals, [this] { submit(); });
  m_root->addChild(std::move(keypad));
}

void Window::buildTools() {
  for (auto mode : {Scientific, Programmer, Financial, Conversion}) {
    auto tools = std::make_unique<Node>();
    m_tools[mode] = tools.get();
    tools->setVisible(false);
    m_root->addChild(std::move(tools));
  }
  const auto chip = [this](Mode mode, const char* label, const char* tip, std::function<void()> click) {
    Button* button = nullptr;
    auto key = makeKey(&button, label, "", tip, Tone::Chip, Style::fontSizeBody, std::move(click));
    key->setStyleRadius(Style::radiusLg);
    m_tools[mode]->addChild(std::move(key));
    m_toolKeys[mode].push_back(button);
    return button;
  };
  const auto function = [&](Mode mode, const char* label, const char* name, const char* signature) {
    chip(mode, label, signature, [this, name, signature] { insertFunction(name, signature); });
  };

  // Scientific
  m_tools[Scientific]->addChild(ui::segmented({
      .out = &m_angles, .options = std::vector<ui::SegmentedOption>{{.label = "Degrees"}, {.label = "Radians"}},
      .selectedIndex = m_radians ? 1U : 0U, .compact = true, .equalSegmentWidths = true,
      .onChange = [this](std::size_t index) {
        if ((index == 1) != m_radians) {
          setRadians(index == 1);
        }
      },
  }));
  m_tools[Scientific]->addChild(ui::button({
      .out = &m_exact, .text = "Fractions", .glyph = "math-symbols", .fontSize = Style::fontSizeCaption,
      .controlHeight = chipHeight, .selected = m_fraction, .variant = ButtonVariant::Ghost,
      .tooltip = "Show exact fractions when possible", .onClick = [this] { setFraction(!m_fraction); },
  }));
  function(Scientific, "sin", "sin", "sin(angle)");
  function(Scientific, "cos", "cos", "cos(angle)");
  function(Scientific, "tan", "tan", "tan(angle)");
  function(Scientific, "ln", "ln", "ln(value) · Natural logarithm");
  function(Scientific, "log", "log10", "log10(value) · Base-10 logarithm");
  chip(Scientific, "x!", "Factorial", [this] { insert("!", true); });
  chip(Scientific, "π", "Pi", [this] { insert("π"); });
  chip(Scientific, "e", "Euler's number", [this] { insert("e"); });
  chip(Scientific, "i", "Imaginary unit", [this] { insert("i"); });
  chip(Scientific, "x²", "Square", [this] { insert("^2", true); });
  function(Scientific, "|x|", "abs", "abs(value) · Absolute value");
  function(Scientific, "rand", "rand", "rand() · Random number between 0 and 1");

  // Programmer: a readout of the result in every base; click a row to type in that base.
  auto& programmer = *m_tools[Programmer];
  programmer.addChild(ui::box({.out = &m_baseCard, .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow),
                               .styleRadius = Style::radiusLg}));
  for (std::size_t i = 0; i < programmerBases.size(); ++i) {
    m_baseCard->addChild(ui::box({.out = &m_baseRows[i], .styleRadius = Style::radiusMd}));
    m_baseCard->addChild(ui::label({.out = &m_baseLabels[i], .text = baseLabels[i], .fontSize = Style::fontSizeMini,
                                    .fontWeight = FontWeight::SemiBold,
                                    .color = colorSpecFromRole(ColorRole::OnSurfaceVariant), .maxLines = 1}));
    m_baseCard->addChild(ui::label({.out = &m_baseValues[i], .text = "—", .fontSize = Style::fontSizeCaption,
                                    .fontFeatures = "tnum=1", .color = colorSpecFromRole(ColorRole::OnSurface),
                                    .maxLines = 1, .textAlign = TextAlign::End,
                                    .ellipsize = TextEllipsize::Start}));
    m_baseCard->addChild(ui::inputArea({.out = &m_baseHits[i], .acceptedButtons = InputArea::buttonMask(BTN_LEFT),
                                        .tooltip = std::format("Type in base {}", programmerBases[i]),
                                        .onClick = [this, i](const InputArea::PointerData&) { setBase(i); }}));
  }
  for (int value = 10; value < 16; ++value) {
    const auto digit = std::string(1, static_cast<char>('A' + value - 10));
    m_digits[static_cast<std::size_t>(value)] =
        chip(Programmer, digit.c_str(), "Hexadecimal digit", [this, digit] { insert(digit); });
  }
  chip(Programmer, "AND", "Bitwise AND", [this] { insert(" & ", true); });
  chip(Programmer, "OR", "Bitwise OR", [this] { insert(" | ", true); });
  chip(Programmer, "XOR", "Bitwise XOR", [this] { insert(" xor ", true); });
  chip(Programmer, "NOT", "Bitwise complement", [this] { insert("~"); });
  chip(Programmer, "<<", "Shift left", [this] { insert(" << ", true); });
  chip(Programmer, ">>", "Shift right", [this] { insert(" >> ", true); });

  // Financial
  function(Financial, "PMT", "pmt", "pmt(rate, periods, principal) · Periodic payment");
  function(Financial, "PV", "pv", "pv(rate, periods, payment) · Present value");
  function(Financial, "FV", "fv", "fv(rate, periods, payment) · Future value");
  function(Financial, "RATE", "rate", "rate(periods, payment, principal) · Interest rate per period");
  function(Financial, "NPER", "nper", "nper(rate, payment, principal) · Number of periods");
  function(Financial, "IPMT", "ipmt", "ipmt(rate, period, periods, principal) · Interest payment");
  function(Financial, "SLN", "sln", "sln(cost, salvage, life) · Straight-line depreciation");
  function(Financial, "SYD", "syd", "syd(cost, salvage, life, period) · Sum-of-years depreciation");

  // Convert
  auto& convert = *m_tools[Conversion];
  std::vector<std::string> labels;
  for (const auto& category : categories) {
    labels.emplace_back(category.label);
  }
  const auto categoryIndex = std::min(m_settings.category, std::size(categories) - 1);
  convert.addChild(ui::select({.out = &m_category, .options = std::move(labels), .selectedIndex = categoryIndex,
                               .controlHeight = chipHeight,
                               .onSelectionChanged = [this](std::size_t, std::string_view) {
                                 updateUnits();
                                 storeSettings();
                               }}));
  const auto unitChanged = [this](std::size_t, std::string_view) {
    markEdited();
    m_fresh = false;
    updateStatus();
  };
  convert.addChild(ui::select({.out = &m_from, .controlHeight = chipHeight, .onSelectionChanged = unitChanged}));
  convert.addChild(ui::button({.out = &m_swap, .glyph = "arrows-exchange", .glyphSize = 18.0F,
                               .controlHeight = chipHeight, .variant = ButtonVariant::Ghost, .tooltip = "Swap units",
                               .onClick = [this] { swapUnits(); }}));
  convert.addChild(ui::select({.out = &m_to, .controlHeight = chipHeight, .onSelectionChanged = unitChanged}));
  for (auto* select : {m_category, m_from, m_to}) {
    select->setFontSize(Style::fontSizeCaption);
  }
  updateUnits(true);
}

float Window::toolsHeight() const {
  switch (m_mode) {
  case Scientific: return chipHeight + Style::spaceSm + gridHeight(m_toolKeys[Scientific].size(), 6);
  case Programmer:
    return 4 * baseRowHeight + 2 * Style::spaceXs + Style::spaceSm + gridHeight(m_toolKeys[Programmer].size(), 6);
  case Financial: return gridHeight(m_toolKeys[Financial].size(), 4);
  case Conversion:
    return categories[m_category->selectedIndex()].units.empty() ? chipHeight : 2 * chipHeight + Style::spaceSm;
  case Basic:
  case ModeCount: return 0;
  }
  return 0;
}

void Window::layoutTools(Renderer& renderer, const LayoutRect& rect) {
  m_tools[m_mode]->arrange(renderer, rect);
  const float width = rect.width;
  switch (m_mode) {
  case Scientific: {
    const float exactWidth = m_exact->measure(renderer, {}).width;
    m_angles->arrange(renderer, {0, 0, std::min(width - exactWidth - Style::spaceSm, 240.0F), chipHeight});
    m_exact->arrange(renderer, {width - exactWidth, 0, exactWidth, chipHeight});
    arrangeGrid(renderer, m_toolKeys[m_mode], 6, chipHeight + Style::spaceSm, width, chipHeight, chipGap);
    break;
  }
  case Programmer: {
    const float cardHeight = 4 * baseRowHeight + 2 * Style::spaceXs;
    m_baseCard->arrange(renderer, {0, 0, width, cardHeight});
    const float rowWidth = width - 2 * Style::spaceXs;
    for (std::size_t i = 0; i < programmerBases.size(); ++i) {
      const float y = Style::spaceXs + static_cast<float>(i) * baseRowHeight;
      const bool selected = i == m_baseIndex;
      m_baseRows[i]->setFill(selected ? colorSpecFromRole(ColorRole::SecondaryContainer) : clearColorSpec());
      m_baseLabels[i]->setColor(colorSpecFromRole(selected ? ColorRole::OnSecondaryContainer
                                                           : ColorRole::OnSurfaceVariant));
      m_baseValues[i]->setColor(colorSpecFromRole(selected ? ColorRole::OnSecondaryContainer : ColorRole::OnSurface));
      m_baseRows[i]->arrange(renderer, {Style::spaceXs, y, rowWidth, baseRowHeight});
      m_baseHits[i]->arrange(renderer, {Style::spaceXs, y, rowWidth, baseRowHeight});
      m_baseLabels[i]->measure(renderer);
      m_baseLabels[i]->arrange(renderer, {Style::spaceMd, y + (baseRowHeight - m_baseLabels[i]->height()) / 2, 40.0F,
                                          m_baseLabels[i]->height()});
      m_baseValues[i]->setMaxWidth(std::max(1.0F, width - 64.0F - Style::spaceMd));
      m_baseValues[i]->measure(renderer);
      m_baseValues[i]->arrange(renderer, {56.0F, y + (baseRowHeight - m_baseValues[i]->height()) / 2,
                                          width - 56.0F - Style::spaceMd, m_baseValues[i]->height()});
    }
    arrangeGrid(renderer, m_toolKeys[m_mode], 6, cardHeight + Style::spaceSm, width, chipHeight, chipGap);
    break;
  }
  case Financial: arrangeGrid(renderer, m_toolKeys[m_mode], 4, 0, width, chipHeight, chipGap); break;
  case Conversion: {
    m_category->arrange(renderer, {0, 0, width, chipHeight});
    if (!m_from->visible()) {
      break;
    }
    const float unitWidth = (width - chipHeight - 2 * chipGap) / 2;
    const float y = chipHeight + Style::spaceSm;
    m_from->arrange(renderer, {0, y, unitWidth, chipHeight});
    m_swap->arrange(renderer, {unitWidth + chipGap, y, chipHeight, chipHeight});
    m_to->arrange(renderer, {unitWidth + chipHeight + 2 * chipGap, y, unitWidth, chipHeight});
    break;
  }
  case Basic:
  case ModeCount: break;
  }
}

void Window::layoutKeys(Renderer& renderer, const LayoutRect& rect) {
  const float row = (rect.height - 4 * keyGap) / 5;
  arrangeGrid(renderer, m_keys, 5, 0, rect.width, row, keyGap);
}

void Window::setBase(std::size_t index) {
  m_baseIndex = index;
  markEdited();
  updateBaseKeys();
  if (m_mode == Programmer && m_fresh && !m_result.bases[index].empty()) {
    replace("ans");
    m_fresh = true;
    m_resultRevision = m_editRevision;
    m_result.text = m_result.bases[index];
    updateResult();
  }
  storeSettings();
  updateStatus(std::format("Typing in base {}.", programmerBases[index]));
}

void Window::updateBaseKeys() {
  const int limit = m_mode == Programmer ? programmerBases[m_baseIndex] : 16;
  for (std::size_t i = 0; i < m_digits.size(); ++i) {
    m_digits[i]->setEnabled(static_cast<int>(i) < limit);
  }
  // Decimal fractions and roots don't belong to the integer keypad.
  for (auto* key : m_decimalKeys) {
    key->setEnabled(m_mode != Programmer);
  }
  m_surface.requestLayout();
}

void Window::updateUnits(bool resetSelection) {
  const auto units = categories[m_category->selectedIndex()].units;
  const bool usePreset = !units.empty();
  m_from->setVisible(usePreset);
  m_swap->setVisible(usePreset);
  m_to->setVisible(usePreset);
  if (usePreset && resetSelection) {
    std::vector<std::string> labels;
    for (const auto& unit : units) {
      labels.emplace_back(unit.label);
    }
    m_from->setOptions(labels);
    m_from->setSelectedIndexSilently(0);
    m_to->setOptions(std::move(labels));
    m_to->setSelectedIndexSilently(1);
  }
  markEdited();
  m_fresh = false;
  if (m_status) {
    updateStatus(usePreset ? "" : "Example: 5 km to mi");
  }
}

void Window::swapUnits() {
  const auto from = m_from->selectedIndex();
  m_from->setSelectedIndexSilently(m_to->selectedIndex());
  m_to->setSelectedIndexSilently(from);
  markEdited();
  m_fresh = false;
  updateStatus();
}

void Window::useExpressionCategory() {
  const auto expression = std::size(categories) - 1;
  if (m_category->selectedIndex() != expression) {
    m_category->setSelectedIndexSilently(expression);
    updateUnits();
    storeSettings();
  }
}

void Window::submit() {
  if (m_pending.valid() || m_expression->composing()) {
    return;
  }
  using namespace std::chrono_literals;
  std::string expression = m_expression->value();
  if (expression.find_first_not_of(" \t\r\n") == std::string::npos) {
    focusInput();
    updateStatus("Enter an expression.", true);
    return;
  }
  if (m_mode == Conversion) {
    const auto units = categories[m_category->selectedIndex()].units;
    if (!units.empty()) {
      expression = std::format("(({}) {}) to {}", expression, units[m_from->selectedIndex()].expression,
                               units[m_to->selectedIndex()].expression);
    }
  }
  m_request = {.expression = std::move(expression), .base = m_mode == Programmer ? programmerBases[m_baseIndex] : 10,
               .programmer = m_mode == Programmer, .radians = m_radians, .fraction = m_fraction};
  m_submissionRevision = m_editRevision;
  m_pending = std::async(std::launch::async, [this, request = m_request] {
    if (!m_engine) {
      m_engine = std::make_unique<Engine>();
    }
    return m_engine->evaluate(request);
  });
  m_equals->setEnabled(false);
  m_resultTimer.startRepeating(20ms, [this] { finish(); });
  focusInput();
  updateStatus("Calculating…");
}

} // namespace clarte
