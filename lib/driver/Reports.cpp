#include "nvld/driver/Reports.h"
#include <algorithm>
#include <sys/resource.h>
namespace nvld {
namespace {
Json number(uint64_t value) {
  if (value > static_cast<uint64_t>(Json::maxInteger))
    return Json(cache::unsignedHex(value));
  return Json(static_cast<int64_t>(value));
}
Json address(uint64_t value) { return Json(cache::unsignedHex(value)); }
Json scanJson(const algorithms::ScanMetrics &scan) {
  return Json(Json::Object{{"eligible", number(scan.eligible)},
                           {"scanned", number(scan.scanned)},
                           {"fallback", number(scan.fallback)},
                           {"fallback-reason", Json(scan.fallbackReason)},
                           {"blocks", number(scan.blocks)},
                           {"scratch-bytes", number(scan.scratchBytes)},
                           {"reduce-ns", number(scan.reduceNanos)},
                           {"prefix-ns", number(scan.prefixNanos)},
                           {"fill-ns", number(scan.fillNanos)}});
}
Json costJson(const algorithms::StartupCost &cost) {
  Json::Array phases;
  for (auto pages : cost.phasePages)
    phases.emplace_back(Json::Object{{"code-pages", number(pages.first)},
                                     {"readonly-pages", number(pages.second)}});
  return Json(Json::Object{
      {"objective", Json(algorithms::decimal(cost.objective))},
      {"weighted-pages", Json(algorithms::decimal(cost.weightedPages))},
      {"weighted-excess-squared", Json(algorithms::decimal(cost.weightedExcessSquared))},
      {"growth-bytes", number(cost.growth)},
      {"phases", Json(std::move(phases))}});
}
std::string objectPath(const ResolvedObject &object, const InputStore &inputs) {
  auto path = inputs.get(object.snapshot).contents.path.string();
  if (object.key.member)
    path += "(" + object.key.memberName + ")";
  return path;
}
Json valueJson(const SymbolValue &value) {
  return Json(
      Json::Object{{"value", address(value.value)},
                   {"size", address(value.size)},
                   {"section", number(value.section)},
                   {"type", number(value.type)},
                   {"binding", number(value.binding)},
                   {"visibility", number(value.visibility)},
                   {"undefined", Json(value.undefined)},
                   {"absolute", Json(value.absolute)},
                   {"tls", Json(value.tls)},
                   {"tp-offset", value.tls ? Json(std::to_string(value.tpOffset)) : Json()}});
}
Json reasonJson(const Reason &reason, const ResolutionData &data, const InputStore &inputs) {
  Json::Object fields{{"kind", number(static_cast<uint64_t>(reason.kind))},
                      {"symbol", Json(reason.symbol)},
                      {"detail", Json(reason.detail)}};
  if (reason.parent.valid())
    fields.emplace_back("parent", number(reason.parent.index));
  if (reason.object.valid() && reason.object.index < data.objects.size()) {
    fields.emplace_back("object",
                        Json(algorithms::profileObjectKey(data.objects[reason.object.index])));
    fields.emplace_back("path", Json(objectPath(data.objects[reason.object.index], inputs)));
  }
  if (reason.section)
    fields.emplace_back("section", number(*reason.section));
  if (reason.offset)
    fields.emplace_back("offset", address(*reason.offset));
  return Json(std::move(fields));
}
} // namespace
const char *phaseName(Phase phase) {
  switch (phase) {
  case Phase::Request:
    return "request";
  case Phase::Snapshot:
    return "snapshot";
  case Phase::Prepare:
    return "prepare";
  case Phase::Resolve:
    return "resolve";
  case Phase::Abi:
    return "abi";
  case Phase::Resources:
    return "resources";
  case Phase::Order:
    return "order";
  case Phase::Layout:
    return "layout";
  case Phase::Fixup:
    return "fixup";
  case Phase::Write:
    return "write";
  case Phase::Publish:
    return "publish";
  }
  return "unknown";
}
const char *roleName(InputRole role) {
  switch (role) {
  case InputRole::Application:
    return "application";
  case InputRole::Package:
    return "package";
  case InputRole::Native:
    return "native";
  case InputRole::Crt:
    return "crt";
  }
  return "unknown";
}
TraceRecorder::Scope::Scope(TraceRecorder &trace, Phase phase)
    : trace_(&trace), phase_(phase), start_(std::chrono::steady_clock::now()) {}
TraceRecorder::Scope::~Scope() {
  auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now() - start_)
                   .count();
  try {
    trace_->timings_.push_back({phase_, static_cast<uint64_t>(nanos)});
  } catch (...) {
    trace_->complete_ = false;
  }
}
Json TraceRecorder::json() const {
  Json::Array timings;
  for (auto timing : timings_)
    timings.emplace_back(Json::Object{{"phase", Json(phaseName(timing.phase))},
                                      {"elapsed-ns", number(timing.nanos)}});
  return Json(std::move(timings));
}
uint64_t peakResidentBytes() {
  struct rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) != 0 || usage.ru_maxrss < 0)
    return 0;
