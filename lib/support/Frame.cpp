#include "nvld/support/Frame.h"
#include <algorithm>
namespace nvld {
Result<std::vector<uint8_t>> encodeFrame(std::string_view magic, const Json &payload,
                                         JsonLimits limits) {
  if (magic.size() != 8)
    return fail("NOVA-L-INTERNAL", "frame magic must have eight bytes", FailureClass::Internal);
  auto text = canonicalJson(payload, limits);
  if (!text)
    return text.error();
  auto digest = sha256(Bytes(text.value()));
  std::vector<uint8_t> result(magic.begin(), magic.end());
  auto r = appendInteger(result, text.value().size(), 8);
  if (!r)
    return r.error();
  result.insert(result.end(), digest.begin(), digest.end());
  result.insert(result.end(), text.value().begin(), text.value().end());
  return result;
}
Result<Json> decodeFrame(Bytes bytes, std::string_view magic, JsonLimits limits) {
  if (magic.size() != 8 || bytes.size() < 48 || bytes.text().substr(0, 8) != magic)
    return fail("NOVA-L-FRAME", "invalid frame header");
  auto length = bytes.integer(8, 8);
  if (!length)
    return length.error();
  if (length.value() > limits.maxBytes)
    return fail("NOVA-L-RESOURCE", "frame payload exceeds limit", FailureClass::Resource);
  if (length.value() != bytes.size() - 48)
    return fail("NOVA-L-FRAME", "frame length mismatch or trailing bytes");
  auto payload = bytes.slice(48, length.value());
  if (!payload)
    return payload.error();
  auto digest = sha256(payload.value());
  if (!std::equal(digest.begin(), digest.end(), bytes.data() + 16))
    return fail("NOVA-L-FRAME", "frame payload digest mismatch");
  auto json = parseJson(payload.value().text(), limits);
  if (!json)
    return json.error();
  auto canonical = canonicalJson(json.value(), limits);
  if (!canonical)
    return canonical.error();
  if (canonical.value() != payload.value().text())
    return fail("NOVA-L-FRAME", "payload must be canonical JSON");
  return json;
}
} // namespace nvld
