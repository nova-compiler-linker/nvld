#include "../Test.h"
#include "nvld/support/Io.h"
using namespace nvld;
class Forged : public InputProvider {
public:
  Result<FileContents> read(const std::filesystem::path &path, uint64_t) override {
    return FileContents{path, {1, 1}, {1, 2, 3}, {}};
  }
  Result<std::optional<FileIdentity>> identity(const std::filesystem::path &) override {
    return std::optional<FileIdentity>{{1, 1}};
  }
};
void run() {
  MemoryFileSystem files;
  CHECK(files.put("/work/input", {1, 2, 3}));
  CHECK(files.alias("/work/alias", "/work/input"));
  auto first = readInput(&files, "/work/input", 16), alias = readInput(&files, "/work/alias", 16);
  CHECK(first && alias);
  CHECK(first.value().identity == alias.value().identity);
  CHECK(!readInput(&files, "/work/input", 2));
  CHECK(!files.put("relative", {}));
  auto output = createOutput(&files, "/work/input");
  CHECK(output);
  CHECK(output.value()->resize(4));
  CHECK(output.value()->write(1, Bytes(std::string_view("ab"))));
  CHECK(!output.value()->write(3, Bytes(std::string_view("ab"))));
  CHECK(files.read("/work/input", 16).value().bytes == std::vector<uint8_t>({1, 2, 3}));
  CHECK(!output.value()->publish(01000));
  CHECK(output.value()->read(4).value() == std::vector<uint8_t>({0, 'a', 'b', 0}));
  CHECK(output.value()->publish(0755));
  CHECK(output.value()->published());
  CHECK(files.mode("/work/input").value() == 0755);
  CHECK(files.read("/work/input", 16).value().bytes == std::vector<uint8_t>({0, 'a', 'b', 0}));
  CHECK(files.read("/work/alias", 16).value().bytes == first.value().bytes);
  CHECK(!output.value()->write(0, Bytes(std::string_view("x"))));
  CHECK(!output.value()->publish(0644));
  {
    auto discarded = files.create("/work/input");
    CHECK(discarded);
    CHECK(discarded.value()->resize(100));
  }
  CHECK(files.read("/work/input", 16).value().bytes.size() == 4);
  Forged forged;
  CHECK(!readInput(&forged, "/work/input", 16));
}
int main() {
  try {
    run();
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
