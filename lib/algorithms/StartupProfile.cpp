#include "nvld/algorithms/StartupOrder.h"
#include <map>
#include <set>
namespace nvld::algorithms {
std::string profileObjectKey(const ResolvedObject &object) {
  return "o" + std::to_string(object.key.occurrence.index) +
         (object.key.member ? ":m" + std::to_string(*object.key.member) : "");
}
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-PROFILE", message, FailureClass::Input, Phase::Order);
}
Result<const Json::Array *> array(const Json &value, std::string_view key) {
  auto item = value.get(key);
  if (!item || !item->isArray())
    return bad("profile requires array " + std::string(key));
  return &item->array();
}
Result<uint64_t> number(const Json &value, std::string_view key) {
  auto item = value.get(key);
  if (!item || !item->isInteger() || item->integer() < 0)
    return bad("profile requires non-negative integer " + std::string(key));
  return static_cast<uint64_t>(item->integer());
}
} // namespace
Result<StartupProfile> parseStartupProfile(const Json &value, const ResourcePlan &resources) {
  auto fields = rejectUnknownKeys(
      value, {"schema", "target", "page-size", "objects", "phases", "optional-seeds"});
  if (!fields)
    return bad(fields.error().diagnostics[0].message);
  auto schema = number(value, "schema"), page = number(value, "page-size");
  auto target = jsonString(value, "target");
  if (!schema || !page || !target || schema.value() != 1 || page.value() != 4096 ||
      target.value() != targetTriple)
    return bad("unsupported profile schema, target or page size");
  auto objects = array(value, "objects"), phases = array(value, "phases");
  if (!objects)
    return objects.error();
  if (!phases)
    return phases.error();
  if (objects.value()->size() > 1000000 || phases.value()->empty() || phases.value()->size() > 4096)
    return bad("profile exceeds object/phase budget");
  std::map<std::string, const ResolvedObject *> current;
  for (const auto &object : resources.resolution().objects)
    current[profileObjectKey(object)] = &object;
  std::map<std::string, ObjectId> declared;
  std::set<SectionRef> declaredSections;
  for (const auto &object : *objects.value()) {
    fields = rejectUnknownKeys(object, {"key", "digest", "sections"});
    if (!fields)
      return bad("unknown profile object field");
    auto key = jsonString(object, "key"), digest = jsonString(object, "digest");
    auto sections = array(object, "sections");
    if (!key || !digest || !sections)
      return bad("malformed profile object");
    auto found = current.find(key.value());
    if (found == current.end())
      return bad("profile object is not admitted: " + key.value());
    if (!declared.emplace(key.value(), found->second->id).second)
      return bad("duplicate profile object");
    auto expected = parseDigest(digest.value());
    if (!expected || expected.value() != sha256(found->second->object->bytes))
      return bad("profile object digest mismatch: " + key.value());
    for (const auto &section : *sections.value()) {
      fields = rejectUnknownKeys(section, {"elf-index", "size", "alignment"});
      if (!fields)
        return bad("unknown profile section field");
      auto index = number(section, "elf-index"), size = number(section, "size"),
           alignment = number(section, "alignment");
      if (!index || !size || !alignment || !index.value() ||
          index.value() >= found->second->object->sections.size())
        return bad("invalid profile section index");
      const auto &s = found->second->object->sections[index.value()];
      if (s.size != size.value() || s.alignment != alignment.value() ||
          !declaredSections.insert({found->second->id, static_cast<uint32_t>(index.value())})
               .second)
        return bad("profile section shape mismatch or duplicate");
    }
  }
  StartupProfile profile;
  std::set<std::string> phaseIds;
  for (const auto &phase : *phases.value()) {
    fields = rejectUnknownKeys(phase, {"id", "weight", "page-budget", "accesses"});
    if (!fields)
      return bad("unknown profile phase field");
    auto id = jsonString(phase, "id");
    auto weight = number(phase, "weight"), budget = number(phase, "page-budget");
    auto accesses = array(phase, "accesses");
    if (!id || id.value().empty() || !phaseIds.insert(id.value()).second || !weight ||
        !weight.value() || !budget || !accesses)
      return bad("invalid or duplicate startup phase");
    StartupPhase out{id.value(), weight.value(), budget.value(), {}};
    if (accesses.value()->size() > 1000000 || profile.accesses + accesses.value()->size() > 4000000)
      return bad("profile exceeds access budget");
    for (const auto &access : *accesses.value()) {
      fields = rejectUnknownKeys(access, {"object", "section", "offset", "length", "kind"});
      if (!fields)
        return bad("unknown access field");
      auto object = jsonString(access, "object"), kind = jsonString(access, "kind");
      auto section = number(access, "section"), offset = number(access, "offset"),
           length = number(access, "length");
      if (!object || !kind || !section || !offset || !length || !declared.count(object.value()) ||
          (kind.value() != "code" && kind.value() != "readonly"))
        return bad("malformed startup access");
      SectionRef ref{declared.at(object.value()), static_cast<uint32_t>(section.value())};
      if (section.value() > UINT32_MAX || !declaredSections.count(ref))
        return bad("access references undeclared section");
      const auto &resolved = resources.resolution().objects[ref.object.index];
      const auto &s = resolved.object->sections[ref.section];
      if (!containsRange(s.size, offset.value(), length.value()))
        return bad("access exceeds input section");
      ++profile.accesses;
      if (!resolved.keptSections[ref.section]) {
        ++profile.filtered;
        continue;
      }
      auto chunks = resources.inputs.find(ref);
      if (chunks == resources.inputs.end() || chunks->second.size() != 1 || s.name == ".eh_frame" ||
          s.writable() || s.isTls() || s.type != elf::progbits || !s.allocated() ||
          s.executable() != (kind.value() == "code"))
        return bad("access is outside code/read-only input domain");
      if (!length.value())
        continue;
      if (resources.chunk(chunks->second[0]).orderable)
        ++profile.orderable;
      out.accesses.push_back({ref, offset.value(), length.value(), kind.value() == "code"});
    }
    profile.phases.push_back(std::move(out));
  }
  if (!profile.orderable)
    return bad("profile contains no effective access in an orderable domain");
  if (auto seeds = value.get("optional-seeds")) {
    if (!seeds->isArray() || seeds->array().size() > 64)
      return bad("invalid seed array");
    std::set<std::string> names;
    for (const auto &seed : seeds->array()) {
      fields = rejectUnknownKeys(seed, {"name", "per-output-section-order"});
      if (!fields)
        return bad("unknown seed field");
      auto name = jsonString(seed, "name");
      auto orders = array(seed, "per-output-section-order");
      if (!name || name.value().empty() || !names.insert(name.value()).second || !orders)
        return bad("invalid seed name");
      StartupSeed out;
      out.name = name.value();
      for (const auto &order : *orders.value()) {
        fields = rejectUnknownKeys(order, {"section", "chunks"});
        if (!fields)
          return bad("unknown seed order field");
        auto section = jsonString(order, "section");
        auto chunks = array(order, "chunks");
        if (!section || !chunks)
          return bad("malformed seed order");
        std::optional<OutputSectionId> selected;
        for (const auto &s : resources.sections)
          if (s.name == section.value()) {
            if (selected)
              return bad("ambiguous seed output section");
            selected = s.id;
          }
        if (!selected || out.order.count(*selected))
          return bad("unknown or duplicate seed output section");
        std::vector<ChunkId> list;
        for (const auto &chunk : *chunks.value()) {
          fields = rejectUnknownKeys(chunk, {"object", "section"});
          if (!fields)
            return bad("unknown seed chunk field");
          auto object = jsonString(chunk, "object");
          auto index = number(chunk, "section");
          if (!object || !index || index.value() > UINT32_MAX || !declared.count(object.value()))
            return bad("invalid seed chunk reference");
          auto found = resources.inputs.find(
              {declared.at(object.value()), static_cast<uint32_t>(index.value())});
          if (found == resources.inputs.end() || found->second.size() != 1 ||
              resources.chunk(found->second[0]).output != *selected)
            return bad("seed chunk does not belong to output section");
          list.push_back(found->second[0]);
        }
        out.order.emplace(*selected, std::move(list));
      }
      // The common layout validator checks permutation and fixed anchors before use.
      ScanOptions off;
      off.mode = ScanOptions::Mode::Off;
      auto trial = layoutImage(resources, off, TaskExecutor(1), out.order);
      if (!trial)
        return bad("seed violates layout constraints: " + trial.error().diagnostics[0].message);
      profile.seeds.push_back(std::move(out));
    }
  }
  return profile;
}
} // namespace nvld::algorithms
