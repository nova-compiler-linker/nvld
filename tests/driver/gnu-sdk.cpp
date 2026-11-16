#include "../Test.h"
#include "../nova/Fixture.h"
#include "nvld/driver/GnuSdk.h"
#include <fstream>
using namespace nvld;
void write(const std::filesystem::path &path, const std::string &bytes) {
  std::ofstream file(path, std::ios::binary);
  file << bytes;
  file.close();
  CHECK(file);
}
void run(const char *object) {
  auto parsed = parseStaticArchiveScript("/* GNU ld script */ OUTPUT_FORMAT(elf64-x86-64) GROUP "
                                         "(/usr/lib/a.a AS_NEEDED (\"b b.a\", c.a)) ;");
  CHECK(parsed && parsed.value().grouped &&
        parsed.value().paths == std::vector<std::string>({"/usr/lib/a.a", "b b.a", "c.a"}));
  parsed = parseStaticArchiveScript("# comment\nINPUT (a.a b.a)");
  CHECK(parsed && !parsed.value().grouped && parsed.value().paths.size() == 2);
  for (const auto *text : {"GROUP ()", "GROUP (a.a,)", "GROUP (-lc)", "GROUP (AS_NEEDED ())",
                           "GROUP (a.a) INPUT (b.a)", "GROUP (a.a", "/*", "SEARCH_DIR(/usr/lib)",
                           "OUTPUT_FORMAT(elf32-i386) INPUT (a.a)", "GROUP (\"a.a)", "INPUT ({x})"})
    CHECK(!parseStaticArchiveScript(text));
  CHECK(!parseStaticArchiveScript(std::string("INPUT(a\0.a)", 12)));
  std::string nested = "a.a";
  for (unsigned i = 0; i < 18; ++i)
    nested = "AS_NEEDED(" + nested + ")";
  CHECK(!parseStaticArchiveScript("GROUP(" + nested + ")"));
  auto root = std::filesystem::path(object).parent_path() / "sysroot";
  auto libraries = root / "usr/lib";
  std::filesystem::create_directories(libraries);
  std::filesystem::copy_file(object, libraries / "crt.o");
  write(libraries / "a.a", "!<arch>\n");
  write(libraries / "b b.a", "!<arch>\n");
  write(libraries / "libm.a", "OUTPUT_FORMAT(elf64-x86-64) GROUP (a.a AS_NEEDED (\"b b.a\"))");
  auto descriptor =
      Json(Json::Object{{"schema", int64_t{1}},
                        {"target", fixture::target()},
                        {"triple", targetTriple},
                        {"runtime-version", "1.0.0"},
                        {"crt-before", Json::Array{Json(Json::Object{{"path", "/usr/lib/crt.o"}})}},
                        {"crt-after", Json::Array{}},
                        {"libraries", Json::Array{Json(Json::Object{{"path", "usr/lib/libm.a"}})}},
                        {"provides", Json::Array{}},
                        {"linker-symbols", Json::Array{}}});
  auto output = root.parent_path() / "imported-sdk.json";
  auto imported = importGnuSdk(descriptor, root, output);
  CHECK(imported);
  const auto &group = imported.value().descriptor.get("libraries")->array()[0];
  CHECK(group.get("group") && group.get("group")->array().size() == 2);
  CHECK(group.get("group")->array()[0].get("path")->string() ==
        std::filesystem::canonical(libraries / "a.a").string());
  CHECK(imported.value().sources.array().size() == 4);
  auto sdk = parseSdk(imported.value().descriptor, output.parent_path());
  CHECK(sdk && sdk.value().libraries[0].grouped && sdk.value().libraries[0].archives.size() == 2);
  CHECK(!importGnuSdk(descriptor, root, libraries / "libm.a"));
  auto alias = root.parent_path() / "alias-script";
  std::filesystem::create_hard_link(libraries / "libm.a", alias);
  CHECK(!importGnuSdk(descriptor, root, alias));
  write(libraries / "libm.a", "INPUT(a.a nested.a)");
  write(libraries / "nested.a", "GROUP(\"b b.a\" a.a)");
  imported = importGnuSdk(descriptor, root, output);
  CHECK(imported && imported.value().descriptor.get("libraries")->array().size() == 2);
  CHECK(imported.value().descriptor.get("libraries")->array()[1].get("group"));
  auto outer = descriptor.object();
  for (auto &field : outer)
    if (field.first == "libraries")
      field.second = Json(Json::Array{Json(
          Json::Object{{"group", Json::Array{Json(Json::Object{{"path", "usr/lib/libm.a"}})}}})});
  imported = importGnuSdk(Json(std::move(outer)), root, output);
  CHECK(imported &&
        imported.value().descriptor.get("libraries")->array()[0].get("group")->array().size() == 3);
  write(libraries / "nested.a", "INPUT(libm.a)");
  CHECK(!importGnuSdk(descriptor, root, output));
  write(libraries / "libm.a", "GROUP(../../../outside.a)");
  CHECK(!importGnuSdk(descriptor, root, output));
  write(libraries / "outside-link.a", "!<arch>\n");
  std::filesystem::remove(libraries / "outside-link.a");
  write(root.parent_path() / "outside.a", "!<arch>\n");
  std::filesystem::create_symlink(root.parent_path() / "outside.a", libraries / "outside-link.a");
  write(libraries / "libm.a", "INPUT(outside-link.a)");
  CHECK(!importGnuSdk(descriptor, root, output));
  write(libraries / "libm.a", "GROUP(a.a)");
  auto templatePath = root.parent_path() / "sdk-template.json";
  write(templatePath, canonicalJson(descriptor).value());
  auto bound = writeImportedGnuSdk(templatePath, root, output);
  CHECK(bound && readFile(output).value().digest == bound.value().digest);
  CHECK(!writeImportedGnuSdk(templatePath, root, templatePath));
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
