#include "nvld/cache/Shape.h"
#include "nvld/target/Boundaries.h"
#include <algorithm>
#include <set>
namespace nvld::cache {
namespace {
Json number(uint64_t value) { return Json(static_cast<int64_t>(value)); }
Json source(DefinitionRef ref) {
  if (!ref.object.valid())
    return Json();
  return Json(Json::Object{{"object", number(ref.object.index)}, {"symbol", number(ref.symbol)}});
}
} // namespace
std::string unsignedHex(uint64_t value) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string text = "0x" + std::string(16, '0');
  for (unsigned i = 0; i < 16; ++i) {
    text[17 - i] = digits[value & 15];
    value >>= 4;
  }
  return text;
}
Result<uint64_t> parseUnsignedHex(std::string_view text) {
  if (text.size() != 18 || text.substr(0, 2) != "0x")
    return fail("NOVA-L-CERTIFICATE", "invalid canonical u64 string");
  uint64_t value = 0;
  for (char c : text.substr(2)) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return fail("NOVA-L-CERTIFICATE", "invalid hex digit");
    value = (value << 4) | static_cast<uint64_t>(c <= '9' ? c - '0' : c - 'a' + 10);
  }
  return value;
}
Json objectKey(InputOccurrenceId occurrence, std::optional<uint32_t> member) {
  return Json(Json::Object{{"occurrence", number(occurrence.index)},
                           {"member", member ? number(*member) : Json()}});
}
Result<Digest> jsonDigest(const Json &value) {
  auto bytes = canonicalJson(value);
  if (!bytes)
    return bytes.error();
  return sha256(Bytes(bytes.value()));
}
Json symbolState(const SymbolState &state) {
  const auto &d = state.definition;
  Json::Array common;
  for (auto ref : state.commonSources)
    common.push_back(source(ref));
  return Json(Json::Object{{"kind", number(static_cast<uint64_t>(d.kind))},
                           {"source", source(d.source)},
                           {"common-size", Json(unsignedHex(d.commonSize))},
                           {"common-alignment", Json(unsignedHex(d.commonAlignment))},
                           {"definition-type", number(d.type)},
                           {"definition-visibility", number(d.visibility)},
                           {"definition-binding", number(d.binding)},
                           {"synthetic", Json(d.synthetic)},
                           {"strong-reference", Json(state.strongReference)},
                           {"weak-reference", Json(state.weakReference)},
                           {"reference-type", number(state.referenceType)},
                           {"visibility", number(state.visibility)},
                           {"generation", Json(unsignedHex(state.generation))},
                           {"common-sources", Json(std::move(common))}});
}
Result<ResolutionShape> resolutionShape(const elf::ObjectFile &object) {
  Json::Array sections, symbols, relocations, groups;
  bool controlBytes = false;
  for (const auto &relocation : object.relocations)
    controlBytes |= relocation.type == 19 || relocation.type == 20 || relocation.type == 34 ||
                    relocation.type == 35;
  std::set<std::string> unsupported;
  for (uint32_t i = 0; i < object.sections.size(); ++i) {
    const auto &s = object.sections[i];
    Json::Object row{{"index", number(i)},     {"name", Json(s.name)},
                     {"type", number(s.type)}, {"flags", Json(unsignedHex(s.flags))},
                     {"link", number(s.link)}, {"info", number(s.info)}};
    if (s.name == ".eh_frame") {
      auto bytes = object.sectionData(i);
      if (!bytes)
        return bytes.error();
      row.emplace_back("eh-bytes", Json(digestString(sha256(bytes.value()))));
    }
    if (controlBytes && s.allocated()) {
      row.emplace_back("control-size", Json(unsignedHex(s.size)));
      row.emplace_back("control-alignment", Json(unsignedHex(s.alignment)));
      auto bytes = object.sectionData(i);
      if (!bytes)
        return bytes.error();
      row.emplace_back("control-bytes", Json(digestString(sha256(bytes.value()))));
    }
    sections.emplace_back(std::move(row));
  }
  for (uint32_t i = 0; i < object.symbols.size(); ++i) {
    const auto &s = object.symbols[i];
    Json::Object row{{"index", number(i)},
                     {"name", Json(s.name)},
                     {"binding", number(s.binding)},
                     {"type", number(s.type)},
                     {"visibility", number(s.visibility)},
                     {"kind", number(static_cast<uint64_t>(s.kind))},
                     {"section", number(s.sectionIndex)}};
    if (s.kind == elf::SymbolSection::Common) {
      row.emplace_back("size", Json(unsignedHex(s.size)));
      row.emplace_back("alignment", Json(unsignedHex(s.value)));
    }
    if (controlBytes) {
      row.emplace_back("control-value", Json(unsignedHex(s.value)));
      row.emplace_back("control-symbol-size", Json(unsignedHex(s.size)));
    }
    symbols.emplace_back(std::move(row));
  }
  for (const auto &r : object.relocations) {
    Json::Object row{{"section", number(r.sourceSection)},
                     {"relocation-section", number(r.relocationSection)},
                     {"ordinal", number(r.ordinal)},
                     {"symbol", number(r.symbol)},
                     {"type", number(r.type)}};
    if (controlBytes || object.sections[r.sourceSection].name == ".eh_frame") {
      row.emplace_back("offset", Json(unsignedHex(r.offset)));
      row.emplace_back("addend", Json(unsignedHex(static_cast<uint64_t>(r.addend))));
    }
    relocations.emplace_back(std::move(row));
  }
  for (const auto &g : object.groups) {
    Json::Array members;
    for (auto member : g.members)
      members.push_back(number(member));
    groups.emplace_back(Json::Object{{"signature", Json(g.signature)},
                                     {"comdat", Json(g.comdat)},
                                     {"members", Json(std::move(members))}});
  }
  Json declarations(Json::Object{{"shape-version", Json(shapeVersion)},
                                 {"first-global", number(object.firstGlobal)},
                                 {"sections", Json(std::move(sections))},
                                 {"symbols", Json(std::move(symbols))},
                                 {"relocations", Json(std::move(relocations))},
                                 {"groups", Json(std::move(groups))}});
  auto digest = jsonDigest(declarations);
  if (!digest)
    return digest.error();
  return ResolutionShape{std::move(declarations), digest.value(),
                         std::vector<std::string>(unsupported.begin(), unsupported.end())};
}
Result<Json> resolutionEnvironment(const InputStore &store, const InputGraph &graph,
                                   const ResolutionOptions &options, const Json &semanticContext,
                                   const std::string &producerBuild) {
  Json::Array occurrences, nodes, roots, boundaries;
  for (const auto &o : graph.occurrences) {
    if (o.snapshot.index >= store.size())
      return fail("NOVA-L-CERTIFICATE", "invalid occurrence snapshot", FailureClass::Internal);
    occurrences.emplace_back(
        Json::Object{{"id", number(o.id.index)},
                     {"kind", number(static_cast<uint64_t>(o.kind))},
                     {"role", number(static_cast<uint64_t>(o.role))},
                     {"path", Json(store.get(o.snapshot).contents.path.string())}});
  }
  for (const auto &node : graph.nodes) {
    Json::Array list;
    for (auto id : node.occurrences)
      list.push_back(number(id.index));
    nodes.emplace_back(
        Json::Object{{"group", Json(node.group)}, {"occurrences", Json(std::move(list))}});
  }
  for (const auto &root : options.roots)
    roots.emplace_back(root);
  auto recipes = amd64::boundaryRecipes(options.boundaries);
  if (!recipes)
    return recipes.error();
  for (const auto &b : recipes.value())
    boundaries.emplace_back(
        Json::Object{{"name", Json(b.name)}, {"section", Json(b.section)}, {"end", Json(b.end)}});
  return Json(Json::Object{{"policy-version", Json(policyVersion)},
                           {"producer-build", Json(producerBuild)},
                           {"context", semanticContext},
                           {"input-occurrences", Json(std::move(occurrences))},
                           {"nodes", Json(std::move(nodes))},
                           {"roots", Json(std::move(roots))},
                           {"boundaries", Json(std::move(boundaries))},
                           {"allow-unresolved", Json(options.allowUnresolved)}});
}
} // namespace nvld::cache
