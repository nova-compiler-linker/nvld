#include "ProfileFixture.h"
#include "nvld/driver/ProfileImport.h"
using namespace nvld::algorithms;
void run(const char *path) {
  InputStore inputs;
  auto resources = resourceFixture(inputs, path);
  CHECK(resources);
  auto layout = layoutImage(resources.value(), {}, TaskExecutor(1));
  CHECK(layout);
  auto artifact = buildImage(resources.value(), layout.value());
  CHECK(artifact);
  auto map = buildLinkMap(resources.value(), layout.value(), artifact.value(), inputs);
  CHECK(map);
  Json::Array samples;
  for (const auto &chunk : resources.value().chunks) {
    if (!chunk.orderable || !chunk.input || !chunk.size)
      continue;
    auto section = resources.value()
                       .resolution()
                       .objects[chunk.input->object.index]
                       .object->sections[chunk.input->section];
    samples.emplace_back(Json::Object{
        {"address", Json(cache::unsignedHex(layout.value().chunk(chunk.id).address.value))},
        {"length", integer(chunk.size)},
        {"kind", Json(section.executable() ? "code" : "readonly")}});
  }
  samples.emplace_back(Json::Object{{"address", Json(cache::unsignedHex(0x70000000))},
                                    {"length", integer(8)},
                                    {"kind", Json("readonly")}});
  Json trace(
      Json::Object{{"schema", integer(1)},
                   {"target", Json(targetTriple)},
                   {"image-digest", Json(digestString(artifact.value().digest))},
                   {"phases", Json(Json::Array{Json(Json::Object{{"id", Json("start")},
                                                                 {"weight", integer(1)},
                                                                 {"page-budget", integer(3)},
                                                                 {"samples", Json(samples)}})})}});
  auto imported = importStartupSamples(map.value(), trace);
  if (!imported)
    throw std::runtime_error(imported.error().diagnostics[0].message);
  CHECK(imported.value().statistics.unmappedBytes == 8 &&
        imported.value().statistics.unmappedSamples == 1);
  CHECK(imported.value().statistics.orderableSamples == 8);
  auto profile = parseStartupProfile(imported.value().profile, resources.value());
  CHECK(profile && profile.value().accesses == 8);
  auto text = canonicalJson(trace);
  CHECK(text);
  auto changed = text.value();
  auto begin = changed.find("sha256:");
  CHECK(begin != std::string::npos);
  changed[begin + 7] = changed[begin + 7] == '0' ? '1' : '0';
  CHECK(!importStartupSamples(map.value(), parseJson(changed).value()));
  changed = text.value();
  begin = changed.find("\"kind\":\"code\"");
  CHECK(begin != std::string::npos);
  changed.replace(begin, 13, "\"kind\":\"readonly\"");
  CHECK(!importStartupSamples(map.value(), parseJson(changed).value()));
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
