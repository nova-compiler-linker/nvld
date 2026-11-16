#include "../Test.h"
#include "Fixture.h"
using namespace nvld;
void run() {
  auto payload = fixture::record();
  auto parsed = nova::parseRecord(payload);
  CHECK(parsed);
  CHECK(parsed.value().provides.size() == 1 && parsed.value().entry);
  auto frame = encodeFrame("NOVAABI1", payload);
  CHECK(frame);
  CHECK(nova::decodeRecord(Bytes(frame.value())));
  frame.value()[20] ^= 1;
  CHECK(!nova::decodeRecord(Bytes(frame.value())));
  auto entity = fixture::function();
  CHECK(nova::parseEntity(entity));
  auto text = canonicalJson(entity).value();
  auto offset = text.find("sysv-amd64");
  CHECK(offset != std::string::npos);
  text.replace(offset, 10, "sysv-amd65");
  CHECK(!nova::parseEntity(parseJson(text).value()));
  auto a = nova::parseEntity(fixture::layout(0)), b = nova::parseEntity(fixture::layout(8));
  CHECK(a && b);
  CHECK(a.value().id == b.value().id && a.value().contractDigest != b.value().contractDigest);
  auto diff = nova::firstDifference(a.value().contract, b.value().contract);
  CHECK(diff && diff->path == "/fields/0/offset");
  CHECK(!nova::firstDifference(a.value().contract, a.value().contract));
  CHECK(!nova::parseEntity(fixture::layout(17)));
  auto raw = canonicalJson(payload).value();
  auto abi = raw.find("nvc-nova-2.0-elf-v1");
  CHECK(abi != std::string::npos);
  raw.replace(abi, 19, "unsupported");
  CHECK(!nova::parseRecord(parseJson(raw).value()));
  auto duplicate = fixture::record({entity, entity});
  CHECK(!nova::parseRecord(duplicate));
  auto needs = fixture::record({}, {fixture::function(), fixture::layout()}, true);
  CHECK(nova::parseRecord(needs));
}
TEST_MAIN(run())
