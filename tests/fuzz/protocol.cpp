#include "nvld/cache/Certificate.h"
#include "nvld/nova/Record.h"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  using namespace nvld;
  if (size > 65536)
    return 0;
  Bytes bytes(data, size);
  (void)nova::decodeRecord(bytes);
  (void)cache::decodeCertificate(bytes);
  auto json = parseJson(bytes.text());
  if (!json)
    return 0;
  auto canonical = canonicalJson(json.value());
  if (!canonical)
    __builtin_trap();
  auto again = parseJson(canonical.value());
  if (!again || nova::firstDifference(json.value(), again.value()))
    __builtin_trap();
  (void)normalizeRequest(json.value());
  (void)parseSdk(json.value(), "/fuzz");
  (void)nova::parseRecord(json.value());
  return 0;
}
