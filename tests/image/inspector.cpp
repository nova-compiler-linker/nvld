#include "nvld/image/Inspector.h"
#include "../Test.h"
#include "nvld/support/File.h"
using namespace nvld;
void run(const char *path) {
  auto file = readFile(path);
  CHECK(file);
  auto result = inspectImage(Bytes(file.value().bytes));
  if (!result)
    throw std::runtime_error(result.error().diagnostics[0].message);
  CHECK(result.value().entry);
  auto bytes = file.value().bytes;
  CHECK(putInteger(bytes, 24, 0, 8));
  CHECK(!inspectImage(Bytes(bytes)));
  bytes = file.value().bytes;
  auto phoff = Bytes(bytes).integer(32, 8).value();
  auto count = Bytes(bytes).integer(56, 2).value();
  bool changed = false;
  for (uint64_t i = 0; i < count; ++i) {
    auto type = Bytes(bytes).integer(phoff + i * 56, 4).value();
    if (type == ph::load) {
      CHECK(putInteger(bytes, phoff + i * 56 + 4, 7, 4));
      changed = true;
      break;
    }
  }
  CHECK(changed);
  CHECK(!inspectImage(Bytes(bytes)));
  bytes = file.value().bytes;
  CHECK(putInteger(bytes, 40, UINT64_MAX - 10, 8));
  CHECK(!inspectImage(Bytes(bytes)));
  bytes = file.value().bytes;
  auto shoff = Bytes(bytes).integer(40, 8).value();
  for (size_t i = 1; i < result.value().sections.size(); ++i)
    if (result.value().sections[i].type == elf::symtab) {
      CHECK(putInteger(bytes, shoff + i * 64 + 32, 0, 8));
      CHECK(putInteger(bytes, shoff + i * 64 + 44, 0, 4));
      break;
    }
  CHECK(!inspectImage(Bytes(bytes)));
  bytes = file.value().bytes;
  bytes.resize(bytes.size() - 1);
  CHECK(!inspectImage(Bytes(bytes)));
  for (size_t n : {size_t{0}, size_t{16}, size_t{63}})
    CHECK(!inspectImage(Bytes(file.value().bytes.data(), n)));
}
int main(int argc, char **argv) {
  try {
    CHECK(argc == 2);
    run(argv[1]);
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
