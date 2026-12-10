#include "nvld/cache/Replay.h"
#include "nvld/input/Preparation.h"
#include "nvld/target/Boundaries.h"
#include <algorithm>
namespace nvld::cache {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-CERTIFICATE", message, FailureClass::Input, Phase::Resolve);
}
bool equal(const Json &a, const Json &b) {
  auto result = equalJson(a, b, certificateCodecLimits());
  return result && result.value();
}
Result<std::string> keyString(const Json &key) {
  auto parsed = decodeObjectKey(key);
  if (!parsed)
    return parsed.error();
  return canonicalJson(key);
}
struct Prepared {
  PersistentObject key;
  std::shared_ptr<const elf::ObjectFile> object;
  std::string memberName, digest;
};
class DecisionSink : public SymbolObserver {
public:
  std::optional<DecisionKind> decision;
  void readSymbol(std::string_view, const SymbolState &) override {}
  void decided(std::string_view, const SymbolDecision &event, const SymbolState &) override {
    decision = event.kind;
  }
};
class Validator {
  const Certificate &certificate_;
  const InputStore &store_;
  const InputGraph &graph_;
  const ResolutionOptions &options_;
  const Json &environment_;
  const std::string &build_;
  PreparedInputs *preparation_;
  ReplayAttempt report_;
  std::map<uint32_t, ArchiveIndex> archives_;
  std::map<std::string, Prepared> prepared_;
  std::vector<ReplayAdmission> admissions_;
  std::vector<ObjectKey> owners_;
  std::map<std::string, uint32_t> ownerIndices_;
  std::map<std::string, Definition> synthetics_;
  std::map<std::string, GroupOwner> groups_;
  NamePool names_;
  DecisionSink sink_;
  SymbolTable symbols_{names_, &sink_};
  Result<const ArchiveIndex *> archive(uint32_t occurrence) {
    if (occurrence >= graph_.occurrences.size() ||
        graph_.occurrences[occurrence].kind != InputKind::Archive)
      return bad("archive occurrence changed");
    if (preparation_)
      return preparation_->archive({occurrence});
    auto found = archives_.find(occurrence);
    if (found != archives_.end())
      return &found->second;
    auto index =
        readArchive(Bytes(store_.get(graph_.occurrences[occurrence].snapshot).contents.bytes));
    if (!index)
      return index.error();
    return &archives_.emplace(occurrence, std::move(index.value())).first->second;
  }
  Result<void> header(const Json &payload) {
    auto environment = jsonDigest(environment_);
    if (!environment)
      return environment.error();
    auto build = jsonString(payload, "producer-build"),
         key = jsonString(payload, "environment-key");
    if (!build || !key || build.value() != build_ ||
        key.value() != digestString(environment.value()))
      return bad("environment-changed");
    auto context = environment_.get("context");
    auto target = jsonDigest(context ? *context : Json());
    if (!target)
      return target.error();
    if (!equal(*payload.get("target-key"), Json(digestString(target.value()))))
      return bad("target-changed");
    auto occurrences = environment_.get("input-occurrences");
    if (!occurrences || !equal(*occurrences, *payload.get("input-occurrences")))
      return bad("occurrences-changed");

    // Full resolution parses every archive directory even when no symbol is pending.
    for (const auto &occurrence : graph_.occurrences)
      if (occurrence.kind == InputKind::Archive) {
        auto index = archive(occurrence.id.index);
        if (!index)
          return index.error();
      }
    auto recipes = amd64::boundaryRecipes(options_.boundaries);
    if (!recipes)
      return recipes.error();
    for (const auto &recipe : recipes.value()) {
      Definition definition;
      definition.kind = DefinitionKind::Synthetic;
      definition.visibility = 2;
      definition.synthetic = recipe.section + (recipe.end ? ":end" : ":start");
      if (recipe.section == "@tls")
        definition.type = elf::tlsType;
      synthetics_.emplace(recipe.name, std::move(definition));
    }
    return {};
  }
  Result<void> shapes(const Json &payload) {
    for (const auto &row : payload.get("object-shapes")->array()) {
      if (options_.cancellation && options_.cancellation->cancelled())
        return fail("NOVA-L-CANCELLED", "certificate validation cancelled", FailureClass::Resource,
                    Phase::Resolve);
      auto key = decodeObjectKey(*row.get("object-key"));
      if (!key)
        return key.error();
      if (key.value().occurrence.index >= graph_.occurrences.size())
        return bad("shape occurrence missing");
      const auto &occurrence = graph_.occurrences[key.value().occurrence.index];
      if ((occurrence.kind == InputKind::Archive) != bool(key.value().member))
        return bad("shape object kind changed");
      Bytes bytes(store_.get(occurrence.snapshot).contents.bytes);
      std::string memberName;
      if (key.value().member) {
        auto index = archive(occurrence.id.index);
        if (!index)
          return index.error();
        if (*key.value().member >= index.value()->members.size())
          return bad("shape member missing");
        memberName = index.value()->members[*key.value().member].name;
        auto data = index.value()->memberData(*key.value().member);
        if (!data)
          return data.error();
        bytes = data.value();
      }
      if (memberName != row.get("member-name")->string())
        return bad("member-identity-changed");
      std::shared_ptr<const elf::ObjectFile> object;
      if (preparation_) {
        auto prepared = preparation_->object(occurrence.id, key.value().member);
        if (!prepared)
          return prepared.error();
        object = std::move(prepared.value());
      } else {
        auto parsed = elf::readObject(bytes);
        if (!parsed)
          return parsed.error();
        object = std::make_shared<const elf::ObjectFile>(std::move(parsed.value()));
      }
      auto shape = resolutionShape(*object);
      if (!shape)
        return shape.error();
      if (!shape.value().unsupported.empty())
        return bad("not-applicable:" + shape.value().unsupported[0]);
      auto digest = digestString(shape.value().digest);
      if (digest != row.get("shape-digest")->string())
        return bad("object-shape-changed");
      auto encoded = keyString(*row.get("object-key"));
      if (!encoded)
        return encoded.error();
      prepared_.emplace(encoded.value(), Prepared{key.value(), std::move(object),
                                                  std::move(memberName), std::move(digest)});
      ++report_.shapeObjects;
    }
    for (const auto &row : payload.get("admitted-order")->array()) {
      auto key = decodeObjectKey(*row.get("object-key"));
      if (!key)
        return key.error();
      auto encoded = keyString(*row.get("object-key"));
      if (!encoded)
        return encoded.error();
      auto found = prepared_.find(encoded.value());
      if (found == prepared_.end() || found->second.memberName != row.get("member-name")->string())
        return bad("admission has no matching shape");
      admissions_.push_back({key.value().occurrence, key.value().member, found->second.memberName,
                             row.get("trigger")->string()});
    }
    return {};
  }
  Result<void> read(const Json &row) {
    const auto &key = *row.get("stable-key"), &observed = *row.get("observed");
    const auto &kind = row.get("read-kind")->string();
    ++report_.checkedReads;
    if (kind == "symbol-state") {
      if (!key.isString())
        return bad("invalid symbol read key");
      auto id = symbols_.intern(key.string());
      if (!id)
        return id.error();
      if (!equal(certificateSymbolState(symbols_.get(id.value()), owners_), observed))
        return bad("symbol-read-changed:" + key.string());
    } else if (kind == "object-shape") {
      auto encoded = keyString(key);
      if (!encoded)
        return encoded.error();
      auto found = prepared_.find(encoded.value());
      if (found == prepared_.end() || !observed.isString() ||
          found->second.digest != observed.string())
        return bad("prepared-read-changed");
    } else if (kind == "archive-candidates") {
      auto occurrence = jsonInteger(key, "occurrence");
      auto name = jsonString(key, "symbol");
      if (!occurrence || occurrence.value() < 0 || occurrence.value() >= UINT32_MAX || !name ||
          !observed.isArray())
        return bad("invalid archive query");
      auto index = archive(static_cast<uint32_t>(occurrence.value()));
      if (!index)
        return index.error();
      Json::Array candidates;
      for (auto member : index.value()->candidates(name.value()))
        candidates.emplace_back(static_cast<int64_t>(member));
      if (!equal(Json(std::move(candidates)), observed))
        return bad("archive-candidates-changed:" + name.value());
    } else if (kind == "group-owner") {
      if (!key.isString())
        return bad("invalid group read key");
      Json current;
      auto found = groups_.find(key.string());
      if (found != groups_.end()) {
        const auto &owner = owners_.at(found->second.object.index);
        current = Json(Json::Object{{"owner", objectKey(owner.occurrence, owner.member)},
                                    {"group", Json(static_cast<int64_t>(found->second.group))}});
      }
      if (!equal(current, observed))
        return bad("group-owner-changed:" + key.string());
    } else
      return bad("unsupported read kind");
    return {};
  }
  Result<void> admit(const Json &key, const Json &value) {
    auto encoded = keyString(key);
    if (!encoded)
      return encoded.error();
    auto found = prepared_.find(encoded.value());
    if (found == prepared_.end() || owners_.size() >= admissions_.size() ||
        ownerIndices_.count(encoded.value()))
      return bad("invalid admission event");
    const auto &admission = admissions_[owners_.size()];
    if (!equal(key, objectKey(admission.occurrence, admission.member)))
      return bad("admission event order differs from log");
    const auto &object = *found->second.object;
    if (!value.isArray() || value.array().size() != object.sections.size())
      return bad("invalid retained-section vector");
    auto kept = previewSections(object, groups_);
    for (size_t i = 0; i < kept.size(); ++i)
      if (!value.array()[i].isBool() || value.array()[i].boolean() != kept[i])
        return bad("retained-section choice changed");
    if (admission.member) {
      auto trigger = symbols_.find(admission.trigger);
      if (!trigger || !candidateQualifies(object, kept, symbols_.get(*trigger), admission.trigger))
        return bad("recorded member no longer provides its trigger");
    } else if (!admission.trigger.empty())
      return bad("explicit object has an archive trigger");
    auto index = checkedIndex(owners_.size());
    if (!index)
      return index.error();
    ownerIndices_[encoded.value()] = index.value();
    owners_.push_back({admission.occurrence, admission.member, admission.memberName});
    for (uint32_t i = 0; i < object.groups.size(); ++i)
      if (object.groups[i].comdat)
        groups_.emplace(object.groups[i].signature, GroupOwner{{index.value()}, i});
    for (const auto &symbol : object.symbols)
      if (symbol.binding != elf::local && !symbol.name.empty()) {
        auto id = symbols_.intern(symbol.name);
        if (!id)
          return id.error();
      }
    return {};
  }
  Result<void> symbol(const Json &key, const Json &value) {
    if (!key.isString() || !value.isObject())
      return bad("invalid symbol write");
    auto decision = jsonInteger(value, "decision");
    auto incoming = value.get("incoming"), after = value.get("state");
    if (!decision || decision.value() < 0 || decision.value() > 3 || !incoming || !after ||
        !after->isObject())
      return bad("invalid symbol write fields");
    auto id = symbols_.intern(key.string());
    if (!id)
      return id.error();
    sink_.decision.reset();
    if (decision.value() == static_cast<int64_t>(DecisionKind::Reference)) {
      auto strong = after->get("strong-reference"), weak = after->get("weak-reference");
      auto type = jsonInteger(*after, "reference-type"),
           visibility = jsonInteger(*after, "visibility");
      if (!incoming->isNull() || !strong || !weak || !strong->isBool() || !weak->isBool() ||
          !type || type.value() < 0 || type.value() > 255 || !visibility ||
          visibility.value() < 0 || visibility.value() > 3)
        return bad("invalid reference write");
      const auto &before = symbols_.get(id.value());
      bool strongReference = strong->boolean();
      if (!before.weakReference && weak->boolean())
        strongReference = false;
      auto changed =
          symbols_.reference(id.value(), strongReference, static_cast<uint8_t>(type.value()),
                             static_cast<uint8_t>(visibility.value()));
      if (!changed)
        return changed.error();
    } else {
      Definition definition;
      if (incoming->isNull()) {
        auto found = synthetics_.find(key.string());
        if (found == synthetics_.end())
          return bad("unknown synthetic write");
        definition = found->second;
      } else {
        auto owner = incoming->get("owner");
        auto index = jsonInteger(*incoming, "symbol");
        if (!owner || !index || index.value() < 0)
          return bad("invalid incoming definition");
        auto encoded = keyString(*owner);
        if (!encoded)
          return encoded.error();
        auto current = prepared_.find(encoded.value());
        auto admitted = ownerIndices_.find(encoded.value());
        if (current == prepared_.end() || admitted == ownerIndices_.end() ||
            static_cast<uint64_t>(index.value()) >= current->second.object->symbols.size())
          return bad("definition source is not admitted");
        const auto &symbol = current->second.object->symbols[static_cast<size_t>(index.value())];
        if (symbol.name != key.string() || symbol.binding == elf::local)
          return bad("definition identity changed");
        definition =
            fromElfSymbol(symbol, {{admitted->second}, static_cast<uint32_t>(index.value())});
      }
      auto changed = symbols_.define(id.value(), std::move(definition));
      if (!changed)
        return changed.error();
    }
    if (!sink_.decision || static_cast<int64_t>(*sink_.decision) != decision.value() ||
        !equal(certificateSymbolState(symbols_.get(id.value()), owners_), *after))
      return bad("recorded symbol transition is not valid");
    return {};
  }
  Result<void> events(const Json &payload) {
    size_t count = payload.get("reads")->array().size() + payload.get("decisions")->array().size();
    std::vector<std::pair<const Json *, bool>> events(count);
    for (auto key : {"reads", "decisions"})
      for (const auto &row : payload.get(key)->array()) {
        auto event = jsonInteger(row, "event-key");
        if (!event || event.value() < 0 || static_cast<uint64_t>(event.value()) >= count)
          return bad("event index exceeds timeline");
        events[static_cast<size_t>(event.value())] = {&row, std::string_view(key) == "reads"};
      }
    for (size_t i = 0; i < events.size(); ++i) {
      if (options_.cancellation && options_.cancellation->cancelled())
        return fail("NOVA-L-CANCELLED", "certificate validation cancelled", FailureClass::Resource,
                    Phase::Resolve);
      auto event = events[i];
      if (!event.first)
        return bad("event missing from timeline");
      Result<void> done;
      if (event.second)
        done = read(*event.first);
      else {
        const auto &kind = event.first->get("write-kind")->string();
        done = kind == "admit"
                   ? admit(*event.first->get("stable-key"), *event.first->get("value"))
                   : symbol(*event.first->get("stable-key"), *event.first->get("value"));
      }
      if (!done)
        return bad("event " + std::to_string(i) + ": " + done.error().diagnostics[0].message);
    }
    if (owners_.size() != admissions_.size())
      return bad("admission timeline is incomplete");
    Json::Array bindings;
    std::vector<SymbolId> ids;
    for (uint32_t i = 0; i < symbols_.all().size(); ++i)
      ids.push_back({i});
    std::sort(ids.begin(), ids.end(),
              [&](auto a, auto b) { return symbols_.name(a) < symbols_.name(b); });
    for (auto id : ids)
      bindings.emplace_back(
          Json::Object{{"name", Json(std::string(symbols_.name(id)))},
                       {"state", certificateSymbolState(symbols_.get(id), owners_)}});
    if (!equal(Json(std::move(bindings)), *payload.get("final-bindings")))
      return bad("final binding witness differs from validated state");
    Json::Array groups;
    for (const auto &entry : groups_) {
      const auto &owner = owners_[entry.second.object.index];
      groups.emplace_back(Json::Object{{"signature", Json(entry.first)},
                                       {"owner", objectKey(owner.occurrence, owner.member)},
                                       {"group", Json(static_cast<int64_t>(entry.second.group))}});
    }
    if (!equal(Json(std::move(groups)), *payload.get("group-owners")))
      return bad("group owner witness differs from validated state");
    return {};
  }

public:
  Validator(const Certificate &certificate, const InputStore &store, const InputGraph &graph,
            const ResolutionOptions &options, const Json &environment, const std::string &build,
            PreparedInputs *prepared)
      : certificate_(certificate), store_(store), graph_(graph), options_(options),
        environment_(environment), build_(build), preparation_(prepared) {}
  ReplayAttempt run() {
    auto fail = [&](const Failure &failure) {
      report_.reason =
          failure.diagnostics.empty() ? "invalid-certificate" : failure.diagnostics[0].message;
      return std::move(report_);
    };
    // Validate in-memory structure directly; framing/UTF-8/canonical bytes were
    // checked by the loader. Public hand-built payloads still get every schema check.
    auto checked = validateCertificate(certificate_);
    if (!checked)
      return fail(checked.error());
    const auto &payload = certificate_.payload;
    auto done = header(payload);
    if (!done)
      return fail(done.error());
    done = shapes(payload);
    if (!done)
      return fail(done.error());
    done = events(payload);
    if (!done)
      return fail(done.error());
    auto replay = detail::replayInputs(store_, graph_, options_, admissions_, preparation_);
    if (!replay)
      return fail(replay.error());
    if (!equal(finalBindings(*replay.value().data), *payload.get("final-bindings")))
      return fail(bad("rebuilt bindings differ from validated witness"));
    if (!equal(groupOwners(*replay.value().data), *payload.get("group-owners")))
      return fail(bad("rebuilt group owners differ from witness"));
    for (const auto &admission : admissions_)
      if (admission.member)
        ++report_.skippedSelections;
    report_.link = std::move(replay.value());
    report_.reason = "hit";
    return std::move(report_);
  }
};
} // namespace
ReplayAttempt validateAndReplay(const Certificate &certificate, const InputStore &store,
                                const InputGraph &graph, const ResolutionOptions &options,
                                const Json &environment, const std::string &producerBuild,
                                PreparedInputs *prepared) {
  return Validator(certificate, store, graph, options, environment, producerBuild, prepared).run();
}
ReplayAttempt replayFast(const Json &summary, const InputStore &store, const InputGraph &graph,
                         const ResolutionOptions &options, const Json &environment,
                         const std::string &producerBuild, PreparedInputs *prepared) {
  ReplayAttempt report;
  report.reason = "fast-miss";
  auto schema = jsonInteger(summary, "schema"), policy = jsonInteger(summary, "policy-version");
  auto build = jsonString(summary, "producer-build"), target = jsonString(summary, "target-key"),
       key = jsonString(summary, "environment-key");
  auto rows = summary.get("admitted-order");
  auto finalDigest = jsonString(summary, "final-digest"), groupDigest = jsonString(summary, "group-digest");
  auto occurrences = summary.get("input-occurrences");
  if (!schema || schema.value() != 1 || !policy || policy.value() <= 0 || !build ||
      build.value() != producerBuild || !target || !key || !rows || !rows->isArray() ||
      !finalDigest || !groupDigest || !occurrences || !occurrences->isArray())
    return report;
  auto environmentDigest = jsonDigest(environment);
  auto context = environment.get("context");
  auto targetDigest = jsonDigest(context ? *context : Json());
  if (!environmentDigest || !targetDigest || key.value() != digestString(environmentDigest.value()) ||
      target.value() != digestString(targetDigest.value())) {
    return report;
  }
  auto expected = environment.get("input-occurrences");
  if (!expected || !equalJson(*expected, *occurrences, certificateCodecLimits())) {
    return report;
  }

  std::vector<ReplayAdmission> admissions;
  admissions.reserve(rows->array().size());
  for (const auto &row : rows->array()) {
    const auto *object = row.get("object-key");
    auto memberName = jsonString(row, "member-name");
    auto trigger = jsonString(row, "trigger");
    if (!object || !memberName || !trigger)
      return report;
    auto decoded = decodeObjectKey(*object);
    if (!decoded)
      return report;
    admissions.push_back({decoded.value().occurrence, decoded.value().member, memberName.value(),
                          trigger.value()});
  }

  auto replay = detail::replayInputs(store, graph, options, admissions, prepared);
  if (!replay) {
    report.reason = "fast-invalid";
    return report;
  }
  auto final = jsonDigest(finalBindings(*replay.value().data));
  auto groups = jsonDigest(groupOwners(*replay.value().data));
  if (!final || !groups || digestString(final.value()) != finalDigest.value() ||
      digestString(groups.value()) != groupDigest.value()) {
    report.reason = "fast-invalid";
    return report;
  }
  for (const auto &admission : admissions)
    if (admission.member)
      ++report.skippedSelections;
  report.link = std::move(replay.value());
  report.reason = "fast-hit";
  return report;
}
} // namespace nvld::cache
