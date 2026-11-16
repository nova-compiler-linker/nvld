#include "nvld/driver/Request.h"
#include "../Test.h"
#include <fstream>
#include <unistd.h>
using namespace nvld;
const std::string zero = "sha256:" + std::string(64, '0');
std::string target() {
  return R"({"profile":"x86_64-linux-gnu","os":"linux","arch":"x86_64","environment":"gnu","cpu-features":[],"minimum-os":"4.19","minimum-libc":"2.36","abi":"nvc-nova-2.0-elf-v1","runtime":{"family":"nova-runtime-v1","minimum-version":"1.0.0"}})";
}
std::string file(std::string path) {
  return "{\"path\":\"" + path + "\",\"digest\":\"" + zero + "\"}";
}
std::string sdk() {
  return "{\"schema\":1,\"target\":" + target() +
         R"(,"triple":"x86_64-unknown-linux-gnu","runtime-version":"1.1.0","crt-before":[])" +
         ",\"crt-after\":[],\"libraries\":[" + file("lib.a") + ",{\"group\":[" + file("lib.a") +
         "]}],\"provides\":[],\"linker-symbols\":[{\"name\":\"_end\",\"section\":\"@image\","
         "\"boundary\":\"end\"}]}";
}
std::string request() {
  return R"({"schema":1,"request-id":"test","operation":"link","requires":["nvc-2.0-static-link"],"base-dir":"/work","target":)" +
         target() +
         R"(,"product-kind":"executable","abi":"nvc-nova-2.0-elf-v1","runtime":{"family":"nova-runtime-v1","minimum-version":"1.0.0"},"inputs":[{"path":"a.o","kind":"object","digest":")" +
         zero +
         R"("}],"exports":[],"outputs":{"primary":"app"},"extensions":{"nvc-2.0-static-link":{"sdk":)" +
         file("sdk.json") + R"(,"root-package":"app","roles":["application"]}}})";
}
std::string replace(std::string source, const std::string &from, const std::string &to) {
  auto p = source.find(from);
  CHECK(p != std::string::npos);
  source.replace(p, from.size(), to);
  return source;
}
void run() {
  auto j = parseJson(request());
  CHECK(j);
  auto normalized = normalizeRequest(j.value());
  CHECK(normalized);
  CHECK(normalized.value().inputs[0].path == "/work/a.o");
  CHECK(normalized.value().output == "/work/app");
  auto reject = [&](const std::string &text) {
    auto json = parseJson(text);
    CHECK(json);
    auto r = normalizeRequest(json.value());
    CHECK(!r);
    CHECK(r.error().category == FailureClass::Request);
  };
  reject(replace(request(), "\"schema\":1", "\"schema\":2"));
  reject(replace(request(), "nvc-2.0-static-link\"]", "unknown\"]"));
  reject(replace(request(), "\"application\"", "\"native\""));
  reject(replace(request(), "\"a.o\"", "\"app\""));
  reject(replace(request(), "\"base-dir\":\"/work\"", "\"base-dir\":\"work\""));
  reject(replace(request(), "\"roles\":[\"application\"]", "\"roles\":[]"));
  reject(replace(request(), "\"minimum-os\":\"4.19\"", "\"minimum-os\":\"01.2\""));
  auto sj = parseJson(sdk());
  CHECK(sj);
  auto recipe = parseSdk(sj.value(), "/sdk");
  CHECK(recipe);
  CHECK(recipe.value().libraries.size() == 2);
  CHECK(recipe.value().libraries[1].grouped);
  CHECK(recipe.value().boundaries[0].end);
  CHECK(validateSdk(normalized.value(), recipe.value()));
  auto old = parseSdk(
      parseJson(replace(sdk(), "\"runtime-version\":\"1.1.0\"", "\"runtime-version\":\"0.9.0\""))
          .value(),
      "/sdk");
  CHECK(old);
  CHECK(!validateSdk(normalized.value(), old.value()));
  auto newKernel = parseSdk(parseJson(replace(sdk(), "4.19", "5.10")).value(), "/sdk");
  CHECK(newKernel);
  CHECK(!validateSdk(normalized.value(), newKernel.value()));
  CHECK(!parseSdk(parseJson(replace(sdk(), "@image", "@unknown")).value(), "/sdk"));
  CHECK(!parseSdk(sj.value(), "relative"));
  char name[] = "/tmp/nvld-request-XXXXXX";
  char *temp = ::mkdtemp(name);
  CHECK(temp);
  std::filesystem::path dir(temp);
  {
    std::ofstream out(dir / "sdk.json");
    out << sdk();
  }
  auto contents = readFile(dir / "sdk.json");
  CHECK(contents);
  auto r = replace(request(), "\"base-dir\":\"/work\"", "\"base-dir\":\"" + dir.string() + "\"");
  const std::string needle = "\"sdk\":" + file("sdk.json");
  std::string bound = replace(file("sdk.json"), zero, digestString(contents.value().digest));
  r = replace(r, needle, "\"sdk\":" + bound);
  {
    std::ofstream out(dir / "request.json");
    out << r;
  }
  CHECK(loadRequest(dir / "request.json"));
  {
    std::ofstream out(dir / "sdk.json", std::ios::app);
    out << ' ';
  }
  CHECK(!loadRequest(dir / "request.json"));
  std::filesystem::remove_all(dir);
}
TEST_MAIN(run())
