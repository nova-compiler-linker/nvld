#pragma once
#include "../Test.h"
#include "nvld/algorithms/StartupOrder.h"
using namespace nvld;
inline Json integer(uint64_t value) { return Json(static_cast<int64_t>(value)); }
inline Json profileFor(const ResourcePlan &plan) {
  Json::Array objects, accesses;
  for (const auto &object : plan.resolution().objects) {
    Json::Array sections;
    for (uint32_t i = 1; i < object.object->sections.size(); ++i) {
      const auto &s = object.object->sections[i];
      sections.emplace_back(Json::Object{{"elf-index", integer(i)},
                                         {"size", integer(s.size)},
                                         {"alignment", integer(s.alignment)}});
      if (s.name == ".text.c0" || s.name == ".text.c2" || s.name == ".rodata.d0" ||
          s.name == ".rodata.d2")
        accesses.emplace_back(Json::Object{{"object", Json(algorithms::profileObjectKey(object))},
                                           {"section", integer(i)},
                                           {"offset", integer(0)},
                                           {"length", integer(s.size)},
                                           {"kind", Json(s.executable() ? "code" : "readonly")}});
    }
    objects.emplace_back(Json::Object{{"key", Json(algorithms::profileObjectKey(object))},
                                      {"digest", Json(digestString(sha256(object.object->bytes)))},
                                      {"sections", Json(std::move(sections))}});
  }
  return Json(Json::Object{
      {"schema", integer(1)},
      {"target", Json(targetTriple)},
      {"page-size", integer(4096)},
      {"objects", Json(std::move(objects))},
      {"phases", Json(Json::Array{Json(Json::Object{{"id", Json("startup")},
                                                    {"weight", integer(1)},
                                                    {"page-budget", integer(2)},
                                                    {"accesses", Json(std::move(accesses))}})})}});
}
inline Result<ResourcePlan> resourceFixture(InputStore &store, const char *path) {
  auto file = readFile(path);
  if (!file)
    return file.error();
  auto snapshot = store.adopt(std::move(file.value()));
  if (!snapshot)
    return snapshot.error();
  InputGraph graph;
  graph.occurrences.push_back({{0}, snapshot.value(), InputKind::Object, InputRole::Native});
  graph.nodes.push_back({false, {{0}}});
  auto resolved = resolveInputs(store, graph);
  if (!resolved)
    return resolved.error();
  auto checked = nova::validateRawElfForTesting(std::move(resolved.value()));
  if (!checked)
    return checked.error();
  TargetDescriptor target;
  target.minimumOs = parseSemVer("5.0.0").value();
  return planResources(std::move(checked.value()), target);
}
