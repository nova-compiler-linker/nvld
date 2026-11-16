#include "nvld/image/Inspector.h"
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size <= 65536)
    (void)nvld::inspectImage(nvld::Bytes(data, size));
  return 0;
}
