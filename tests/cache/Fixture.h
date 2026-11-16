#pragma once
#include "../Test.h"
#include "nvld/cache/Certificate.h"
using namespace nvld;
struct CacheFixture {
  InputStore store;
  InputGraph graph;
};
inline CacheFixture cacheFixture(const std::filesystem::path &root,
                                 const std::string &app = "app.o",
                                 const std::string &early = "A.a") {
  CacheFixture fixture;
  for (const auto &name : {app, early, std::string("B.a")}) {
    auto bytes = readFile(root / name);
    CHECK(bytes);
    auto snapshot = fixture.store.adopt(std::move(bytes.value()));
    CHECK(snapshot);
    InputOccurrenceId id{static_cast<uint32_t>(fixture.graph.occurrences.size())};
    fixture.graph.occurrences.push_back(
        {id, snapshot.value(), name.back() == 'a' ? InputKind::Archive : InputKind::Object,
         InputRole::Native});
    fixture.graph.nodes.push_back({false, {id}});
  }
  return fixture;
}
inline Json cacheEnvironment(const CacheFixture &fixture) {
  return cache::resolutionEnvironment(fixture.store, fixture.graph, {}, Json("test-target"),
                                      "test-build")
      .value();
}
