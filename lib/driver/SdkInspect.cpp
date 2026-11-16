#include "nvld/driver/SdkInspect.h"
#include <algorithm>
#include <set>
namespace nvld {
namespace {
Json number(uint64_t value) {
  return value <= uint64_t(Json::maxInteger) ? Json(static_cast<int64_t>(value))
                                             : Json(cache::unsignedHex(value));
}
struct ObjectSource {
  SnapshotId snapshot;
  std::optional<uint32_t> member;
  std::string name;
  Bytes bytes;
};
struct Requirement {
  std::map<uint32_t, uint64_t> relocations;
  std::map<std::pair<uint32_t, uint64_t>, uint64_t> sectionKinds;
  uint64_t symbols = 0, undefined = 0, weak = 0, common = 0, tls = 0, ifunc = 0, groups = 0,
           fdes = 0;
  std::vector<Diagnostic> diagnostics;
  Json detail;
};
struct Selected {
  std::string path, digest;
  std::optional<uint32_t> member;
};
Result<std::vector<Selected>> selectedObjects(const std::optional<Json> &map) {
  std::vector<Selected> selected;
  if (!map)
    return selected;
  auto schema = jsonInteger(*map, "schema");
  auto target = jsonString(*map, "target");
  auto objects = map->get("objects");
  if (!schema || schema.value() != 1 || !target || target.value() != targetTriple || !objects ||
      !objects->isArray())
    return fail("NOVA-L-SDK-INSPECT", "invalid selected-object map", FailureClass::Request);
  for (const auto &object : objects->array()) {
    auto path = jsonString(object, "snapshot-path"), digest = jsonString(object, "digest");
    auto member = object.get("member");
    if (!path || !digest || !parseDigest(digest.value()) || !member)
      return fail("NOVA-L-SDK-INSPECT", "incomplete selected-object identity",
                  FailureClass::Request);
    Selected row{path.value(), digest.value(), {}};
    if (!member->isNull()) {
      if (!member->isInteger() || member->integer() < 0 || member->integer() >= UINT32_MAX)
        return fail("NOVA-L-SDK-INSPECT", "invalid selected member index", FailureClass::Request);
      row.member = static_cast<uint32_t>(member->integer());
    }
    selected.push_back(std::move(row));
  }
  return selected;
}
void errors(Requirement &requirement, const Failure &failure, const std::string &path) {
  for (auto d : failure.diagnostics) {
    d.origin.path = path;
    requirement.diagnostics.push_back(std::move(d));
  }
}
Json histogram(const std::map<uint32_t, uint64_t> &relocations) {
  Json::Array rows;
  for (auto row : relocations) {
    auto rule = amd64::classify(row.first);
    rows.emplace_back(Json::Object{{"type", number(row.first)},
                                   {"name", rule ? Json(rule.value().name) : Json()},
                                   {"count", number(row.second)}});
  }
  return Json(std::move(rows));
}
Requirement inspectObject(const ObjectSource &source, const FileContents &file,
                          const TargetDescriptor &target) {
  Requirement requirement;
  auto path = file.path.string();
  if (source.member)
    path += "(" + source.name + ")";
  auto object = elf::readObject(source.bytes);
  if (!object) {
    errors(requirement, object.error(), path);
    return requirement;
  }
  const auto &input = object.value();
  auto kept = previewSections(input, {});
  Json::Array sections, undefined, ifuncs, tlsSymbols, models, ehEncodings;
  NoteMerger notes;
  for (uint32_t i = 1; i < input.sections.size(); ++i) {
    const auto &section = input.sections[i];
    if (!kept[i])
      continue;
    if (section.allocated())
      ++requirement.sectionKinds[{section.type, section.flags}];
    auto policy = classifySection(section);
    if (!policy)
      errors(requirement, policy.error(), path);
    sections.emplace_back(Json::Object{{"index", number(i)},
                                       {"name", Json(section.name)},
                                       {"type", number(section.type)},
                                       {"flags", Json(cache::unsignedHex(section.flags))},
                                       {"size", Json(cache::unsignedHex(section.size))},
                                       {"alignment", Json(cache::unsignedHex(section.alignment))},
                                       {"supported", Json(bool(policy))}});
    if (section.name == ".nova.abi") {
      if (source.member)
        errors(requirement,
               fail("NOVA-L-ABI", "Nova metadata in SDK archive members is unsupported",
                    FailureClass::Input, Phase::Abi),
               path);
      auto bytes = input.sectionData(i);
      if (!bytes)
        errors(requirement, bytes.error(), path);
      else {
        auto record = nova::decodeRecord(bytes.value());
        if (!record)
          errors(requirement, record.error(), path);
      }
    }
    if (!policy)
      continue;
    if (policy.value().action == SectionAction::Notes ||
        policy.value().action == SectionAction::Properties) {
      auto bytes = input.sectionData(i);
      if (!bytes)
        errors(requirement, bytes.error(), path);
      else {
        auto merged = notes.add(bytes.value(), policy.value().action == SectionAction::Properties);
        if (!merged)
          errors(requirement, merged.error(), path);
      }
    }
    if (policy.value().action == SectionAction::EhFrame) {
      auto frame = decodeEhFrame(input, i);
      if (!frame)
        errors(requirement, frame.error(), path);
      else
        for (const auto &record : frame.value().records) {
          if (!record.cie)
            ++requirement.fdes;
          ehEncodings.emplace_back(Json::Object{{"section", number(i)},
                                                {"offset", Json(cache::unsignedHex(record.offset))},
                                                {"cie", Json(record.cie)},
                                                {"length-width", number(record.lengthWidth)},
                                                {"fde-encoding", number(record.fdeEncoding)},
                                                {"lsda-encoding", number(record.lsdaEncoding)}});
        }
    }
  }
  auto baseline = notes.ordinary(target.minimumOs);
  if (!baseline)
    errors(requirement, baseline.error(), path);
  for (const auto &relocation : input.relocations) {
    const auto &section = input.sections[relocation.sourceSection];
    if (!kept[relocation.sourceSection] || !section.allocated() || !relocation.type)
      continue;
    ++requirement.relocations[relocation.type];
    auto rule = amd64::classify(relocation.type);
    if (!rule)
      errors(requirement, rule.error(), path);
    else if (section.type == elf::nobits ||
             !containsRange(section.size, relocation.offset, rule.value().width))
      errors(requirement,
             fail("NOVA-L-RELOCATION", "patch does not lie in input file bytes",
                  FailureClass::Input, Phase::Resources),
             path);
  }
  requirement.groups = input.groups.size();
  for (const auto &symbol : input.symbols) {
    ++requirement.symbols;
    if (symbol.binding == elf::weak || symbol.binding == elf::unique)
      ++requirement.weak;
    if (symbol.kind == elf::SymbolSection::Common)
      ++requirement.common;
    if (symbol.binding != elf::local && symbol.kind == elf::SymbolSection::Undefined &&
        !symbol.name.empty()) {
      ++requirement.undefined;
      undefined.emplace_back(symbol.name);
    }
    if (symbol.type == elf::tlsType) {
      ++requirement.tls;
      tlsSymbols.emplace_back(symbol.name);
    }
    if (symbol.type == elf::ifunc) {
      ++requirement.ifunc;
      ifuncs.emplace_back(symbol.name);
    }
  }
  auto tls = amd64::planTlsTransforms(input, kept);
  if (!tls)
    errors(requirement, tls.error(), path);
  else
    for (const auto &transform : tls.value().transforms)
      models.emplace_back(Json::Object{{"section", number(transform.section)},
                                       {"offset", Json(cache::unsignedHex(transform.offset))},
                                       {"kind", number(static_cast<uint64_t>(transform.kind))},
                                       {"bytes", number(transform.original.size())}});
  Json::Array diagnostics;
  for (const auto &diagnostic : requirement.diagnostics)
    diagnostics.push_back(diagnosticJson(diagnostic));
  requirement.detail = Json(Json::Object{{"sections", Json(std::move(sections))},
                                         {"undefined-symbols", Json(std::move(undefined))},
                                         {"ifunc-symbols", Json(std::move(ifuncs))},
                                         {"tls-symbols", Json(std::move(tlsSymbols))},
                                         {"tls-transforms", Json(std::move(models))},
                                         {"eh-records", Json(std::move(ehEncodings))},
                                         {"relocations", histogram(requirement.relocations)},
                                         {"diagnostics", Json(std::move(diagnostics))}});
  return requirement;
}
} // namespace
Result<SdkInspection> inspectSdk(const SdkRecipe &sdk, const std::optional<Json> &linkMap,
                                 const SdkInspectionOptions &options) {
  auto selected = selectedObjects(linkMap);
  if (!selected)
    return selected.error();
  InputStore store(options.inputBudget);
  std::vector<FileSpec> occurrences;
  for (const auto &file : sdk.before)
    occurrences.push_back(file);
  for (const auto &group : sdk.libraries)
    for (const auto &archive : group.archives)
      occurrences.push_back(archive);
  for (const auto &file : sdk.after)
    occurrences.push_back(file);
  std::map<SnapshotId, InputKind> seen;
  std::vector<ObjectSource> sources;
  Json::Array files;
  uint64_t duplicates = 0;
  for (const auto &spec : occurrences) {
    auto snapshot = store.load(spec);
    if (!snapshot)
      return snapshot.error();
    auto found = seen.find(snapshot.value());
    if (found != seen.end()) {
      if (found->second != spec.kind)
        return fail("NOVA-L-SDK-INSPECT", "one SDK file has conflicting kinds",
                    FailureClass::Request);
      ++duplicates;
      continue;
    }
    seen.emplace(snapshot.value(), spec.kind);
    const auto &file = store.get(snapshot.value()).contents;
    Json::Object row{{"path", Json(file.path.string())},
                     {"digest", Json(digestString(file.digest))},
                     {"kind", Json(spec.kind == InputKind::Object ? "object" : "archive")},
                     {"role", Json(roleName(spec.role))},
                     {"bytes", number(file.bytes.size())}};
    if (spec.kind == InputKind::Archive) {
      auto archive = readArchive(Bytes(file.bytes));
      if (!archive)
        return archive.error();
      row.emplace_back("members", number(archive.value().members.size()));
      row.emplace_back("indexed-symbols", number(archive.value().symbols.size()));
      if (archive.value().members.size() > options.maxObjects - sources.size())
        return fail("NOVA-L-RESOURCE", "SDK inventory exceeds object budget",
                    FailureClass::Resource);
      for (const auto &member : archive.value().members) {
        auto bytes = archive.value().memberData(member.ordinal);
        if (!bytes)
          return bytes.error();
        sources.push_back({snapshot.value(), member.ordinal, member.name, bytes.value()});
      }
    } else {
      if (sources.size() >= options.maxObjects)
        return fail("NOVA-L-RESOURCE", "SDK inventory exceeds object budget",
                    FailureClass::Resource);
      sources.push_back({snapshot.value(), {}, "", Bytes(file.bytes)});
    }
    files.emplace_back(std::move(row));
  }
  std::vector<Requirement> requirements(sources.size());
  auto inspected =
      TaskExecutor(options.threads).parallelFor(sources.size(), [&](size_t index) -> Result<void> {
        requirements[index] =
            inspectObject(sources[index], store.get(sources[index].snapshot).contents, sdk.target);
        return {};
      });
  if (!inspected)
    return inspected.error();
  SdkInspection result;
  result.files = seen.size();
  result.objects = sources.size();
  Json::Array objects, sectionKinds;
  Requirement totals;
  for (size_t i = 0; i < sources.size(); ++i) {
    const auto &source = sources[i];
    const auto &file = store.get(source.snapshot).contents;
    auto &requirement = requirements[i];
    auto digest = digestString(sha256(source.bytes));
    std::optional<bool> isSelected;
    if (linkMap) {
      isSelected = false;
      for (const auto &candidate : selected.value())
        if (candidate.path == file.path.string() && candidate.member == source.member) {
          if (candidate.digest != digest)
            return fail("NOVA-L-SDK-INSPECT",
                        "selected map object digest differs from SDK snapshot",
                        FailureClass::Input);
          isSelected = true;
          break;
        }
    }
    bool supported = requirement.diagnostics.empty();
    if (!supported) {
      ++result.unsupported;
      if (isSelected && *isSelected)
        ++result.selectedUnsupported;
    }
    Json::Array diagnostics;
    if (!requirement.detail.isObject())
      for (const auto &diagnostic : requirement.diagnostics)
        diagnostics.push_back(diagnosticJson(diagnostic));
    objects.emplace_back(Json::Object{{"path", Json(file.path.string())},
                                      {"member", source.member ? number(*source.member) : Json()},
                                      {"member-name", Json(source.name)},
                                      {"digest", Json(digest)},
                                      {"selected", isSelected ? Json(*isSelected) : Json()},
                                      {"supported-input", Json(supported)},
                                      {"requirements", requirement.detail},
                                      {"diagnostics", Json(std::move(diagnostics))}});
    for (auto row : requirement.relocations)
      totals.relocations[row.first] += row.second;
    for (auto row : requirement.sectionKinds)
      totals.sectionKinds[row.first] += row.second;
    totals.symbols += requirement.symbols;
    totals.undefined += requirement.undefined;
    totals.weak += requirement.weak;
    totals.common += requirement.common;
    totals.tls += requirement.tls;
    totals.ifunc += requirement.ifunc;
    totals.groups += requirement.groups;
    totals.fdes += requirement.fdes;
  }
  for (auto row : totals.sectionKinds)
    sectionKinds.emplace_back(Json::Object{{"type", number(row.first.first)},
                                           {"flags", Json(cache::unsignedHex(row.first.second))},
                                           {"count", number(row.second)}});
  result.report = Json(Json::Object{
      {"schema", number(1)},
      {"target", targetJson(sdk.target)},
      {"runtime-version", Json(sdk.runtimeVersion.text())},
      {"scope", Json("all-sdk-members")},
      {"compatibility", Json("inventory-only")},
      {"selected-map-bound", Json(bool(linkMap))},
      {"files", Json(std::move(files))},
      {"objects", Json(std::move(objects))},
      {"summary", Json(Json::Object{{"physical-files", number(result.files)},
                                    {"duplicate-occurrences", number(duplicates)},
                                    {"objects", number(result.objects)},
                                    {"unsupported-inputs", number(result.unsupported)},
                                    {"selected-objects-with-unsupported-input",
                                     number(result.selectedUnsupported)},
                                    {"input-bytes", number(store.totalBytes())},
                                    {"symbols", number(totals.symbols)},
                                    {"undefined", number(totals.undefined)},
                                    {"weak", number(totals.weak)},
                                    {"common", number(totals.common)},
                                    {"tls-symbols", number(totals.tls)},
                                    {"ifunc-symbols", number(totals.ifunc)},
                                    {"groups", number(totals.groups)},
                                    {"fdes", number(totals.fdes)},
                                    {"relocations", histogram(totals.relocations)},
                                    {"section-kinds", Json(std::move(sectionKinds))}})}});
  return result;
}
} // namespace nvld
