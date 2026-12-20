#pragma once

#include <array>
#include <cstddef>
#include <ctime>
#include <memory>
#include <string>

class Calculator;
class KnownVariable;

namespace clarte {

inline constexpr std::size_t maxExpressionBytes = 4096;
inline constexpr std::size_t maxResultBytes = 8192;
inline constexpr int calculationDigits = 32;
inline constexpr int displayDigits = 12;  // significant digits shown in a result
inline constexpr int moneyDecimals = 2;
inline constexpr double tinyResult = 1e-6; // below this, results use scientific notation
inline constexpr std::array programmerBases{2, 8, 10, 16};

struct Evaluation {
  std::string expression;
  int base = 10;
  bool programmer = false;
  bool radians = false;
  bool fraction = false;
  bool remember = true;
};

struct Result {
  std::string text;
  std::string error;
  bool approximate = false;
  bool exchangeRates = false;
  std::time_t exchangeRatesTime = 0; // when the rates used were published, if known
  std::array<std::string, programmerBases.size()> bases;
};

// Libqalculate has a process-global calculator. Keep one Engine and serialize its calls.
class Engine {
public:
  Engine();
  ~Engine();
  Result evaluate(const Evaluation& request);

private:
  std::unique_ptr<Calculator> m_calculator;
  KnownVariable* m_answer;
};

} // namespace clarte
