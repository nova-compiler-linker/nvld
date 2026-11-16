#include "nvld/support/Json.h"
#include "../Test.h"
#include "nvld/support/SemVer.h"
using namespace nvld;
void run() {
  auto p = parseJson(" {\"z\":-0,\"a\":[true,null,\"\\ud83d\\ude00\\u0000\"]} ");
  CHECK(p);
  auto c = canonicalJson(p.value());
  CHECK(c);
  CHECK(c.value() == "{\"a\":[true,null,\"😀\\u0000\"],\"z\":0}");
  CHECK(!parseJson("{\"a\":1,\"\\u0061\":2}"));
  CHECK(!parseJson("[1,]"));
  CHECK(!parseJson("{\"a\":1,}"));
  CHECK(!parseJson("true false"));
  CHECK(!parseJson("1e0"));
  CHECK(!parseJson("01"));
  CHECK(!parseJson("-"));
  CHECK(!parseJson("9007199254740992"));
  CHECK(parseJson("-9007199254740991"));
  CHECK(!parseJson("\"\\ud800\""));
  CHECK(!parseJson("\"\\udc00\""));
  CHECK(!parseJson(std::string("\"\xc0\x80\"", 4)));
  auto unicode = parseJson("{\"\\ue000\":0,\"\\ud800\\udc00\":1}");
  CHECK(unicode);
  CHECK(canonicalJson(unicode.value()).value() == "{\"𐀀\":1,\"\":0}");
  JsonLimits limits;
  limits.maxDepth = 1;
  CHECK(!parseJson("[[[]]]", limits));
  limits = {};
  limits.maxNodes = 2;
  CHECK(!parseJson("[1,2]", limits));
  limits = {};
  limits.maxString = 1;
  CHECK(!parseJson("\"ab\"", limits));
  Json duplicate(Json::Object{{"x", Json()}, {"x", Json()}});
  CHECK(!canonicalJson(duplicate));
  CHECK(!canonicalJson(Json(INT64_MAX)));
  auto parsed = parseJson(c.value());
  CHECK(parsed);
  CHECK(canonicalJson(parsed.value()).value() == c.value());
  CHECK(!jsonString(parsed.value(), "z"));
  CHECK(!required(parsed.value(), "missing"));
  CHECK(!rejectUnknownKeys(parsed.value(), {"a"}));
  const char *versions[] = {"1.0.0-alpha",  "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta",
                            "1.0.0-beta.2", "1.0.0-beta.11", "1.0.0-rc.1",       "1.0.0"};
  for (size_t i = 1; i < 8; ++i)
    CHECK(compare(parseSemVer(versions[i - 1]).value(), parseSemVer(versions[i]).value()) < 0);
  CHECK(compare(parseSemVer("1.2.3+a").value(), parseSemVer("1.2.3+b").value()) == 0);
  CHECK(!parseSemVer("1.2"));
  CHECK(!parseSemVer("01.2.3"));
  CHECK(!parseSemVer("1.2.3-01"));
  CHECK(!parseSemVer("1.2.3+"));
  CHECK(parseSemVer("1.2.3-rc.1+build.09").value().text() == "1.2.3-rc.1+build.09");
}
TEST_MAIN(run())
