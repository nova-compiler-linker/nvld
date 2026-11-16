#include "ResolutionProperty.h"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  using namespace nvld;
  if (size > 65536)
    return 0;
  auto archive = readArchive(Bytes(data, size));
  if (!archive || archive.value().members.size() > 128)
    return 0;
  for (const auto &member : archive.value().members) {
    auto bytes = archive.value().memberData(member.ordinal);
    if (bytes)
      (void)elf::readObject(bytes.value());
  }
  checkResolutionProperty(data, size, InputKind::Archive);
  return 0;
}
