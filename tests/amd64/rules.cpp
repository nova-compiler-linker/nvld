#include "../Test.h"
#include "nvld/target/Amd64.h"
using namespace nvld;
void run() {
  amd64::Operands o;
  o.symbol = 0x401000;
  o.place = 0x400100;
  o.addend = -4;
  auto pc = amd64::evaluate(amd64::classify(2).value(), o);
  CHECK(pc);
  CHECK(Bytes(pc.value()).integer(0, 4).value() == 0xefc);
  o.symbol = uint64_t(1) << 32;
  o.addend = 0;
  CHECK(!amd64::evaluate(amd64::classify(10).value(), o));
  o.symbol = 0;
  o.addend = -1;
  CHECK(!amd64::evaluate(amd64::classify(10).value(), o));
  CHECK(Bytes(amd64::evaluate(amd64::classify(11).value(), o).value()).integer(0, 4).value() ==
        0xffffffffu);
  CHECK(amd64::encodeValue(255, 1, amd64::Range::SignedOrUnsigned));
  CHECK(!amd64::encodeValue(256, 1, amd64::Range::SignedOrUnsigned));
  CHECK(amd64::encodeValue(-128, 1, amd64::Range::SignedOrUnsigned));
  CHECK(!amd64::encodeValue(-129, 1, amd64::Range::SignedOrUnsigned));
  CHECK(!amd64::encodeValue(128, 1, amd64::Range::Signed));
  CHECK(!amd64::classify(5));
  CHECK(!amd64::classify(37));
  CHECK(!amd64::classify(43));
  CHECK(!amd64::validateSymbol(amd64::classify(1).value(), elf::tlsType));
  CHECK(!amd64::validateSymbol(amd64::classify(23).value(), elf::object));
  o.tpOffset = -64;
  o.addend = 0;
  auto tls = amd64::evaluate(amd64::classify(23).value(), o);
  CHECK(tls);
  CHECK(Bytes(tls.value()).integer(0, 4).value() == 0xffffffc0u);
  o.slot = 0x402100;
  o.gotBase = 0x402000;
  CHECK(Bytes(amd64::evaluate(amd64::classify(3).value(), o).value()).integer(0, 4).value() ==
        0x100);
  CHECK(!amd64::evaluate(amd64::classify(19).value(), o));
  CHECK(amd64::wideString(-__int128(123)) == "-123");
  CHECK(amd64::wideString(__int128(1) << 100) == "1267650600228229401496703205376");
}
TEST_MAIN(run())
