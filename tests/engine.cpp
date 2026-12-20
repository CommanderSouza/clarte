#include "engine.h"

#include <cstdlib>
#include <iostream>
#include <string_view>

int main() {
  clarte::Engine engine;
  int failures = 0;
  const auto check = [&](clarte::Evaluation request, std::string_view expected, bool approximate = false) {
    const auto result = engine.evaluate(request);
    if (!result.error.empty() || result.text != expected || result.approximate != approximate) {
      std::cerr << request.expression << ": expected " << expected << ", got "
                << (result.error.empty() ? result.text : result.error) << " (approximate=" << result.approximate << ")\n";
      ++failures;
    }
  };
  check({.expression = "2 + 3 × 4"}, "14");
  check({.expression = "100 + 10%"}, "110");
  check({.expression = "0.1 + 0.2"}, "0.3");
  check({.expression = "1/3", .fraction = true}, "1 ∕ 3");
  check({.expression = "ans × 3"}, "1");
  check({.expression = "sin(30)"}, "0.5");
  check({.expression = "sin(pi/2)", .radians = true}, "1");
  check({.expression = "sqrt(-1)"}, "i");
  check({.expression = "0xFF & 0b1010", .programmer = true}, "10");
  check({.expression = "FF & F0", .base = 16, .programmer = true}, "F0");
  check({.expression = "FF xor F0", .base = 16, .programmer = true}, "F");
  check({.expression = "~0b1010", .programmer = true}, "−11");
  check({.expression = "1010 << 1", .base = 2, .programmer = true}, "10100");
  check({.expression = "sln(1000, 100, 10)"}, "90");
  check({.expression = "((1) Celsius) to Fahrenheit"}, "33.8 °F");
  check({.expression = "1 MiB to KiB"}, "1024 KiB");
  check({.expression = "1 mph to km/h"}, "1.609344 km ∕ h");
  check({.expression = "0 m/s to km/h"}, "0 km ∕ h");
  // Results keep at most 12 significant digits and go scientific when they do not fit.
  check({.expression = "1/3"}, "0.333333333333", true);
  check({.expression = "sqrt(2)"}, "1.41421356237", true);
  check({.expression = "0.1 × 3"}, "0.3");
  check({.expression = "2^100"}, "1.26765060023E30", true);
  check({.expression = "2^100", .programmer = true}, "1267650600228229401496703205376");
  check({.expression = "1/3e10"}, "3.33333333333E−11", true);
  check({.expression = "0.001"}, "0.001");
  check({.expression = "0.0000005 + 0.0000005"}, "0.000001");
  check({.expression = "0 × 5"}, "0");
  // Money always shows two decimals.
  check({.expression = "10 USD / 3"}, "$3.33", true);
  check({.expression = "10 USD"}, "$10.00");
  check({.expression = "1000000 USD × 3"}, "$3000000.00");

  const auto currency = engine.evaluate({.expression = "1 EUR to USD"});
  if (!currency.error.empty() || !currency.exchangeRates || currency.exchangeRatesTime <= 0) {
    std::cerr << "Currency conversion did not report the age of its rates\n";
    ++failures;
  }

  const auto bases = engine.evaluate({.expression = "255", .programmer = true}).bases;
  if (bases != std::array<std::string, 4>{"11111111", "377", "255", "FF"}) {
    std::cerr << "Unexpected alternate-base representations\n";
    ++failures;
  }
  for (const auto* expression : {"", "2 +", "sqrt(", "2 / 0", "madeup(5)", "([)]", "1 m to s", "1 m to km/h"}) {
    if (engine.evaluate({.expression = expression}).error.empty()) {
      std::cerr << expression << ": expected an error\n";
      ++failures;
    }
  }
  if (engine.evaluate({.expression = "1/2", .programmer = true}).error.empty()) {
    std::cerr << "Programmer mode accepted a non-integer\n";
    ++failures;
  }
  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
