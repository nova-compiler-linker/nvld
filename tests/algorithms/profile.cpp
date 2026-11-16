#include "ProfileFixture.h"
using namespace nvld::algorithms;
void run(const char *path) {
  InputStore store;
  auto plan = resourceFixture(store, path);
  CHECK(plan);
  auto json = profileFor(plan.value());
  auto profile = parseStartupProfile(json, plan.value());
  CHECK(profile);
  CHECK(profile.value().accesses == 4 && profile.value().orderable == 4);
  auto encoded = canonicalJson(json);
  CHECK(encoded);
  auto changed = encoded.value();
  auto position = changed.find("sha256:");
  CHECK(position != std::string::npos);
  changed[position + 7] = changed[position + 7] == '0' ? '1' : '0';
  auto parsed = parseJson(changed);
  CHECK(parsed);
  CHECK(!parseStartupProfile(parsed.value(), plan.value()));
  changed = encoded.value();
  position = changed.find("\"length\":2048");
  CHECK(position != std::string::npos);
  changed.replace(position, 13, "\"length\":9000");
  parsed = parseJson(changed);
  CHECK(parsed);
  CHECK(!parseStartupProfile(parsed.value(), plan.value()));
  changed = encoded.value();
  position = changed.find("\"kind\":\"code\"");
  CHECK(position != std::string::npos);
  changed.replace(position, 13, "\"kind\":\"readonly\"");
  parsed = parseJson(changed);
  CHECK(parsed);
  CHECK(!parseStartupProfile(parsed.value(), plan.value()));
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
