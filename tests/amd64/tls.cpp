#include "../Test.h"
#include "nvld/support/File.h"
#include "nvld/target/TlsTransforms.h"
#include <algorithm>
using namespace nvld;
void run(const char *fixture, const std::string &kind) {
  auto file = readFile(fixture);
  CHECK(file);
  auto object = elf::readObject(Bytes(file.value().bytes));
  CHECK(object);
  std::vector<bool> kept(object.value().sections.size(), true);
  auto plan = amd64::planTlsTransforms(object.value(), kept);
  CHECK(plan);
  CHECK(plan.value().transforms.size() == 1);
  const auto &t = plan.value().transforms[0];
  CHECK(t.original.size() == t.replacement.size());
  CHECK(t.consumedRelocations.size() == 2);
  for (auto i : t.consumedRelocations)
    CHECK(plan.value().consumed[i]);
  auto result = amd64::materializeTlsTransform(t, object.value(), -32);
  CHECK(result);
  if (t.valueOffset)
    CHECK(Bytes(result.value()).integer(*t.valueOffset, 4).value() == 0xffffffe0u);
  if (kind == "ld")
    CHECK(std::find(plan.value().tpRelativeDtpoff.begin(), plan.value().tpRelativeDtpoff.end(),
                    true) != plan.value().tpRelativeDtpoff.end());
  auto damaged = file.value().bytes;
  damaged[object.value().sections[t.section].offset + t.offset] = 0xcc;
  auto bad = elf::readObject(Bytes(damaged));
  CHECK(bad);
  CHECK(!amd64::planTlsTransforms(bad.value(), kept));
  CHECK(!amd64::materializeTlsTransform(t, bad.value(), -32));
  std::fill(kept.begin(), kept.end(), false);
  CHECK(amd64::planTlsTransforms(bad.value(), kept).value().transforms.empty());
}
int main(int argc, char **argv) {
  try {
    CHECK(argc == 3);
    run(argv[1], argv[2]);
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
