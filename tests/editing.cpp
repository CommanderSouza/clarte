#include "editing.h"

#include <cstdlib>
#include <print>

using namespace clarte;

static_assert(isWrappedNegation("−(5)"));
static_assert(isWrappedNegation("−((2 + 3) × 4)"));
static_assert(!isWrappedNegation("−(2) + (3)"));
static_assert(!isWrappedNegation("−2"));
static_assert(!isWrappedNegation("5"));
static_assert(!isWrappedNegation("−("));
static_assert(negationBody("−(2 + 3)") == "2 + 3");
static_assert(takesOneValue(""));
static_assert(takesOneValue("sin(angle)"));
static_assert(!takesOneValue("rand() · Random number between 0 and 1"));
static_assert(!takesOneValue("pmt(rate, periods, principal) · Periodic payment"));

int main() {
  // Everything above is checked at compile time; this keeps the test listed.
  std::println("editing helpers ok");
  return EXIT_SUCCESS;
}
