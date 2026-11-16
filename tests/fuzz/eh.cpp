#include "nvld/image/EhFrame.h"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  using namespace nvld;
  if (size > 65536)
    return 0;
  elf::ObjectFile object;
  object.bytes = Bytes(data, size);
  object.sections.resize(2);
  object.sections[1].name = ".eh_frame";
  object.sections[1].type = elf::amd64Unwind;
  object.sections[1].flags = elf::alloc;
  object.sections[1].size = size;
  auto frame = decodeEhFrame(object, 1);
  if (frame)
    (void)liveEhRecords(frame.value(), {false, true});
  return 0;
}
