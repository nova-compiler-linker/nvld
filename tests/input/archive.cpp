#include "nvld/input/Archive.h"
#include "../Test.h"
#include "nvld/input/Elf.h"
#include "nvld/support/File.h"
using namespace nvld;
void member(std::vector<uint8_t> &out, const std::string &name,
            const std::vector<uint8_t> &payload) {
  std::string header(60, ' ');
  header.replace(0, name.size(), name);
  auto size = std::to_string(payload.size());
  header.replace(48, size.size(), size);
  header[58] = '`';
  header[59] = '\n';
  out.insert(out.end(), header.begin(), header.end());
  out.insert(out.end(), payload.begin(), payload.end());
  if (out.size() & 1)
    out.push_back('\n');
}
void wideIndex() {
  std::string magic = "!<arch>\n";
  std::vector<uint8_t> bytes(magic.begin(), magic.end());
  std::vector<uint8_t> index(18);
  index[7] = 1;
  index[15] = 86;
  index[16] = 'x';
  member(bytes, "/SYM64/", index);
  member(bytes, "a.o/", {'X'});
  auto archive = readArchive(Bytes(bytes));
  CHECK(archive && archive.value().candidates("x").size() == 1);
  CHECK(archive.value().members[0].headerOffset == 86);
}
void run(const char *fixture) {
  wideIndex();
  CHECK(readArchive(Bytes(std::string_view("!<arch>\n"))));
  CHECK(!readArchive(Bytes(std::string_view("!<thin>\n"))));
  auto file = readFile(fixture);
  CHECK(file);
  auto archive = readArchive(Bytes(file.value().bytes));
  CHECK(archive);
  CHECK(archive.value().members.size() == 2);
  CHECK(archive.value().members[0].name.rfind("a_very_long_archive_member_file_name", 0) == 0);
  CHECK(archive.value().candidates("answer").size() == 2);
  CHECK(archive.value().candidates("missing").empty());
  for (const auto &member : archive.value().members) {
    auto data = archive.value().memberData(member.ordinal);
    CHECK(data);
    CHECK(elf::readObject(data.value()));
  }
  auto damaged = file.value().bytes;
  damaged[8 + 58] = 'x';
  CHECK(!readArchive(Bytes(damaged)));
  damaged = file.value().bytes;
  for (size_t i = 0; i < 4; ++i)
    damaged[8 + 60 + 4 + i] = 0xff;
  CHECK(!readArchive(Bytes(damaged)));
  damaged = file.value().bytes;
  damaged.pop_back();
  CHECK(!readArchive(Bytes(damaged)));
  CHECK(!archive.value().memberData(2));
}
int main(int argc, char **argv) {
  try {
    CHECK(argc == 2);
    run(argv[1]);
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
