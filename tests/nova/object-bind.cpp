#include "../Test.h"
#include "Fixture.h"
#include "nvld/driver/ObjectBind.h"
#include "nvld/nova/ObjectRecord.h"
#include <fstream>
using namespace nvld;
Json replace(const Json &value, const std::string &key, Json field) {
  Json::Object result;
  for (const auto &entry : value.object())
    result.emplace_back(entry.first, entry.first == key ? field : entry.second);
  return result;
}
void run(const char *objectPath, const char *recordPath) {
  auto file = readFile(objectPath);
  CHECK(file);
  auto payload = fixture::record();
  auto record = nova::parseRecord(payload);
  CHECK(record);
  auto result = nova::bindObjectRecord(Bytes(file.value().bytes), payload);
  CHECK(result && !result.value().alreadyBound);
  auto decoded = elf::readObject(Bytes(result.value().bytes));
  CHECK(decoded);
  size_t records = 0;
  for (uint32_t i = 0; i < decoded.value().sections.size(); ++i)
    if (decoded.value().sections[i].name == ".nova.abi") {
      ++records;
      CHECK(decoded.value().sections[i].flags == 0 && decoded.value().sections[i].alignment == 1);
      CHECK(nova::decodeRecord(decoded.value().sectionData(i).value()));
    }
  CHECK(records == 1);
  auto repeated = nova::bindObjectRecord(Bytes(result.value().bytes), payload);
  CHECK(repeated && repeated.value().alreadyBound &&
        repeated.value().bytes == result.value().bytes);
  auto changed = replace(payload, "package", replace(*payload.get("package"), "version", "1.0.1"));
  CHECK(!nova::bindObjectRecord(Bytes(result.value().bytes), changed));
  auto insufficient =
      nova::bindObjectRecord(Bytes(file.value().bytes), payload, file.value().bytes.size());
  CHECK(!insufficient && insufficient.error().category == FailureClass::Resource);
  auto absent = fixture::record({fixture::function("missing")});
  CHECK(!nova::bindObjectRecord(Bytes(file.value().bytes), absent));
  auto object = elf::readObject(Bytes(file.value().bytes));
  CHECK(object);
  auto invalid = record.value().provides[0];
  invalid.contract = Json();
  CHECK(!nova::validateProvidedEntity(object.value(), invalid));
  std::vector<bool> kept(object.value().sections.size(), false);
  CHECK(!nova::validateProvidedEntity(object.value(), record.value().provides[0], &kept));
  kept.pop_back();
  auto mismatch = nova::validateProvidedEntity(object.value(), record.value().provides[0], &kept);
  CHECK(!mismatch && mismatch.error().category == FailureClass::Internal);
  auto plain = record.value();
  plain.payload = Json();
  CHECK(!nova::validateObjectRecord(object.value(), plain));
  std::ofstream output(recordPath);
  output << canonicalJson(payload).value() << '\n';
  output.close();
  auto bound = writeBoundObject(objectPath, recordPath, std::string(objectPath) + ".bound");
  CHECK(bound);
  auto actual = readFile(bound.value().path);
  CHECK(actual && actual.value().bytes == result.value().bytes);
  CHECK(!writeBoundObject(objectPath, recordPath, objectPath));
  CHECK(!writeBoundObject(objectPath, recordPath, recordPath));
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
