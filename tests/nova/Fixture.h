#pragma once
#include "nvld/nova/Record.h"
namespace fixture {
using nvld::Json;
inline Json logical(const char *type) {
  return Json(Json::Object{{"mode", Json("value")}, {"type", Json(type)}});
}
inline Json entity(Json identity, Json contract) {
  return Json(
      Json::Object{{"id", Json(nvld::nova::identityDigest(identity).value())},
                   {"identity", identity},
                   {"contract", contract},
                   {"contract-digest", Json(nvld::nova::identityDigest(contract).value())}});
}
inline Json function(const std::string &symbol = "_NV4demo3app4main_vE",
                     const std::string &package = "demo", const std::string &module = "app",
                     const std::string &name = "main") {
  Json identity(Json::Object{{"kind", Json("function")},
                             {"package", Json(package)},
                             {"module", Json(module)},
                             {"owner", Json()},
                             {"name", Json(name)},
                             {"execution", Json("sync")},
                             {"params", Json(Json::Array{})}});
  Json contract(Json::Object{
      {"symbol", Json(symbol)},
      {"cc", Json("sysv-amd64")},
      {"execution", Json("sync")},
      {"receiver", Json()},
      {"params", Json(Json::Array{})},
      {"result", logical("int")},
      {"physical",
       Json(Json::Object{{"params", Json(Json::Array{})},
                         {"result", Json(Json::Object{{"type", Json("i32")},
                                                      {"attributes", Json(Json::Array{})}})}})}});
  return entity(identity, contract);
}
inline Json target() {
  return nvld::parseJson(
             R"({"profile":"x86_64-linux-gnu","os":"linux","arch":"x86_64","environment":"gnu","cpu-features":[],"minimum-os":"4.19","minimum-libc":"2.36","abi":"nvc-nova-2.0-elf-v1","runtime":{"family":"nova-runtime-v1","minimum-version":"1.0.0"}})")
      .value();
}
inline Json record(Json::Array provides = {}, Json::Array needs = {}, bool entry = true,
                   const std::string &module = "app") {
  if (provides.empty() && entry)
    provides.push_back(function());
  Json entryJson;
  if (entry) {
    auto main = function();
    entryJson = Json(Json::Object{{"id", *main.get("id")},
                                  {"symbol", Json("_NV4demo3app4main_vE")},
                                  {"execution", Json("sync")},
                                  {"params", Json(Json::Array{})},
                                  {"result", Json("int")},
                                  {"c-adapter", Json("main")}});
  }
  return Json(Json::Object{
      {"schema", Json(int64_t(1))},
      {"requires", Json(Json::Array{Json("nvc-2.0-static-link")})},
      {"abi", Json(nvld::novaAbi)},
      {"target", target()},
      {"runtime", *target().get("runtime")},
      {"package", Json(Json::Object{{"origin", Json("local:test")},
                                    {"namespace", Json("demo")},
                                    {"name", Json("demo")},
                                    {"version", Json("1.0.0")}})},
      {"series", Json("v1")},
      {"variant", Json("default")},
      {"interface-digests", Json(Json::Array{})},
      {"provides", Json(std::move(provides))},
      {"needs", Json(std::move(needs))},
      {"initialization", Json(Json::Array{})},
      {"extensions",
       Json(Json::Object{
           {"nvc-2.0-static-link",
            Json(Json::Object{
                {"semantic-baseline", Json("nova-2.0-2026-10-15")},
                {"triple", Json(nvld::targetTriple)},
                {"data-layout",
                 Json("e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128")},
                {"module", Json(module)},
                {"entry", entryJson},
                {"uses", Json(Json::Array{})}})}})}});
}
inline Json layout(int64_t offset = 0) {
  Json identity(Json::Object{{"kind", Json("class-layout")},
                             {"package", Json("demo")},
                             {"module", Json("lib")},
                             {"owner", Json()},
                             {"name", Json("Point")}});
  Json contract(
      Json::Object{{"base", Json()},
                   {"size", Json(int64_t(16))},
                   {"alignment", Json(int64_t(8))},
                   {"vptr-offset", Json()},
                   {"vtable-header-bytes", Json(int64_t(0))},
                   {"fields", Json(Json::Array{Json(Json::Object{{"owner", Json("demo.lib.Point")},
                                                                 {"name", Json("x")},
                                                                 {"type", Json("int")},
                                                                 {"offset", Json(offset)}})})},
                   {"slots", Json(Json::Array{})}});
  return entity(identity, contract);
}
} // namespace fixture
