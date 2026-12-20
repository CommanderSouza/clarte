#include "engine.h"

#include <libqalculate/BuiltinFunctions.h>
#include <libqalculate/qalculate.h>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace clarte {
namespace {

// Libqalculate repairs unclosed groups and drops some unfinished operators.
// Require an explicit, complete expression before handing it to the evaluator.
std::string syntaxError(std::string_view text) {
  std::string groups;
  char quote = 0;
  bool escaped = false;
  for (char ch : text) {
    if (quote != 0) {
      if (escaped) {
        escaped = false;
      } else if (ch == '\\') {
        escaped = true;
      } else if (ch == quote) {
        quote = 0;
      }
      continue;
    }
    switch (ch) {
    case '"': case '\'': quote = ch; break;
    case '(': case '[': case '{': groups.push_back(ch); break;
    case ')': case ']': case '}':
      if (groups.empty() || groups.back() != (ch == ')' ? '(' : ch == ']' ? '[' : '{')) {
        return "Mismatched brackets.";
      }
      groups.pop_back();
      break;
    default: break;
    }
  }
  if (quote != 0 || !groups.empty()) {
    return "Finish the expression before calculating.";
  }
  const auto last = text.find_last_not_of(" \t\r\n");
  if (last == text.npos) {
    return "Enter an expression.";
  }
  text = text.substr(0, last + 1);
  if (std::string_view("+-*/^&|<>=~,").contains(text.back()) || text.ends_with("×")
      || text.ends_with("÷") || text.ends_with("−") || text.ends_with(" to") || text.ends_with(" xor")) {
    return "Finish the expression before calculating.";
  }
  return {};
}

struct TimeLimit {
  explicit TimeLimit(Calculator& calculator) : calculator(calculator) { calculator.startControl(1500); }
  ~TimeLimit() { calculator.stopControl(); }
  Calculator& calculator;
};

bool dividesByZero(const MathStructure& value) {
  if ((value.isPower() && value[0].isZero() && value[1].representsNegative())
      || (value.isDivision() && value[1].isZero()) || (value.isInverse() && value[0].isZero())) {
    return true;
  }
  for (std::size_t i = 0; i < value.size(); ++i) {
    if (dividesByZero(value[i])) {
      return true;
    }
  }
  return false;
}

// A plain amount of one currency, such as $10 or 3 EUR.
bool isMoney(const MathStructure& value) {
  const auto isCurrency = [](const MathStructure& part) {
    return part.isUnit() && part.unit()->isCurrency();
  };
  return isCurrency(value) || (value.isMultiplication() && value.size() == 2 && value[0].isNumber()
                               && isCurrency(value[1]));
}

} // namespace

Engine::Engine() : m_calculator(std::make_unique<Calculator>(true)) {
  m_calculator->loadExchangeRates();
  m_calculator->loadGlobalDefinitions();
  m_calculator->setExchangeRatesWarningEnabled(false);
  m_calculator->setPrecision(calculationDigits);
  // Keep pasted expressions local to the calculator, with no shell commands or file I/O.
  for (int id : {FUNCTION_ID_COMMAND, FUNCTION_ID_LOAD, FUNCTION_ID_EXPORT, FUNCTION_ID_PLOT, FUNCTION_ID_SAVE}) {
    if (auto* function = m_calculator->getFunctionById(id)) {
      function->setActive(false);
    }
  }
  m_answer = new KnownVariable("Clarté", "ans", MathStructure(0, 1, 0), "Previous answer", false);
  m_calculator->addVariable(m_answer);
}

Engine::~Engine() = default;

