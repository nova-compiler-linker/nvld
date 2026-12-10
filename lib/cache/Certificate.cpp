#include "nvld/cache/Certificate.h"
#include "nvld/input/Preparation.h"
#include <algorithm>
#include <cstdlib>
namespace nvld::cache {
namespace {
Json number(uint64_t value) { return Json(static_cast<int64_t>(value)); }
Failure bad(const std::string &message) {
  return fail("NOVA-L-CERTIFICATE", message, FailureClass::Input, Phase::Resolve);
}
Result<const Json::Array *> array(const Json &value, std::string_view key) {
  auto item = value.get(key);
  if (!item || !item->isArray())
    return bad("missing certificate array " + std::string(key));
  return &item->array();
}
Json stableSource(DefinitionRef ref, const std::vector<ObjectKey> &owners) {
  if (!ref.object.valid())
    return Json();
  if (ref.object.index >= owners.size())
    return Json(Json::Object{{"invalid-owner", number(ref.object.index)}});
  const auto &key = owners[ref.object.index];
  return Json(Json::Object{{"owner", objectKey(key.occurrence, key.member)},
                           {"symbol", number(ref.symbol)}});
}
Json stateWithOwners(const SymbolState &state, const std::vector<ObjectKey> &owners) {
  auto json = symbolState(state);
  Json::Object fields = json.object();
  Json::Array common;
  for (auto ref : state.commonSources)
    common.push_back(stableSource(ref, owners));
  for (auto &field : fields) {
    if (field.first == "source")
      field.second = stableSource(state.definition.source, owners);
    if (field.first == "common-sources")
      field.second = Json(common);
  }
  return Json(std::move(fields));
}
bool same(const Json &a, const Json &b) {
  auto result = equalJson(a, b, certificateCodecLimits());
  return result && result.value();
}
} // namespace
Json certificateSymbolState(const SymbolState &state, const std::vector<ObjectKey> &owners) {
  return stateWithOwners(state, owners);
}
Result<PersistentObject> decodeObjectKey(const Json &value) {
  auto fields = rejectUnknownKeys(value, {"occurrence", "member"});
  if (!fields)
    return bad("invalid persistent object key");
  auto occurrence = jsonInteger(value, "occurrence");
  auto member = value.get("member");
  if (!occurrence || occurrence.value() < 0 || occurrence.value() >= UINT32_MAX || !member)
    return bad("invalid persistent occurrence");
  PersistentObject result{{static_cast<uint32_t>(occurrence.value())}, {}};
  if (!member->isNull()) {
    if (!member->isInteger() || member->integer() < 0 || member->integer() >= UINT32_MAX)
      return bad("invalid persistent member");
    result.member = static_cast<uint32_t>(member->integer());
  }
  return result;
}
CertificateRecorder::CertificateRecorder(const InputStore &store, const InputGraph &graph,
                                         Json environment, std::string build,
                                         PreparedInputs *prepared)
    : store_(store), graph_(graph), environment_(std::move(environment)), build_(std::move(build)),
      preparation_(prepared) {
  const char *lean = std::getenv("NVLD_CERT_LEAN");
  lean_ = lean && std::string_view(lean) == "1";
}
void CertificateRecorder::read(std::string kind, Json key, Json value) {
  if (lean_)
    return;
  if (reads_.size() + decisions_.size() >= 4000000) {
    unsupported_ = "event-budget";
    return;
  }
  reads_.emplace_back(Json::Object{{"event-key", number(event_++)},
                                   {"read-kind", Json(std::move(kind))},
                                   {"stable-key", std::move(key)},
                                   {"observed", std::move(value)}});
}
void CertificateRecorder::write(std::string kind, Json key, Json value) {
  if (reads_.size() + decisions_.size() >= 4000000) {
    unsupported_ = "event-budget";
    return;
  }
  decisions_.emplace_back(Json::Object{{"event-key", number(event_++)},
                                       {"write-kind", Json(std::move(kind))},
                                       {"stable-key", std::move(key)},
                                       {"value", std::move(value)}});
}
void CertificateRecorder::readSymbol(std::string_view name, const SymbolState &state) {
  read("symbol-state", Json(std::string(name)), certificateSymbolState(state, owners_));
}
void CertificateRecorder::decided(std::string_view name, const SymbolDecision &decision,
                                  const SymbolState &state) {
  write("symbol", Json(std::string(name)),
        Json(Json::Object{{"decision", number(static_cast<uint64_t>(decision.kind))},
                          {"incoming", stableSource(decision.source, owners_)},
                          {"state", certificateSymbolState(state, owners_)}}));
}
void CertificateRecorder::prepared(InputOccurrenceId occurrence, std::optional<uint32_t> member,
                                   const elf::ObjectFile &object) {
  if (occurrence.index >= graph_.occurrences.size()) {
    failure_ = bad("prepared occurrence is outside input graph");
    return;
  }
  auto key = objectKey(occurrence, member);
  auto encoded = canonicalJson(key);
  if (!encoded) {
    failure_ = encoded.error();
    return;
  }
  auto old = prepared_.find(encoded.value());
  if (old != prepared_.end()) {
    read("object-shape", std::move(key), Json(digestString(old->second)));
    return;
  }
  auto shape = resolutionShape(object);
  if (!shape) {
    failure_ = shape.error();
    return;
  }
  if (!shape.value().unsupported.empty() && unsupported_.empty())
    unsupported_ = shape.value().unsupported[0];
  prepared_.emplace(encoded.value(), shape.value().digest);
  {
    std::string memberName;
    if (member) {
      const ArchiveIndex *index = nullptr;
      if (preparation_) {
        auto prepared = preparation_->archive(occurrence);
        if (!prepared) {
          failure_ = prepared.error();
          return;
        }
        index = prepared.value();
      } else {
        auto snapshot = graph_.occurrences[occurrence.index].snapshot;
        auto found = archives_.find(snapshot);
        if (found == archives_.end()) {
          auto archive = readArchive(Bytes(store_.get(snapshot).contents.bytes));
          if (!archive) {
            failure_ = archive.error();
            return;
          }
          found = archives_.emplace(snapshot, std::move(archive.value())).first;
        }
        index = &found->second;
      }
      if (*member >= index->members.size()) {
        failure_ = bad("prepared member identity missing");
        return;
      }
      memberName = index->members[*member].name;
    }
    shapes_.emplace_back(Json::Object{{"object-key", key},
                                      {"member-name", Json(std::move(memberName))},
                                      {"shape-version", Json(shapeVersion)},
                                      {"shape-digest", Json(digestString(shape.value().digest))},
                                      {"declarations", std::move(shape.value().declarations)}});
  }
  read("object-shape", std::move(key), Json(digestString(shape.value().digest)));
}
void CertificateRecorder::archiveQuery(InputOccurrenceId occurrence, std::string_view name,
                                       const std::vector<uint32_t> &members) {
  Json::Array observed;
  for (auto member : members)
    observed.push_back(number(member));
  read("archive-candidates",
       Json(Json::Object{{"occurrence", number(occurrence.index)},
                         {"symbol", Json(std::string(name))}}),
       Json(std::move(observed)));
}
void CertificateRecorder::groupQuery(std::string_view name,
                                     const std::optional<GroupOwner> &owner) {

  Json observed;
  if (owner && owner->object.index < owners_.size())
    observed = Json(Json::Object{{"owner", objectKey(owners_[owner->object.index].occurrence,
                                                     owners_[owner->object.index].member)},
                                 {"group", number(owner->group)}});
  read("group-owner", Json(std::string(name)), std::move(observed));
}
void CertificateRecorder::admitted(const ResolvedObject &object) {
  if (object.id.index != owners_.size()) {
    failure_ = bad("admitted order is inconsistent");
    return;
  }
  owners_.push_back(object.key);
  Json::Array kept;
  for (bool value : object.keptSections)
    kept.emplace_back(value);
  write("admit", objectKey(object.key.occurrence, object.key.member), Json(std::move(kept)));
}
Json groupOwners(const ResolutionData &data) {
  Json::Array groups;
  for (const auto &entry : data.groups) {
    const auto &object = data.objects[entry.second.object.index];
    groups.emplace_back(Json::Object{{"signature", Json(entry.first)},
                                     {"owner", objectKey(object.key.occurrence, object.key.member)},
                                     {"group", number(entry.second.group)}});
  }
  return Json(std::move(groups));
}
Json finalBindings(const ResolutionData &data) {
  std::vector<ObjectKey> owners;
  for (const auto &object : data.objects)
    owners.push_back(object.key);
  std::vector<SymbolId> symbols;
  for (uint32_t i = 0; i < data.symbols.all().size(); ++i)
    symbols.push_back({i});
  std::sort(symbols.begin(), symbols.end(),
            [&](auto a, auto b) { return data.symbols.name(a) < data.symbols.name(b); });
  Json::Array result;
  for (auto id : symbols)
    result.emplace_back(
        Json::Object{{"name", Json(std::string(data.symbols.name(id)))},
                     {"state", certificateSymbolState(data.symbols.get(id), owners)}});
  return Json(std::move(result));
}
Result<Certificate> CertificateRecorder::finish(const ResolvedLink &link) {
  if (failure_)
    return *failure_;
  if (!unsupported_.empty())
    return fail("NOVA-L-CACHE-NOT-APPLICABLE", unsupported_, FailureClass::Input, Phase::Resolve);
  Json::Array admitted, origins;
  for (const auto &object : link.data->objects) {
    std::string trigger;
    const auto &reason = link.data->reasons.get(object.reason);
    if (reason.parent.valid())
      trigger = link.data->reasons.get(reason.parent).symbol;
    admitted.emplace_back(
        Json::Object{{"object-key", objectKey(object.key.occurrence, object.key.member)},
                     {"member-name", Json(object.key.memberName)},
                     {"trigger", Json(std::move(trigger))}});
    for (uint32_t i = 0; i < object.activeRelocations.size(); ++i)
      if (object.activeRelocations[i]) {
        const auto &r = object.object->relocations[i];
        origins.emplace_back(
            Json::Object{{"object-key", objectKey(object.key.occurrence, object.key.member)},
                         {"section", number(r.sourceSection)},
                         {"relocation", number(r.ordinal)}});
      }
  }
  auto environment = jsonDigest(environment_);
  if (!environment)
    return environment.error();
  auto context = environment_.get("context");
  auto target = jsonDigest(context ? *context : Json());
  if (!target)
    return target.error();
  auto occurrences = environment_.get("input-occurrences");
  return Certificate{Json(Json::Object{
      {"schema", number(1)},
      {"producer-build", Json(build_)},
      {"policy-version", Json(policyVersion)},
      {"target-key", Json(digestString(target.value()))},
      {"environment-key", Json(digestString(environment.value()))},
      {"coverage",
       Json(Json::Array{Json("ordinary-archive"), Json("weak"), Json("common"), Json("comdat"),
                        Json("archive-group"), Json("tls-normalization"), Json("link-order")})},
      {"input-occurrences", occurrences ? *occurrences : Json(Json::Array{})},
      {"object-shapes", Json(std::move(shapes_))},
      {"reads", Json(std::move(reads_))},
      {"decisions", Json(std::move(decisions_))},
      {"admitted-order", Json(std::move(admitted))},
      {"group-owners", groupOwners(*link.data)},
      {"final-bindings", finalBindings(*link.data)},
      {"reference-origins", Json(std::move(origins))},
      {"diagnostic-events", Json(Json::Array{})}})};
}
Result<std::vector<uint8_t>> encodeCertificate(const Certificate &certificate) {
  return encodeFrame("NVRCERT1", certificate.payload, certificateCodecLimits());
}
Result<Certificate> decodeCertificate(Bytes bytes) {
  auto decoded = decodeFrame(bytes, "NVRCERT1", certificateCodecLimits());
  if (!decoded)
    return decoded.error();
  Certificate result{std::move(decoded.value())};
  auto valid = validateCertificate(result);
  if (!valid)
    return valid.error();
  return result;
}
Result<void> validateCertificate(const Certificate &certificate) {
  auto size = jsonEncodedSize(certificate.payload, certificateCodecLimits());
  if (!size)
    return size.error();
  const auto &value = certificate.payload;
  auto fields =
      rejectUnknownKeys(value, {"schema", "producer-build", "policy-version", "target-key",
                                "environment-key", "coverage", "input-occurrences", "object-shapes",
                                "reads", "decisions", "admitted-order", "group-owners",
                                "final-bindings", "reference-origins", "diagnostic-events"});
  if (!fields)
    return bad("unknown certificate field");
  auto schema = jsonInteger(value, "schema"), policy = jsonInteger(value, "policy-version");
  auto build = jsonString(value, "producer-build"), target = jsonString(value, "target-key"),
       environment = jsonString(value, "environment-key");
  if (!schema || schema.value() != 1 || !policy || policy.value() != policyVersion || !build ||
      build.value().empty() || !target || !parseDigest(target.value()) || !environment ||
      !parseDigest(environment.value()))
    return bad("invalid certificate header");
  for (auto key :
       {"coverage", "input-occurrences", "object-shapes", "reads", "decisions", "admitted-order",
        "group-owners", "final-bindings", "reference-origins", "diagnostic-events"}) {
    auto rows = array(value, key);
    if (!rows || rows.value()->size() > 4000000)
      return bad("invalid or excessive certificate table");
  }
  auto coverage = value.get("coverage");
  if (!same(*coverage, Json(Json::Array{Json("ordinary-archive"), Json("weak"), Json("common"),
                                        Json("comdat"), Json("archive-group"),
                                        Json("tls-normalization"), Json("link-order")})))
    return bad("unsupported certificate coverage");
  if (!value.get("diagnostic-events")->array().empty())
    return bad("unsupported certificate group or diagnostic events");
  std::set<std::string> shapeKeys;
  for (const auto &shape : value.get("object-shapes")->array()) {
    fields = rejectUnknownKeys(
        shape, {"object-key", "member-name", "shape-version", "shape-digest", "declarations"});
    if (!fields)
      return bad("invalid shape record");
    auto key = shape.get("object-key"), declarations = shape.get("declarations");
    auto version = jsonInteger(shape, "shape-version");
    auto digest = jsonString(shape, "shape-digest"), name = jsonString(shape, "member-name");
    if (!key || !decodeObjectKey(*key) || !declarations || !version ||
        version.value() != shapeVersion || !digest || !name)
      return bad("incomplete shape record");
    auto actual = jsonDigest(*declarations);
    if (!actual || digestString(actual.value()) != digest.value())
      return bad("shape digest does not match declarations");
    auto encoded = canonicalJson(*key);
    if (!encoded || !shapeKeys.insert(encoded.value()).second)
      return bad("duplicate object shape");
  }
  std::set<uint64_t> events;
  for (auto key : {"reads", "decisions"})
    for (const auto &row : value.get(key)->array()) {
      bool read = std::string_view(key) == "reads";
      fields = read ? rejectUnknownKeys(row, {"event-key", "read-kind", "stable-key", "observed"})
                    : rejectUnknownKeys(row, {"event-key", "write-kind", "stable-key", "value"});
      auto event = jsonInteger(row, "event-key");
      auto kind = jsonString(row, read ? "read-kind" : "write-kind");
      if (!fields || !event || event.value() < 0 ||
          !events.insert(static_cast<uint64_t>(event.value())).second || !kind ||
          !row.get("stable-key") || !row.get(read ? "observed" : "value"))
        return bad("invalid certificate event");
      if (read && kind.value() != "symbol-state" && kind.value() != "archive-candidates" &&
          kind.value() != "object-shape" && kind.value() != "group-owner")
        return bad("uncovered read kind");
      if (!read && kind.value() != "symbol" && kind.value() != "admit")
        return bad("unsupported write kind");
    }
  uint64_t next = 0;
  for (auto event : events)
    if (event != next++)
      return bad("event timeline has gaps");
  std::set<std::string> admitted;
  for (const auto &row : value.get("admitted-order")->array()) {
    fields = rejectUnknownKeys(row, {"object-key", "member-name", "trigger"});
    auto key = row.get("object-key");
    auto name = jsonString(row, "member-name"), trigger = jsonString(row, "trigger");
    if (!fields || !key || !decodeObjectKey(*key) || !name || !trigger)
      return bad("invalid admitted record");
    auto encoded = canonicalJson(*key);
    if (!encoded || !admitted.insert(encoded.value()).second || !shapeKeys.count(encoded.value()))
      return bad("admitted object is duplicate or has no shape");
  }
  for (const auto &row : value.get("final-bindings")->array())
    if (!jsonString(row, "name") || !row.get("state"))
      return bad("invalid final binding");
  return {};
}
} // namespace nvld::cache