#ifdef __APPLE__
  return static_cast<uint64_t>(usage.ru_maxrss);
#else
  return static_cast<uint64_t>(usage.ru_maxrss) * 1024;
#endif
}
Json targetJson(const TargetDescriptor &target) {
  Json::Array features;
  for (const auto &feature : target.cpuFeatures)
    features.emplace_back(feature);
  return Json(Json::Object{
      {"profile", Json(target.profile)},
      {"os", Json(target.os)},
      {"arch", Json(target.arch)},
      {"environment", Json(target.environment)},
      {"abi", Json(target.abi)},
      {"cpu-features", Json(std::move(features))},
      {"minimum-os", Json(target.minimumOs.text())},
      {"minimum-libc", Json(target.minimumLibc.text())},
      {"runtime", Json(Json::Object{{"family", Json(target.runtime.family)},
                                    {"minimum-version", Json(target.runtime.minimum.text())}})}});
}
Json LinkStatistics::json() const {
  Json startupJson;
  if (startup)
    startupJson = Json(Json::Object{{"evaluated", number(startup->evaluated)},
                                    {"rejected", number(startup->rejected)},
                                    {"accepted", number(startup->accepted)},
                                    {"improved", Json(startup->improved)},
                                    {"baseline", costJson(startup->baseline)},
                                    {"independent", costJson(startup->independent)},
                                    {"final", costJson(startup->final)}});
  return Json(Json::Object{
      {"inputs", Json(Json::Object{{"bytes", number(inputBytes)},
                                   {"files", number(inputFiles)},
                                   {"objects", number(objects)},
                                   {"archive-members", number(archiveMembers)},
                                   {"kept-sections", number(keptSections)}})},
      {"output", Json(Json::Object{{"bytes", number(outputBytes)},
                                   {"symbols", number(symbols)},
                                   {"patches", number(patches)}})},
      {"preparation", Json(Json::Object{{"explicit-objects", number(preparation.explicitObjects)},
                                        {"archive-indexes", number(preparation.archiveIndexes)},
                                        {"member-decodes", number(preparation.memberDecodes)},
                                        {"member-hits", number(preparation.memberHits)}})},
      {"resolution",
       Json(Json::Object{{"archive-visits", number(resolution.archiveVisits)},
                         {"archive-state-checks", number(resolution.archiveStateChecks)},
                         {"archive-queries", number(resolution.archiveQueries)},
                         {"candidate-probes", number(resolution.candidateProbes)}})},
      {"peak-rss-bytes", number(peakRssBytes)},
      {"n1", scanJson(scan)},
      {"n2", Json(Json::Object{{"status", Json(cacheStatus)},
                               {"reason", Json(cacheReason)},
                               {"checked-reads", number(cacheReads)},
                               {"shape-objects", number(cacheShapes)},
                               {"skipped-selections", number(cacheSkipped)},
                               {"certificate-bytes", number(certificateBytes)}})},
      {"n3", std::move(startupJson)}});
}
Result<Json> explainSymbol(const std::string &name, const ResourcePlan &resources,
                           const ImageLayout &layout, const InputStore &inputs) {
  const auto &data = resources.resolution();
  auto id = data.symbols.find(name);
  if (!id)
    return fail("NOVA-L-EXPLAIN", "unknown symbol: " + name, FailureClass::Request, Phase::Resolve);
  const auto &state = data.symbols.get(*id);
  SymbolValues values(resources, layout);
  auto value = values.get(SymbolKey{true, 0, id->index}, AddressUse::Resolver);
  if (!value)
    return value.error();
  Json::Object fields{{"name", Json(name)},
                      {"state", cache::symbolState(state)},
                      {"resolved", valueJson(value.value())}};
  if (state.definition.source.object.valid()) {
    const auto &owner = data.objects[state.definition.source.object.index];
    fields.emplace_back(
        "provider", Json(Json::Object{{"object", Json(algorithms::profileObjectKey(owner))},
                                      {"path", Json(objectPath(owner, inputs))},
                                      {"symbol-index", number(state.definition.source.symbol)}}));
  }
  if (value.value().type == elf::ifunc) {
    auto canonical = values.get(SymbolKey{true, 0, id->index});
    if (canonical)
      fields.emplace_back("canonical", address(canonical.value().value));
  }
  Json::Array reasons;
  ReasonId cause = state.firstStrong.valid() ? state.firstStrong : state.firstWeak;
  if (cause.valid()) {
    auto chain = data.reasons.chain(cause);
    if (!chain)
      return chain.error();
    for (auto reason : chain.value())
      reasons.push_back(reasonJson(data.reasons.get(reason), data, inputs));
  }
  fields.emplace_back("reference-chain", Json(std::move(reasons)));
  Json::Array admission;
  if (state.definition.source.object.valid()) {
    auto chain = data.reasons.chain(data.objects[state.definition.source.object.index].reason);
    if (!chain)
      return chain.error();
    for (auto reason : chain.value())
      admission.push_back(reasonJson(data.reasons.get(reason), data, inputs));
  }
  fields.emplace_back("admission-chain", Json(std::move(admission)));
  return Json(std::move(fields));
}
Result<Json> buildLinkMap(const ResourcePlan &resources, const ImageLayout &layout,
                          const ImageArtifact &artifact, const InputStore &inputs) {
  Json::Array objects, sections, segments, symbols, reasons;
  const auto &data = resources.resolution();
  for (const auto &object : data.objects) {
    Json::Array inputSections;
    for (uint32_t i = 1; i < object.object->sections.size(); ++i) {
      const auto &s = object.object->sections[i];
      Json::Array placements;
      auto found = resources.inputs.find({object.id, i});
      if (found != resources.inputs.end())
        for (auto id : found->second) {
          const auto &c = resources.chunk(id);
          const auto &p = layout.chunk(id);
          placements.emplace_back(
              Json::Object{{"chunk", number(id.index)},
                           {"input-offset", address(c.inputOffset)},
                           {"input-size", address(c.inputSize)},
                           {"output-section", number(layout.section(p.output).elfIndex)},
                           {"output-offset", address(p.offset.value)},
                           {"address", address(p.address.value)},
                           {"file-offset", p.file ? address(p.file->value) : Json()},
                           {"tls-offset", p.tls ? address(p.tls->value) : Json()},
                           {"size", address(c.size)},
                           {"orderable", Json(c.orderable)}});
        }
      inputSections.emplace_back(Json::Object{{"elf-index", number(i)},
                                              {"type", number(s.type)},
                                              {"name", Json(s.name)},
                                              {"size", address(s.size)},
                                              {"alignment", address(s.alignment)},
                                              {"flags", address(s.flags)},
                                              {"kept", Json(object.keptSections[i])},
                                              {"placements", Json(std::move(placements))}});
    }
    objects.emplace_back(
        Json::Object{{"key", Json(algorithms::profileObjectKey(object))},
                     {"path", Json(objectPath(object, inputs))},
                     {"snapshot-path", Json(inputs.get(object.snapshot).contents.path.string())},
                     {"occurrence", number(object.key.occurrence.index)},
                     {"member", object.key.member ? number(*object.key.member) : Json()},
                     {"member-name", Json(object.key.memberName)},
                     {"role", Json(roleName(object.role))},
                     {"digest", Json(digestString(sha256(object.object->bytes)))},
                     {"sections", Json(std::move(inputSections))}});
  }
  for (auto id : layout.order) {
    const auto &s = resources.section(id);
    const auto &p = layout.section(id);
    Json::Array chunks;
    auto actualChunks = s.chunks;
    std::stable_sort(actualChunks.begin(), actualChunks.end(), [&](auto a, auto b) {
      return layout.chunk(a).offset.value < layout.chunk(b).offset.value;
    });
    for (auto c : actualChunks)
      chunks.push_back(number(c.index));
    sections.emplace_back(Json::Object{{"id", number(id.index)},
                                       {"elf-index", number(p.elfIndex)},
                                       {"name", Json(s.name)},
                                       {"type", number(s.type)},
                                       {"flags", address(s.flags)},
                                       {"alignment", address(s.alignment)},
                                       {"address", address(p.address.value)},
                                       {"file-offset", address(p.file.value)},
                                       {"size", address(p.size)},
                                       {"chunks", Json(std::move(chunks))}});
  }
  for (const auto &p : layout.segments)
    segments.emplace_back(Json::Object{{"type", number(p.type)},
                                       {"flags", number(p.flags)},
                                       {"address", address(p.address)},
                                       {"file-offset", address(p.fileOffset)},
                                       {"file-size", address(p.fileSize)},
                                       {"memory-size", address(p.memorySize)},
                                       {"alignment", address(p.alignment)}});
  std::vector<std::string> names;
  for (uint32_t i = 0; i < data.symbols.all().size(); ++i) {
    const auto &state = data.symbols.get({i});
    if (state.definition.kind == DefinitionKind::Synthetic && !state.strongReference &&
        !state.weakReference)
      continue;
    names.emplace_back(data.symbols.name({i}));
  }
  std::sort(names.begin(), names.end());
  for (const auto &name : names) {
    auto symbol = explainSymbol(name, resources, layout, inputs);
    if (!symbol)
      return symbol.error();
    symbols.push_back(std::move(symbol.value()));
  }
  for (const auto &reason : data.reasons.all())
    reasons.push_back(reasonJson(reason, data, inputs));
  auto entry = SymbolValues(resources, layout).entry();
  if (!entry)
    return entry.error();
  return Json(
      Json::Object{{"schema", number(1)},
                   {"target", Json(targetTriple)},
                   {"image", Json(Json::Object{{"base", address(imageBase)},
                                               {"entry", address(entry.value().value)},
                                               {"size", address(artifact.bytes.size())},
                                               {"digest", Json(digestString(artifact.digest))}})},
                   {"objects", Json(std::move(objects))},
                   {"sections", Json(std::move(sections))},
                   {"segments", Json(std::move(segments))},
                   {"symbols", Json(std::move(symbols))},
                   {"reasons", Json(std::move(reasons))},
                   {"resources", Json(Json::Object{{"got-slots", number(resources.slots.size())},
                                                   {"ifuncs", number(resources.ifuncs.size())},
                                                   {"commons", number(resources.common.size())},
                                                   {"eh-records", number(resources.eh.size())}})}});
}
Json successResponse(const std::string &requestId, const PublishedImage &image,
                     const std::vector<Diagnostic> &diagnostics) {
  Json::Array messages;
  for (const auto &d : diagnostics)
    messages.push_back(diagnosticJson(d));
  return Json(Json::Object{
      {"schema", number(1)},
      {"request-id", Json(requestId)},
      {"status", Json("ok")},
      {"diagnostics", Json(std::move(messages))},
      {"outputs",
       Json(Json::Array{Json(Json::Object{{"path", Json(image.path.string())},
                                          {"kind", Json("executable")},
                                          {"size", number(image.size)},
                                          {"digest", Json(digestString(image.digest))}})})}});
}
Result<void> verifyAuxiliaryPaths(const std::vector<std::filesystem::path> &paths,
                                  const std::filesystem::path &primary, const InputStore &inputs) {
  for (size_t i = 0; i < paths.size(); ++i) {
    auto safe = cache::protectCachePath(paths[i], primary, inputs);
    if (!safe)
      return safe;
    for (size_t j = 0; j < i; ++j) {
      if (paths[i].lexically_normal() == paths[j].lexically_normal())
        return fail("NOVA-L-OUTPUT-ALIAS", "auxiliary outputs reuse the same path",
                    FailureClass::Request, Phase::Request);
      auto a = fileIdentity(paths[i]), b = fileIdentity(paths[j]);
      if (!a)
        return a.error();
      if (!b)
        return b.error();
      if (a.value() && b.value() && *a.value() == *b.value())
        return fail("NOVA-L-OUTPUT-ALIAS", "auxiliary outputs are hard-link aliases",
                    FailureClass::Request, Phase::Request);
    }
  }
  return {};
}
Result<PublishOutcome> saveJsonArtifact(const std::filesystem::path &path, const Json &document,
                                        const std::filesystem::path &primary,
                                        const InputStore &inputs, JsonLimits limits) {
  auto safe = verifyAuxiliaryPaths({path}, primary, inputs);
  if (!safe)
    return safe.error();
  auto bytes = canonicalJson(document, limits);
  if (!bytes)
    return bytes.error();
  bytes.value().push_back('\n');
  auto file = AtomicFile::create(path);
  if (!file)
    return file.error();
  auto done = file.value().resize(bytes.value().size());
  if (!done)
    return done.error();
  done = file.value().write(0, Bytes(bytes.value()));
  if (!done)
    return done.error();
  return file.value().publish(0644);
}
} // namespace nvld
