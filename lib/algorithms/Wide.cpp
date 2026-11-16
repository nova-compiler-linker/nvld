#include "nvld/algorithms/Wide.h"
#include <algorithm>
namespace nvld::algorithms {
std::string decimal(WideUInt value) {
  if (!value)
    return "0";
  std::string text;
  while (value) {
    text.push_back(static_cast<char>('0' + value % 10));
    value /= 10;
  }
  std::reverse(text.begin(), text.end());
  return text;
}
} // namespace nvld::algorithms
