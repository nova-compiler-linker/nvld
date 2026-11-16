#include "nvld/support/Utf8.h"
namespace nvld {
namespace {
template <class Emit> Result<void> scanUtf8(std::string_view text, Emit emit) {
  for (size_t pos = 0; pos < text.size();) {
    uint8_t lead = static_cast<uint8_t>(text[pos++]);
    uint32_t scalar = 0, min = 0;
    unsigned extra = 0;
    if (lead < 0x80)
      scalar = lead;
    else if (lead >= 0xc2 && lead <= 0xdf) {
      scalar = lead & 0x1f;
      extra = 1;
      min = 0x80;
    } else if (lead >= 0xe0 && lead <= 0xef) {
      scalar = lead & 0x0f;
      extra = 2;
      min = 0x800;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
      scalar = lead & 7;
      extra = 3;
      min = 0x10000;
    } else
      return fail("NOVA-L-UTF8", "invalid UTF-8 leading byte");
    if (extra > text.size() - pos)
      return fail("NOVA-L-UTF8", "truncated UTF-8 sequence");
    for (unsigned n = 0; n < extra; ++n) {
      uint8_t b = static_cast<uint8_t>(text[pos++]);
      if ((b & 0xc0) != 0x80)
        return fail("NOVA-L-UTF8", "invalid UTF-8 continuation");
      scalar = (scalar << 6) | (b & 0x3f);
    }
    if (scalar < min || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff))
      return fail("NOVA-L-UTF8", "non-scalar or overlong UTF-8");
    emit(scalar);
  }
  return {};
}
} // namespace
Result<void> validateUtf8(std::string_view text) {
  return scanUtf8(text, [](uint32_t) {});
}
Result<std::vector<uint32_t>> decodeUtf8(std::string_view text) {
  std::vector<uint32_t> result;
  auto valid = scanUtf8(text, [&](uint32_t scalar) { result.push_back(scalar); });
  if (!valid)
    return valid.error();
  return result;
}
Result<void> appendUtf8(std::string &out, uint32_t scalar) {
  if (scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff))
    return fail("NOVA-L-UTF8", "invalid Unicode scalar");
  if (scalar < 0x80)
    out.push_back(static_cast<char>(scalar));
  else if (scalar < 0x800) {
    out.push_back(static_cast<char>(0xc0 | (scalar >> 6)));
    out.push_back(static_cast<char>(0x80 | (scalar & 63)));
  } else if (scalar < 0x10000) {
    out.push_back(static_cast<char>(0xe0 | (scalar >> 12)));
    out.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 63)));
    out.push_back(static_cast<char>(0x80 | (scalar & 63)));
  } else {
    out.push_back(static_cast<char>(0xf0 | (scalar >> 18)));
    out.push_back(static_cast<char>(0x80 | ((scalar >> 12) & 63)));
    out.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 63)));
    out.push_back(static_cast<char>(0x80 | (scalar & 63)));
  }
  return {};
}
Result<std::u16string> utf16Key(std::string_view text) {
  auto decoded = decodeUtf8(text);
  if (!decoded)
    return decoded.error();
  std::u16string result;
  for (auto c : decoded.value()) {
    if (c < 0x10000)
      result.push_back(static_cast<char16_t>(c));
    else {
      c -= 0x10000;
      result.push_back(static_cast<char16_t>(0xd800 + (c >> 10)));
      result.push_back(static_cast<char16_t>(0xdc00 + (c & 1023)));
    }
  }
  return result;
}
} // namespace nvld
