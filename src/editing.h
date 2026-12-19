#pragma once

#include <string_view>

namespace clarte {

inline constexpr std::string_view negationPrefix = "−(";

// True when the whole expression is "−(…)" and the parenthesis after the minus
// closes at the very end, so "−(2) + (3)" is not mistaken for a negation.
constexpr bool isWrappedNegation(std::string_view text) {
  if (!text.starts_with(negationPrefix) || !text.ends_with(')')) {
    return false;
  }
  int depth = 0;
  for (std::size_t i = negationPrefix.size() - 1; i < text.size(); ++i) {
    if (text[i] == '(') {
      ++depth;
    } else if (text[i] == ')' && --depth == 0) {
      return i + 1 == text.size();
    }
  }
  return false;
}

// The inside of "−(…)"; only meaningful when isWrappedNegation() holds.
constexpr std::string_view negationBody(std::string_view text) {
  return text.substr(negationPrefix.size(), text.size() - negationPrefix.size() - 1);
}

// A keypad function that takes exactly one value, such as sqrt or sin, applies to
// the last answer when pressed right after a result. Its signature names one
// argument; functions with several arguments or none (rand) start empty.
constexpr bool takesOneValue(std::string_view signature) {
  return !signature.contains(',') && !signature.contains("()");
}

} // namespace clarte
