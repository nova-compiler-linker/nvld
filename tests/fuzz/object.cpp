#include "ResolutionProperty.h"
#include "nvld/image/EhFrame.h"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  using namespace nvld;
  if (size > 65536)
    return 0;
  auto object = elf::readObject(Bytes(data, size));
  if (!object)
    return 0;
  if (object.value().sections.size() > 512 || object.value().symbols.size() > 2048 ||
      object.value().relocations.size() > 2048)
    return 0;
  auto kept = previewSections(object.value(), {});
  (void)amd64::planTlsTransforms(object.value(), kept);
  for (uint32_t i = 1; i < object.value().sections.size(); ++i)
    if (object.value().sections[i].name == ".eh_frame") {
      auto frame = decodeEhFrame(object.value(), i);
      if (frame)
        (void)liveEhRecords(frame.value(), kept);
    }
  checkResolutionProperty(data, size, InputKind::Object);
  return 0;
}
