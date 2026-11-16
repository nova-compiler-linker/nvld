#include "../Test.h"
#include "nvld/support/Bytes.h"
#include "nvld/support/Sha256.h"
#include "nvld/support/Utf8.h"
#include <limits>
using namespace nvld;
void run() {
  CHECK(!checkedAdd(UINT64_MAX, 1));
  CHECK(checkedAdd(UINT64_MAX, 0).value() == UINT64_MAX);
  CHECK(!checkedMultiply(UINT64_MAX, 2));
  CHECK(checkedMultiply(0, UINT64_MAX).value() == 0);
  CHECK(alignUp(17, 16).value() == 32);
  CHECK(!alignUp(UINT64_MAX, 2));
  CHECK(!alignUp(7, 3));
  CHECK(containsRange(10, 10, 0));
  CHECK(!containsRange(10, 9, UINT64_MAX));
  std::vector<uint8_t> data{0xe5, 0x8e, 0x26};
  ByteReader r{Bytes(data)};
  CHECK(r.uleb().value() == 624485);
  data = {0x9b, 0xf1, 0x59};
  r = ByteReader{Bytes(data)};
  CHECK(r.sleb().value() == -624485);
  data.assign(10, 0xff);
  CHECK(!ByteReader{Bytes(data)}.uleb());
  CHECK(!ByteReader{Bytes(data)}.sleb());
  CHECK(!Bytes(data).integer(9, 2));
  CHECK(!Bytes(data).slice(UINT64_MAX, 1));
  data = {0x34, 0x12, 0, 0x61};
  CHECK(Bytes(data).integer(0, 2).value() == 0x1234);
  CHECK(Bytes(data).integer(0, 2, false).value() == 0x3412);
  CHECK(Bytes(data).cString(0).value().size() == 2);
  CHECK(!Bytes(data).cString(3));
  CHECK(decodeUtf8("Nova 中文").value().size() == 7);
  CHECK(!decodeUtf8(std::string("\xc0\x80", 2)));
  CHECK(!decodeUtf8(std::string("\xed\xa0\x80", 3)));
  CHECK(!decodeUtf8(std::string("\xf4\x90\x80\x80", 4)));
  std::string scalar;
  CHECK(appendUtf8(scalar, 0x1f600));
  CHECK(decodeUtf8(scalar).value()[0] == 0x1f600);
  CHECK(utf16Key(scalar).value().size() == 2);
  CHECK(hexDigest(sha256(Bytes(std::string_view("")))) ==
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(hexDigest(sha256(Bytes(std::string_view("abc")))) ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  std::string million(1000000, 'a');
  CHECK(hexDigest(sha256(Bytes(million))) ==
        "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  Sha256 h;
  for (char c : million)
    h.update(Bytes(std::string_view(&c, 1)));
  CHECK(h.finish() == sha256(Bytes(million)));
  CHECK(h.finish() == h.finish());
  CHECK(parseDigest(digestString(h.finish())).value() == h.finish());
  CHECK(!parseDigest("sha256:BAD"));
}
TEST_MAIN(run())
