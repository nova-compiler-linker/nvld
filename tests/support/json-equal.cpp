#include "../Test.h"
#include "nvld/support/Json.h"
using namespace nvld;
void run() {
  auto a = parseJson(R"({"z":[1,"a",true,null],"a":{"x":2,"y":3}})");
  auto b = parseJson(R"({"a":{"y":3,"x":2},"z":[1,"a",true,null]})");
  CHECK(a && b && equalJson(a.value(), b.value()).value());
  CHECK(!equalJson(Json(int64_t{1}), Json(true)).value());
  CHECK(!equalJson(Json("1"), Json(int64_t{1})).value());
  CHECK(!equalJson(Json(Json::Array{Json("a"), Json("b")}), Json(Json::Array{Json("b"), Json("a")}))
             .value());
  CHECK(!equalJson(Json(Json::Object{{"x", Json()}}), Json(Json::Object{{"y", Json()}})).value());
  auto duplicate = Json(Json::Object{{"x", Json()}, {"x", Json()}});
  CHECK(!equalJson(duplicate, duplicate));
  JsonLimits limits;
  limits.maxNodes = 2;
  auto result = equalJson(a.value(), b.value(), limits);
  CHECK(!result && result.error().category == FailureClass::Resource);
  limits = {};
  limits.maxDepth = 1;
  CHECK(!equalJson(a.value(), b.value(), limits));
  limits = {};
  limits.maxString = 1;
  CHECK(!equalJson(Json("long"), Json("long"), limits));
  CHECK(!jsonEncodedSize(duplicate));
  CHECK(!jsonEncodedSize(Json(std::string(1, char(0xff)))));
  CHECK(!jsonEncodedSize(Json(INT64_MAX)));
  auto escaped = Json(std::string("a\n\0\\\"", 5));
  auto size = jsonEncodedSize(escaped);
  CHECK(size && size.value() == canonicalJson(escaped).value().size());
  limits = {};
  limits.maxBytes = size.value() - 1;
  CHECK(!jsonEncodedSize(escaped, limits));
  limits.maxBytes = size.value();
  CHECK(jsonEncodedSize(escaped, limits));
  for (auto text : {"null", "true", "false", "123", "\"a\"", "[]", "{}", "{\"a\":1,\"b\":[2]}",
                    "{\"b\":[2],\"a\":1}"}) {
    auto value = parseJson(text);
    CHECK(value);
    CHECK(equalJson(value.value(), value.value()).value());
    auto size = jsonEncodedSize(value.value());
    CHECK(size && size.value() == canonicalJson(value.value()).value().size());
    for (auto other : {"null", "false", "123", "{}", "{\"a\":1,\"b\":[2]}"}) {
      auto rhs = parseJson(other);
      auto same = equalJson(value.value(), rhs.value());
      CHECK(same && same.value() == (canonicalJson(value.value()).value() ==
                                     canonicalJson(rhs.value()).value()));
    }
  }
}
TEST_MAIN(run())
