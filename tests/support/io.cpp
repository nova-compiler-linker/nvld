#include "../Test.h"
#include "nvld/support/File.h"
#include "nvld/support/Frame.h"
#include "nvld/support/TaskExecutor.h"
#include <fstream>
#include <unistd.h>
using namespace nvld;
void run() {
  char name[] = "/tmp/nvld-io-XXXXXX";
  char *temp = ::mkdtemp(name);
  CHECK(temp);
  std::filesystem::path root(temp), path = root / "output";
  {
    auto output = AtomicFile::create(path);
    CHECK(output);
    CHECK(output.value().resize(8));
    CHECK(output.value().write(2, Bytes(std::string_view("abc"))));
    CHECK(!output.value().write(7, Bytes(std::string_view("xx"))));
    auto bytes = output.value().read(8);
    CHECK(bytes);
    CHECK(bytes.value()[0] == 0 && bytes.value()[2] == 'a' && bytes.value()[7] == 0);
    CHECK(output.value().publish());
    CHECK(!output.value().publish());
  }
  auto original = readFile(path);
  CHECK(original && original.value().bytes.size() == 8);
  {
    auto output = AtomicFile::create(path);
    CHECK(output);
    CHECK(output.value().resize(1));
    CHECK(output.value().write(0, Bytes(std::string_view("x"))));
  }
  CHECK(readFile(path).value().digest == original.value().digest);
  CHECK(!readFile(path, 7));
  CHECK(!readFile(root));
  auto alias = root / "alias";
  std::filesystem::create_hard_link(path, alias);
  CHECK(fileIdentity(path).value().value() == fileIdentity(alias).value().value());
  CHECK(!fileIdentity(root / "missing").value());
  CHECK(absolutePath(root, "a/../b").value() == root / "b");
  CHECK(!absolutePath("relative", "b"));
  CHECK(!absolutePath(root, std::string("a\0b", 3)));
  Json payload(Json::Object{{"schema", Json(int64_t(1))}});
  auto frame = encodeFrame("NOVAABI1", payload);
  CHECK(frame);
  CHECK(decodeFrame(Bytes(frame.value()), "NOVAABI1"));
  auto damaged = frame.value();
  damaged.back() ^= 1;
  CHECK(!decodeFrame(Bytes(damaged), "NOVAABI1"));
  damaged = frame.value();
  damaged.push_back(0);
  CHECK(!decodeFrame(Bytes(damaged), "NOVAABI1"));
  CHECK(!decodeFrame(Bytes(frame.value()), "NVRCERT1"));
  std::vector<size_t> result(1000);
  TaskExecutor executor(4);
  CHECK(executor.parallelFor(result.size(), [&](size_t i) -> Result<void> {
    result[i] = i * i;
    return {};
  }));
  for (size_t i = 0; i < result.size(); ++i)
    CHECK(result[i] == i * i);
  auto errors = executor.parallelFor(100, [&](size_t i) -> Result<void> {
    if (i == 3 || i == 5)
      return fail("test", std::to_string(i));
    return {};
  });
  CHECK(!errors && errors.error().diagnostics[0].message == "3");
  CancellationToken token;
  token.cancel();
  CHECK(!executor.parallelFor(100, [&](size_t) -> Result<void> { return {}; }, &token));
  std::filesystem::remove_all(root);
}
TEST_MAIN(run())
