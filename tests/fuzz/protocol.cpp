#include "nvld/cache/Certificate.h"
#include "nvld/driver/GnuSdk.h"
#include "nvld/nova/Declarations.h"
#include "nvld/nova/Record.h"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  using namespace nvld;
  if (size > 65536)
    return 0;
  Bytes bytes(data, size);
  (void)nova::decodeRecord(bytes);
  (void)cache::decodeCertificate(bytes);
  (void)parseStaticArchiveScript(bytes.text());
  auto json = parseJson(bytes.text());
  if (!json)
    return 0;
  auto canonical = canonicalJson(json.value());
  if (!canonical)
    __builtin_trap();
  auto sizeResult = jsonEncodedSize(json.value());
  if (!sizeResult || sizeResult.value() != canonical.value().size())
    __builtin_trap();
  auto again = parseJson(canonical.value());
  if (!again || nova::firstDifference(json.value(), again.value()))
    __builtin_trap();
  auto same = equalJson(json.value(), again.value());
  if (!same || !same.value())
    __builtin_trap();
  (void)nova::materializeRecordDeclarations(json.value());
  (void)normalizeRequest(json.value());
  (void)parseSdk(json.value(), "/fuzz");
  (void)nova::parseRecord(json.value());
  return 0;
}