Result Engine::evaluate(const Evaluation& request) {
  if (request.expression.size() > maxExpressionBytes) {
    return {.error = "The expression is too long."};
  }
  if (auto error = syntaxError(request.expression); !error.empty()) {
    return {.error = std::move(error)};
  }

  auto& calculator = *m_calculator;
  calculator.clearMessages();
  calculator.resetExchangeRatesUsed();

  EvaluationOptions options;
  options.parse_options.angle_unit = request.radians ? ANGLE_UNIT_RADIANS : ANGLE_UNIT_DEGREES;
  options.parse_options.limit_implicit_multiplication = true;
  options.parse_options.unknowns_enabled = false;
  // Some libqalculate versions leave this field uninitialized.
  options.parse_options.comma_as_separator = false;
  options.mixed_units_conversion = MIXED_UNITS_CONVERSION_NONE;
  options.auto_post_conversion = POST_CONVERSION_NONE;
  if (request.programmer) {
    options.parse_options.base = request.base;
    options.parse_options.units_enabled = false;
  }

  TimeLimit limit(calculator);
  const auto expression = calculator.unlocalizeExpression(request.expression, options.parse_options);
  MathStructure target;
  const bool converts = !request.programmer && calculator.hasToExpression(expression, false, options);
  auto value = calculator.calculate(expression, options, nullptr, converts ? &target : nullptr);
  if (calculator.aborted()) {
    return {.error = "Calculation timed out."};
  }
  for (auto* message = calculator.message(); message; message = calculator.nextMessage()) {
    if (message->type() == MESSAGE_ERROR) {
      return {.error = message->message()};
    }
  }
  if (value.isUndefined()) {
    return {.error = "The result is undefined."};
  }
  if (dividesByZero(value)) {
    return {.error = "Cannot divide by zero."};
  }
  if (request.programmer && !value.isInteger()) {
    return {.error = "Programmer mode requires an integer result."};
  }

  Result result;
  if (const int source = calculator.exchangeRatesUsed(); source != 0) {
    result.exchangeRates = true;
    result.exchangeRatesTime = calculator.getExchangeRatesTime(source);
  }
  if (target.containsType(STRUCT_UNIT)) {
    auto source = expression;
    std::string targetText;
    calculator.separateToExpression(source, targetText, options);
    if (!calculator.hasToExpression(targetText, false, options)) {
      // Libqalculate can leave unmatched units in a result when asked to do an
      // incompatible conversion. Dividing by the target must cancel all units.
      auto quotient = value;
      auto check = options;
      check.sync_nonlinear_unit_relations = false;
      quotient /= target;
      quotient.eval(check);
      if (calculator.aborted()) {
        return {.error = "Calculation timed out."};
      }
      if (quotient.containsType(STRUCT_UNIT)) {
        return {.error = "Cannot convert between these units."};
      }
    }
  }
  PrintOptions print;
  print.use_unicode_signs = UNICODE_SIGNS_WITHOUT_EXPONENTS;
  print.number_fraction_format = request.fraction ? FRACTION_FRACTIONAL : FRACTION_DECIMAL;
  print.is_approximate = &result.approximate;
  print.interval_display = INTERVAL_DISPLAY_SIGNIFICANT_DIGITS;
  print.show_ending_zeroes = false;
  print.use_unit_prefixes = false;
  print.base = request.programmer ? request.base : 10;
  print.twos_complement = false;
  if (isMoney(value)) {
    print.use_min_decimals = print.use_max_decimals = true;
    print.min_decimals = print.max_decimals = moneyDecimals;
  }
  if (!request.programmer && value.isNumber() && value.number().isReal() && !value.number().isZero()
      && std::abs(value.number().floatValue()) < tinyResult) {
    print.min_exp = EXP_PURE;
  }
  {
    // The calculation keeps full precision (and `ans` too); only the shown digits are cut.
    // Programmer mode shows integers in full.
    calculator.setPrecision(request.programmer ? calculationDigits : displayDigits);
    auto formatted = value;
    formatted.format(print);
    result.text = formatted.print(print);
    calculator.setPrecision(calculationDigits);
  }
  if (request.programmer) {
    print.is_approximate = nullptr;
    print.use_unicode_signs = UNICODE_SIGNS_OFF;
    for (std::size_t i = 0; i < programmerBases.size(); ++i) {
      print.base = programmerBases[i];
      result.bases[i] = value.number().print(print);
    }
  }
  if (calculator.aborted()) {
    return {.error = "Calculation timed out."};
  }
  if (result.text.empty() || result.text.size() > maxResultBytes
      || std::ranges::any_of(result.bases, [](const auto& text) { return text.size() > maxResultBytes; })) {
    return {.error = "The result is too large to display."};
  }
  if (request.remember) {
    m_answer->set(value);
  }
  return result;
}

} // namespace clarte
