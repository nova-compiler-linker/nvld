#pragma once
#include "nvld/support/Result.h"
#include <string_view>
namespace nvld {
Result<void> validateUtf8(std::string_view text);
Result<std::vector<uint32_t>> decodeUtf8(std::string_view text);
Result<void> appendUtf8(std::string &out, uint32_t scalar);
Result<std::u16string> utf16Key(std::string_view text);
} // namespace nvld
