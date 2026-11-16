#include "nvld/resolve/Resolution.h"
#include "nvld/target/Boundaries.h"
#include <queue>
#include <set>
namespace nvld {
namespace {
using PhysicalKey = std::pair<uint32_t, uint64_t>;
class Engine {
  const InputStore &store_;
  const InputGraph &graph_;
  ResolutionOptions options_;
  ResolutionObserver *observer_;
  std::unique_ptr<ResolutionData> data_;
  std::map<uint32_t, ArchiveIndex> archives_;
  std::map<PhysicalKey, std::shared_ptr<const elf::ObjectFile>> prepared_;
  std::map<PhysicalKey, ObjectId> admitted_;
  Result<const ArchiveIndex *> archive(const InputOccurrence &occurrence) {
    auto found = archives_.find(occurrence.snapshot.index);
    if (found != archives_.end())
      return &found->second;
    const auto &snapshot = store_.get(occurrence.snapshot).contents;
    auto index = readArchive(Bytes(snapshot.bytes));
    if (!index)
      return withObject(index.error(), occurrence);
    auto inserted = archives_.emplace(occurrence.snapshot.index, std::move(index.value()));
    return &inserted.first->second;
  }
  Failure withObject(Failure error, const InputOccurrence &occurrence,
                     std::optional<uint32_t> member = {}) const {
    for (auto &d : error.diagnostics) {
      d.origin.path = store_.get(occurrence.snapshot).contents.path.string();
      if (member)
        d.origin.path += "(member " + std::to_string(*member) + ")";
      d.phase = Phase::Resolve;
    }
    return error;
  }
  Result<std::pair<PhysicalKey, std::shared_ptr<const elf::ObjectFile>>>
  prepare(const InputOccurrence &occurrence, std::optional<uint32_t> member) {
    PhysicalKey key{occurrence.snapshot.index, 0};
    Bytes bytes(store_.get(occurrence.snapshot).contents.bytes);
    if (member) {
      auto a = archive(occurrence);
      if (!a)
        return a.error();
      if (*member >= a.value()->members.size())
        return fail("NOVA-L-INTERNAL", "member index out of range", FailureClass::Internal);
      key.second = a.value()->members[*member].headerOffset + 1;
      auto view = a.value()->memberData(*member);
      if (!view)
        return view.error();
      bytes = view.value();
    }
    auto found = prepared_.find(key);
    if (found != prepared_.end()) {
      if (observer_)
        observer_->prepared(occurrence.id, member, *found->second);
      return std::make_pair(key, found->second);
    }
    auto parsed = elf::readObject(bytes);
    if (!parsed)
      return withObject(parsed.error(), occurrence, member);
    auto object = std::make_shared<const elf::ObjectFile>(std::move(parsed.value()));
    prepared_[key] = object;
    if (observer_)
      observer_->prepared(occurrence.id, member, *object);
    return std::make_pair(key, std::move(object));
  }
  std::vector<bool> preview(const elf::ObjectFile &object) {
    std::vector<bool> kept(object.sections.size(), true);
    if (!kept.empty())
      kept[0] = false;
    for (size_t i = 1; i < object.sections.size(); ++i)
      if (object.sections[i].flags & elf::exclude)
        kept[i] = false;
    std::set<std::string> local;
    for (const auto &group : object.groups) {
      if (!group.comdat)
        continue;
      auto old = data_->groups.find(group.signature);
      std::optional<GroupOwner> owner;
      if (old != data_->groups.end())
        owner = old->second;
      if (observer_)
        observer_->groupQuery(group.signature, owner);
      if (owner || !local.insert(group.signature).second)
        for (auto i : group.members)
          kept[i] = false;
    }
    // Associated metadata follows a discarded target before demand discovery.
    bool changed;
    do {
      changed = false;
      for (size_t i = 1; i < object.sections.size(); ++i) {
        const auto &section = object.sections[i];
        if (kept[i] && (section.flags & elf::linkOrder) && section.link < kept.size() &&
            !kept[section.link]) {
          kept[i] = false;
          changed = true;
        }
      }
    } while (changed);
    return kept;
  }
  bool definitionKept(const elf::ObjectFile &object, const elf::Symbol &symbol,
                      const std::vector<bool> &kept) const {
    if (!symbol.defined() || symbol.binding == elf::local || symbol.name.empty())
      return false;
    return symbol.kind != elf::SymbolSection::Regular ||
           (kept[symbol.sectionIndex] && object.sections[symbol.sectionIndex].allocated());
  }
  bool qualifies(const elf::ObjectFile &object, const std::vector<bool> &kept,
                 SymbolId trigger) const {
    const auto &state = data_->symbols.read(trigger);
    if (!state.unresolvedStrong() && state.definition.kind != DefinitionKind::Common)
      return false;
    auto name = data_->symbols.name(trigger);
    for (const auto &s : object.symbols) {
      if (s.name != name || !definitionKept(object, s, kept))
        continue;
      if (state.unresolvedStrong())
        return true;
      if (s.binding != elf::global || s.kind != elf::SymbolSection::Regular)
        continue;
      const auto &section = object.sections[s.sectionIndex];
      bool tls = state.definition.type == elf::tlsType;
      if (section.executable() || section.isTls() != tls)
        continue;
      if (s.type == elf::noType || s.type == elf::object || (tls && s.type == elf::tlsType))
        return true;
    }
    return false;
  }
  Result<ResolvedObject> planActivation(const InputOccurrence &occurrence,
                                        std::optional<uint32_t> member,
                                        std::shared_ptr<const elf::ObjectFile> object,
                                        std::vector<bool> kept, ReasonId parent) {
    ResolvedObject out;
    auto id = checkedIndex(data_->objects.size());
    if (!id)
      return id.error();
    out.id = {id.value()};
    out.key = {occurrence.id, member, {}};
    out.snapshot = occurrence.snapshot;
    out.role = occurrence.role;
    out.object = std::move(object);
    out.keptSections = std::move(kept);
    if (member) {
      auto a = archive(occurrence);
      if (!a)
        return a.error();
      out.key.memberName = a.value()->members[*member].name;
    }
    const auto &obj = *out.object;
    out.globalSymbols.resize(obj.symbols.size());
    out.activeRelocations.resize(obj.relocations.size(), false);
    for (uint32_t i = 1; i < obj.sections.size(); ++i)
      if (out.keptSections[i] && obj.sections[i].name == ".eh_frame") {
        auto eh = decodeEhFrame(obj, i);
        if (!eh)
          return withObject(eh.error(), occurrence, member);
        out.eh.push_back(std::move(eh.value()));
      }
    auto tls = amd64::planTlsTransforms(obj, out.keptSections);
    if (!tls)
      return withObject(tls.error(), occurrence, member);
    out.tls = std::move(tls.value());
    for (size_t i = 0; i < obj.relocations.size(); ++i) {
      const auto &r = obj.relocations[i];
      if (r.type == 0 || !out.keptSections[r.sourceSection] ||
          !obj.sections[r.sourceSection].allocated() || out.tls.consumed[i])
        continue;
      out.activeRelocations[i] = true;
    }
    for (const auto &t : out.tls.transforms)
      out.activeRelocations[t.primaryRelocation] = true;
    for (const auto &eh : out.eh) {
      auto live = liveEhRecords(eh, out.keptSections);
      if (!live)
        return live.error();
      for (size_t i = 0; i < obj.relocations.size(); ++i)
        if (obj.relocations[i].sourceSection == eh.section && eh.relocationRecord[i] &&
            !live.value()[*eh.relocationRecord[i]])
          out.activeRelocations[i] = false;
    }
    Reason reason;
    reason.kind = member ? ReasonKind::ArchiveMember : ReasonKind::Input;
    reason.parent = parent;
    reason.object = out.id;
    reason.detail = store_.get(occurrence.snapshot).contents.path.string();
    if (member)
      reason.detail += "(" + out.key.memberName + ")";
    auto rid = data_->reasons.append(std::move(reason));
    if (!rid)
      return rid.error();
    out.reason = rid.value();
    return out;
  }
  Result<void> activate(const InputOccurrence &occurrence, std::optional<uint32_t> member,
                        PhysicalKey key, std::shared_ptr<const elf::ObjectFile> object,
                        std::vector<bool> kept, ReasonId reason) {
    if (admitted_.count(key)) {
      if (!member)
        return fail("NOVA-L-LINK-REQUEST", "duplicate explicit object occurrence",
                    FailureClass::Request, Phase::Resolve);
      return {};
    }
    auto planned = planActivation(occurrence, member, std::move(object), std::move(kept), reason);
    if (!planned)
      return planned.error();
    data_->objects.push_back(std::move(planned.value()));
    auto &out = data_->objects.back();
    const auto &obj = *out.object;
    admitted_[key] = out.id;
    for (uint32_t i = 0; i < obj.groups.size(); ++i) {
      const auto &g = obj.groups[i];
      if (g.comdat)
        data_->groups.emplace(g.signature, GroupOwner{out.id, i});
    }
    if (observer_)
      observer_->admitted(out);
    for (uint32_t i = 0; i < obj.symbols.size(); ++i) {
      const auto &s = obj.symbols[i];
      if (s.binding == elf::local || s.name.empty())
        continue;
      auto id = data_->symbols.intern(s.name);
      if (!id)
        return id.error();
      out.globalSymbols[i] = id.value();
    }
    for (uint32_t i = 0; i < obj.symbols.size(); ++i) {
      const auto &s = obj.symbols[i];
      if (!definitionKept(obj, s, out.keptSections))
        continue;
      auto result =
          data_->symbols.define(*out.globalSymbols[i], fromElfSymbol(s, {out.id, i}), out.reason);
      if (!result)
        return withObject(result.error(), occurrence, member);
    }
    for (size_t i = 0; i < obj.relocations.size(); ++i) {
      if (!out.activeRelocations[i])
        continue;
      const auto &r = obj.relocations[i];
      const auto &s = obj.symbols[r.symbol];
      if (s.binding == elf::local) {
        if (s.kind == elf::SymbolSection::Regular && !out.keptSections[s.sectionIndex])
          return withObject(fail("NOVA-L-DISCARDED",
                                 "retained section refers to discarded local definition",
                                 FailureClass::Input, Phase::Resolve),
                            occurrence, member);
        if (!s.defined() && r.symbol != 0)
          return withObject(fail("NOVA-L-UNDEFINED", "undefined local symbol", FailureClass::Input,
                                 Phase::Resolve),
                            occurrence, member);
        continue;
      }
      if (!out.globalSymbols[r.symbol])
        return withObject(fail("NOVA-L-SYMBOL", "active global reference lacks a name",
                               FailureClass::Input, Phase::Resolve),
                          occurrence, member);
      Reason ref;
      ref.kind = ReasonKind::Reference;
      ref.parent = out.reason;
      ref.object = out.id;
      ref.section = r.sourceSection;
      ref.offset = r.offset;
      ref.symbol = s.name;
      auto rid = data_->reasons.append(std::move(ref));
      if (!rid)
        return rid.error();
      auto result = data_->symbols.reference(*out.globalSymbols[r.symbol], s.binding != elf::weak,
                                             s.type, s.visibility, rid.value());
      if (!result)
        return withObject(result.error(), occurrence, member);
    }
    return {};
  }
  Result<void> visitArchive(const InputOccurrence &occurrence) {
    auto parsed = archive(occurrence);
    if (!parsed)
      return parsed.error();
    const auto &index = *parsed.value();
    std::priority_queue<uint32_t, std::vector<uint32_t>, std::greater<uint32_t>> queue;
    std::set<uint32_t> queued;
    std::map<uint32_t, std::set<uint32_t>> triggers;
    std::map<uint32_t, uint64_t> queried;
    auto update = [&]() {
      for (uint32_t i = 0; i < data_->symbols.all().size(); ++i) {
        SymbolId id{i};
        const auto &state = data_->symbols.read(id);
        if (!state.unresolvedStrong() && state.definition.kind != DefinitionKind::Common)
          continue;
        auto old = queried.find(i);
        if (old != queried.end() && old->second == state.generation)
          continue;
        queried[i] = state.generation;
        const auto &members = index.candidates(data_->symbols.name(id));
        if (observer_)
          observer_->archiveQuery(occurrence.id, data_->symbols.name(id), members);
        for (auto m : members) {
          PhysicalKey key{occurrence.snapshot.index, index.members[m].headerOffset + 1};
          if (admitted_.count(key))
            continue;
          triggers[m].insert(i);
          if (queued.insert(m).second)
            queue.push(m);
        }
      }
    };
    update();
    while (!queue.empty()) {
      auto member = queue.top();
      queue.pop();
      queued.erase(member);
      bool needed = false;
      for (auto i : triggers[member]) {
        const auto &s = data_->symbols.read(SymbolId{i});
        if (s.unresolvedStrong() || s.definition.kind == DefinitionKind::Common) {
          needed = true;
          break;
        }
      }
      if (!needed)
        continue;
      auto prepared = prepare(occurrence, member);
      if (!prepared)
        return prepared.error();
      if (admitted_.count(prepared.value().first))
        continue;
      auto kept = preview(*prepared.value().second);
      std::optional<SymbolId> trigger;
      for (auto i : triggers[member])
        if (qualifies(*prepared.value().second, kept, SymbolId{i})) {
          trigger = SymbolId{i};
          break;
        }
      if (!trigger)
        continue;
      const auto &state = data_->symbols.read(*trigger);
      Reason query;
      query.kind = ReasonKind::ArchiveQuery;
      query.parent = state.firstStrong;
      if (!query.parent.valid() && state.definition.source.object.valid())
        query.parent = data_->objects[state.definition.source.object.index].reason;
      query.symbol = std::string(data_->symbols.name(*trigger));
      query.detail = store_.get(occurrence.snapshot).contents.path.string();
      auto rid = data_->reasons.append(std::move(query));
      if (!rid)
        return rid.error();
      auto result = activate(occurrence, member, prepared.value().first, prepared.value().second,
                             std::move(kept), rid.value());
      if (!result)
        return result.error();
      update();
    }
    return {};
  }

public:
  Engine(const InputStore &store, const InputGraph &graph, ResolutionOptions options,
         ResolutionObserver *observer)
      : store_(store), graph_(graph), options_(std::move(options)), observer_(observer),
        data_(std::make_unique<ResolutionData>(observer)) {}
  Result<void> initialize() {
    for (size_t i = 0; i < graph_.occurrences.size(); ++i) {
      const auto &o = graph_.occurrences[i];
      if (o.id.index != i || o.snapshot.index >= store_.size())
        return fail("NOVA-L-INTERNAL", "invalid input graph identity", FailureClass::Internal);
    }

    auto boundaries = amd64::boundaryRecipes(options_.boundaries);
    if (!boundaries)
      return boundaries.error();
    for (const auto &boundary : boundaries.value()) {
      auto id = data_->symbols.intern(boundary.name);
      if (!id)
        return id.error();
      Definition d;
      d.kind = DefinitionKind::Synthetic;
      d.visibility = 2;
      if (boundary.section == "@tls")
        d.type = elf::tlsType;
      d.synthetic = boundary.section + (boundary.end ? ":end" : ":start");
      auto status = data_->symbols.define(id.value(), std::move(d));
      if (!status)
        return status.error();
    }
    for (const auto &name : options_.roots) {
      auto id = data_->symbols.intern(name);
      if (!id)
        return id.error();
      Reason root;
      root.kind = ReasonKind::Root;
      root.symbol = name;
      auto rid = data_->reasons.append(root);
      if (!rid)
        return rid.error();
      auto r = data_->symbols.reference(id.value(), true, elf::noType, 0, rid.value());
      if (!r)
        return r.error();
    }
    return {};
  }
  Result<ResolvedLink> run() {
    auto initialized = initialize();
    if (!initialized)
      return initialized.error();
    for (const auto &node : graph_.nodes) {
      if (node.group) {
        for (;;) {
          size_t before = data_->objects.size();
          for (auto id : node.occurrences) {
            if (id.index >= graph_.occurrences.size())
              return fail("NOVA-L-INTERNAL", "input graph index out of range",
                          FailureClass::Internal);
            const auto &occurrence = graph_.occurrences[id.index];
            if (occurrence.kind != InputKind::Archive)
              return fail("NOVA-L-INTERNAL", "non-archive in group", FailureClass::Internal);
            auto r = visitArchive(occurrence);
            if (!r)
              return r.error();
          }
          if (before == data_->objects.size())
            break;
        }
      } else {
        if (node.occurrences.size() != 1)
          return fail("NOVA-L-INTERNAL", "ordinary input node must have one occurrence",
                      FailureClass::Internal);
        auto id = node.occurrences[0];
        if (id.index >= graph_.occurrences.size())
          return fail("NOVA-L-INTERNAL", "input occurrence out of range", FailureClass::Internal);
        const auto &occurrence = graph_.occurrences[id.index];
        if (occurrence.kind == InputKind::Archive) {
          auto r = visitArchive(occurrence);
          if (!r)
            return r.error();
        } else {
          auto prepared = prepare(occurrence, {});
          if (!prepared)
            return prepared.error();
          auto r = activate(occurrence, {}, prepared.value().first, prepared.value().second,
                            preview(*prepared.value().second), {});
          if (!r)
            return r.error();
        }
      }
    }
    return finish();
  }
  Result<ResolvedLink> finish() {
    if (!options_.allowUnresolved)
      for (uint32_t i = 0; i < data_->symbols.all().size(); ++i)
        if (data_->symbols.read(SymbolId{i}).unresolvedStrong()) {
          auto failure = fail("NOVA-L-UNDEFINED",
                              "undefined symbol: " + std::string(data_->symbols.name(SymbolId{i})),
                              FailureClass::Input, Phase::Resolve);
          failure.diagnostics[0].origin.symbol = std::string(data_->symbols.name(SymbolId{i}));
          const auto &state = data_->symbols.read(SymbolId{i});
          if (state.firstStrong.valid()) {
            const auto &reason = data_->reasons.get(state.firstStrong);
            if (reason.object.valid()) {
              const auto &object = data_->objects[reason.object.index];
              failure.diagnostics[0].origin.path =
                  store_.get(object.snapshot).contents.path.string();
              failure.diagnostics[0].origin.section = reason.section;
              failure.diagnostics[0].origin.offset = reason.offset;
            }
          }
          return failure;
        }
    data_->symbols.detachObserver();
    return ResolvedLink{std::move(data_)};
  }
  Result<ResolvedLink> replay(const std::vector<ReplayAdmission> &admissions) {
    auto initialized = initialize();
    if (!initialized)
      return initialized.error();
    std::set<uint32_t> explicitObjects;
    std::optional<uint32_t> previous;
    for (const auto &item : admissions) {
      if (item.occurrence.index >= graph_.occurrences.size() ||
          (previous && item.occurrence.index < *previous))
        return fail("NOVA-L-CACHE-REPLAY", "invalid recorded input order");
      previous = item.occurrence.index;
      const auto &occurrence = graph_.occurrences[item.occurrence.index];
      if ((occurrence.kind == InputKind::Archive) != bool(item.member))
        return fail("NOVA-L-CACHE-REPLAY", "recorded object kind mismatch");
      if (!item.member && !explicitObjects.insert(item.occurrence.index).second)
        return fail("NOVA-L-CACHE-REPLAY", "duplicate explicit admission");
      auto prepared = prepare(occurrence, item.member);
      if (!prepared)
        return prepared.error();
      ReasonId parent;
      if (item.member) {
        auto index = archive(occurrence);
        if (!index)
          return index.error();
        if (index.value()->members[*item.member].name != item.memberName)
          return fail("NOVA-L-CACHE-REPLAY", "recorded member identity changed");
        auto trigger = data_->symbols.find(item.trigger);
        if (!trigger || !data_->symbols.get(*trigger).unresolvedStrong())
          return fail("NOVA-L-CACHE-REPLAY", "recorded trigger is no longer unresolved");
        Reason query;
        query.kind = ReasonKind::ArchiveQuery;
        query.parent = data_->symbols.get(*trigger).firstStrong;
        query.symbol = item.trigger;
        query.detail = store_.get(occurrence.snapshot).contents.path.string();
        auto reason = data_->reasons.append(std::move(query));
        if (!reason)
          return reason.error();
        parent = reason.value();
      }
      size_t before = data_->objects.size();
      auto activated = activate(occurrence, item.member, prepared.value().first,
                                prepared.value().second, preview(*prepared.value().second), parent);
      if (!activated)
        return activated.error();
      if (data_->objects.size() != before + 1)
        return fail("NOVA-L-CACHE-REPLAY", "physical member admitted more than once");
    }
    for (const auto &occurrence : graph_.occurrences)
      if (occurrence.kind == InputKind::Object && !explicitObjects.count(occurrence.id.index))
        return fail("NOVA-L-CACHE-REPLAY", "explicit input omitted from certificate");
    return finish();
  }
};
} // namespace
Result<ResolvedLink> detail::replayInputs(const InputStore &store, const InputGraph &graph,
                                          const ResolutionOptions &options,
                                          const std::vector<ReplayAdmission> &admissions) {
  return Engine(store, graph, options, nullptr).replay(admissions);
}
Result<ResolvedLink> resolveInputs(const InputStore &store, const InputGraph &graph,
                                   const ResolutionOptions &options, ResolutionObserver *observer) {
  return Engine(store, graph, options, observer).run();
}
} // namespace nvld
