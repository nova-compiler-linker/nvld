#include "nvld/image/Resources.h"
#include "nvld/support/Checked.h"
#include <algorithm>
#include <functional>
#include <set>
namespace nvld {
Result<SymbolBinding> bindSymbol(const ResolutionData &data, DefinitionRef ref) {
  if (ref.object.index >= data.objects.size() ||
      ref.symbol >= data.objects[ref.object.index].object->symbols.size())
    return fail("NOVA-L-SYMBOL-REF", "invalid symbol reference", FailureClass::Internal,
                Phase::Resources);
  const auto &object = data.objects[ref.object.index];
  const auto &symbol = object.object->symbols[ref.symbol];
  SymbolBinding result;
  result.name = symbol.name;
  result.type = symbol.type;
  result.size = symbol.size;
  result.binding = symbol.binding;
  result.visibility = symbol.visibility;
  if (symbol.binding == elf::local) {
    result.key = {false, ref.object.index, ref.symbol};
    result.kind = symbol.kind == elf::SymbolSection::Undefined ? DefinitionKind::None
                  : symbol.kind == elf::SymbolSection::Common  ? DefinitionKind::Common
                                                               : DefinitionKind::Strong;
    if (result.kind != DefinitionKind::None)
      result.source = ref;
    result.alignment = symbol.kind == elf::SymbolSection::Common ? symbol.value : 1;
  } else {
    if (!object.globalSymbols[ref.symbol])
      return fail("NOVA-L-SYMBOL-REF", "inactive global symbol has no binding", FailureClass::Input,
                  Phase::Resources);
    auto id = *object.globalSymbols[ref.symbol];
    const auto &state = data.symbols.get(id);
    const auto &definition = state.definition;
    result.key = {true, 0, id.index};
    result.kind = definition.kind;
    result.visibility = state.visibility;
    if (definition.kind != DefinitionKind::None) {
      result.type = definition.type;
      result.binding = definition.binding;
      if (definition.kind == DefinitionKind::Common) {
        result.size = definition.commonSize;
        result.alignment = definition.commonAlignment;
        result.source = definition.source;
      } else if (definition.kind == DefinitionKind::Synthetic)
        result.synthetic = definition.synthetic;
      else {
        result.source = definition.source;
        result.size = data.objects[definition.source.object.index]
                          .object->symbols[definition.source.symbol]
                          .size;
      }
    }
  }
  return result;
}
namespace {
Failure resourceError(const std::string &message) {
  return fail("NOVA-L-RESOURCES", message, FailureClass::Input, Phase::Resources);
}
class Planner {
  ResourcePlan plan_;
  const TargetDescriptor &target_;
  NoteMerger notes_;
  std::map<std::tuple<std::string, uint32_t, uint64_t, uint64_t>, OutputSectionId> outputs_;
  std::map<std::pair<SymbolKey, amd64::SlotKind>, uint32_t> slots_;
  std::map<SymbolKey, uint32_t> ifuncs_;
  std::map<SectionRef, SectionPolicy> policies_;
  Result<OutputSectionId> output(const SectionPolicy &policy, uint64_t alignment) {
    auto key = std::make_tuple(policy.name, policy.type, policy.flags, policy.entrySize);
    auto found = outputs_.find(key);
    if (found != outputs_.end()) {
      auto &section = plan_.sections[found->second.index];
      if (section.segment != policy.segment || section.rank != policy.rank)
        return resourceError("inconsistent output section classification");
      section.alignment = std::max(section.alignment, alignment);
      return found->second;
    }
    auto index = checkedIndex(plan_.sections.size());
    if (!index)
      return index.error();
    OutputSectionId id{index.value()};
    plan_.sections.push_back({id,
                              policy.name,
                              policy.type,
                              policy.rank,
                              policy.flags,
                              alignment,
                              policy.entrySize,
                              policy.segment,
                              {}});
    outputs_.emplace(std::move(key), id);
    return id;
  }
  Result<ChunkId> addChunk(OutputSectionId outputId, Chunk chunk) {
    auto index = checkedIndex(plan_.chunks.size());
    if (!index)
      return index.error();
    chunk.id = {index.value()};
    chunk.output = outputId;
    plan_.sections[outputId.index].chunks.push_back(chunk.id);
    plan_.sections[outputId.index].alignment =
        std::max(plan_.sections[outputId.index].alignment, chunk.alignment);
    if (chunk.input)
      plan_.inputs[*chunk.input].push_back(chunk.id);
    plan_.chunks.push_back(std::move(chunk));
    return ChunkId{index.value()};
  }
  Result<OutputSectionId> generated(std::string name, uint32_t type, uint64_t flags,
                                    uint64_t alignment, SegmentClass segment, uint32_t rank,
                                    std::vector<uint8_t> bytes, uint64_t entrySize = 0) {
    SectionPolicy policy;
    policy.name = std::move(name);
    policy.type = type;
    policy.flags = flags;
    policy.rank = rank;
    policy.segment = segment;
    policy.entrySize = entrySize;
    auto id = output(policy, alignment);
    if (!id)
      return id.error();
    Chunk chunk;
    chunk.source = ChunkSource::Generated;
    chunk.size = bytes.size();
    chunk.generated = std::move(bytes);
    chunk.alignment = alignment;
    chunk.barrier = true;
    auto added = addChunk(id.value(), std::move(chunk));
    if (!added)
      return added.error();
    return id;
  }
  Result<void> ordinary() {
    for (const auto &resolved : plan_.resolution().objects) {
      const auto &object = *resolved.object;
      for (uint32_t i = 1; i < object.sections.size(); ++i) {
        if (!resolved.keptSections[i])
          continue;
        const auto &s = object.sections[i];
        auto policy = classifySection(s);
        if (!policy)
          return policy.error().withOrigin({resolved.key.memberName, {}, i, {}});
        policies_.emplace(SectionRef{resolved.id, i}, policy.value());
        auto action = policy.value().action;
        if (action == SectionAction::Discard || action == SectionAction::EhFrame)
          continue;
        if (action == SectionAction::Notes || action == SectionAction::Properties) {
          auto bytes = object.sectionData(i);
          if (!bytes)
            return bytes.error();
          auto merged = notes_.add(bytes.value(), action == SectionAction::Properties);
          if (!merged)
            return merged.error();
          continue;
        }
        if (action == SectionAction::Warning) {
          auto name = s.name.substr(13);
          auto symbol = plan_.resolution().symbols.find(name);
          if (symbol && (plan_.resolution().symbols.get(*symbol).strongReference ||
                         plan_.resolution().symbols.get(*symbol).weakReference)) {
            auto bytes = object.sectionData(i);
            if (!bytes)
              return bytes.error();
            std::string message(reinterpret_cast<const char *>(bytes.value().data()),
                                bytes.value().size());
            if (!message.empty() && message.back() == '\0')
              message.pop_back();
            Diagnostic d;
            d.code = "NOVA-L-INPUT-WARNING";
            d.message = std::move(message);
            d.severity = Severity::Warning;
            d.phase = Phase::Resources;
            d.origin = {resolved.key.memberName, {}, i, name};
            plan_.warnings.push_back(std::move(d));
          }
          continue;
        }
        if ((s.flags & elf::merge) && (s.flags & elf::strings) && s.size) {
          auto bytes = object.sectionData(i);
          if (!bytes)
            return bytes.error();
          bool zero = true;
          for (uint64_t j = s.size - s.entrySize; j < s.size; ++j)
            zero &= bytes.value().data()[j] == 0;
          if (!zero)
            return resourceError("merge string section lacks final terminator");
        }
        auto id = output(policy.value(), s.alignment);
        if (!id)
          return id.error();
        Chunk chunk;
        chunk.input = SectionRef{resolved.id, i};
        chunk.size = s.size;
        chunk.inputSize = s.size;
        chunk.alignment = s.alignment;
        chunk.priority = policy.value().priority;
        chunk.source = s.type == elf::nobits ? ChunkSource::Zero : ChunkSource::Input;
        chunk.orderable = policy.value().orderable;
        chunk.barrier = s.isTls() || (s.flags & elf::linkOrder) ||
                        policy.value().segment == SegmentClass::Relro;
        auto added = addChunk(id.value(), std::move(chunk));
        if (!added)
          return added.error();
      }
    }
    return {};
  }
  Result<void> common() {
    std::set<SymbolKey> seen;
    for (const auto &resolved : plan_.resolution().objects)
      for (uint32_t i = 1; i < resolved.object->symbols.size(); ++i) {
        const auto &s = resolved.object->symbols[i];
        if (s.kind != elf::SymbolSection::Common)
          continue;
        auto binding = bindSymbol(plan_.resolution(), {resolved.id, i});
        if (!binding)
          return binding.error();
        if (binding.value().kind != DefinitionKind::Common ||
            !seen.insert(binding.value().key).second)
          continue;
        const auto &b = binding.value();
        bool tls = b.type == elf::tlsType;
        if (!isPowerOfTwo(b.alignment))
          return resourceError("COMMON alignment must be a power of two");
        SectionPolicy policy;
        policy.name = tls ? ".tbss" : ".bss";
        policy.type = elf::nobits;
        policy.flags = elf::alloc | elf::write | (tls ? elf::tls : 0);
        policy.segment = tls ? SegmentClass::TlsBss : SegmentClass::Bss;
        policy.rank = tls ? 710 : 800;
        auto id = output(policy, b.alignment);
        if (!id)
          return id.error();
        Chunk chunk;
        chunk.source = ChunkSource::Zero;
        chunk.size = b.size;
        chunk.alignment = b.alignment;
        chunk.barrier = true;
        auto added = addChunk(id.value(), std::move(chunk));
        if (!added)
          return added.error();
        plan_.common.emplace(b.key, added.value());
      }
    return {};
  }
  Result<void> eh() {
    for (const auto &resolved : plan_.resolution().objects)
      for (uint32_t f = 0; f < resolved.eh.size(); ++f) {
        const auto &frame = resolved.eh[f];
        auto live = liveEhRecords(frame, resolved.keptSections);
        if (!live)
          return live.error();
        if (frame.records.empty()) {
          SectionPolicy policy;
          policy.name = ".eh_frame";
          policy.flags = elf::alloc;
          policy.rank = 140;
          auto id = output(policy, 8);
          if (!id)
            return id.error();
          plan_.ehFrame = id.value();
          Chunk anchor;
          anchor.source = ChunkSource::Generated;
          anchor.input = SectionRef{resolved.id, frame.section};
          anchor.alignment = 4;
          anchor.barrier = true;
          auto added = addChunk(id.value(), std::move(anchor));
          if (!added)
            return added.error();
        }
        std::vector<std::optional<ChunkId>> chunks(frame.records.size());
        for (uint32_t r = 0; r < frame.records.size(); ++r) {
          if (!live.value()[r])
            continue;
          const auto &record = frame.records[r];
          SectionPolicy policy;
          policy.name = ".eh_frame";
          policy.flags = elf::alloc;
          policy.rank = 140;
          auto id = output(policy, 8);
          if (!id)
            return id.error();
          plan_.ehFrame = id.value();
          Chunk chunk;
          chunk.input = SectionRef{resolved.id, frame.section};
          chunk.inputOffset = record.offset;
          chunk.inputSize = record.size;
          chunk.alignment = 8;
          auto padded = alignUp(record.size, chunk.alignment);
          if (!padded)
            return padded.error();
          chunk.size = padded.value();
          auto data = resolved.object->sectionData(frame.section);
          if (!data)
            return data.error();
          auto bytes = data.value().slice(record.offset, record.size);
          if (!bytes)
            return bytes.error();
          chunk.source = ChunkSource::Generated;
          chunk.generated.assign(bytes.value().begin(), bytes.value().end());
          chunk.generated.resize(static_cast<size_t>(chunk.size),
                                 0); // DW_CFA_nop inside the enlarged record.
          chunk.barrier = true;
          auto added = addChunk(id.value(), std::move(chunk));
          if (!added)
            return added.error();
          chunks[r] = added.value();
          std::optional<ChunkId> cie;
          if (!record.cie) {
            if (!record.cieIndex || !chunks[*record.cieIndex])
              return resourceError("FDE CIE is not earlier in output");
            cie = chunks[*record.cieIndex];
          }
          plan_.eh.push_back({resolved.id, f, r, added.value(), cie});
        }
      }
    if (plan_.ehFrame) {
      Chunk end;
      end.source = ChunkSource::Generated;
      end.generated.resize(4);
      end.size = 4;
      end.alignment = 4;
      end.barrier = true;
      auto added = addChunk(*plan_.ehFrame, std::move(end));
      if (!added)
        return added.error();
      size_t fdes = 0;
      for (const auto &piece : plan_.eh)
        if (piece.cie)
          ++fdes;
      auto bytes = checkedMultiply(fdes, 8);
      if (!bytes)
        return bytes.error();
      auto size = checkedAdd(12, bytes.value());
      if (!size || size.value() > SIZE_MAX)
        return resourceError("EH header too large");
      auto id = generated(".eh_frame_hdr", elf::progbits, elf::alloc, 4, SegmentClass::ReadOnly,
                          130, std::vector<uint8_t>(static_cast<size_t>(size.value())));
      if (!id)
        return id.error();
      plan_.ehHeader = id.value();
    }
    return {};
  }
  Result<void> relocations() {
    bool gotBase = false;
    for (const auto &resolved : plan_.resolution().objects) {
      const auto &object = *resolved.object;
      for (uint32_t i = 0; i < object.relocations.size(); ++i) {
        if (!resolved.activeRelocations[i] || resolved.tls.consumed[i])
          continue;
        const auto &rel = object.relocations[i];
        auto rule = amd64::classify(rel.type);
        if (!rule)
          return rule.error();
        if (rule.value().transformation)
          return resourceError("unconsumed TLS transformation relocation");
        auto bound = bindSymbol(plan_.resolution(), {resolved.id, rel.symbol});
        if (!bound)
          return bound.error();
        auto typed = amd64::validateSymbol(rule.value(), bound.value().type);
        if (!typed)
          return typed.error();
        const auto &section = object.sections[rel.sourceSection];
        if (!containsRange(section.size, rel.offset, rule.value().width) ||
            section.type == elf::nobits)
          return resourceError("relocation patch exceeds input file bytes");
        if (!plan_.inputs.count({resolved.id, rel.sourceSection}))
          return resourceError("active relocation belongs to a consumed section");
        const auto &key = bound.value().key;
        if (rule.value().slot != amd64::SlotKind::None) {
          auto pair = std::make_pair(key, rule.value().slot);
          if (!slots_.count(pair)) {
            slots_[pair] = static_cast<uint32_t>(plan_.slots.size());
            plan_.slots.push_back({key, rule.value().slot, plan_.slots.size() * 8});
          }
          gotBase = true;
        }
        if (rule.value().expression == amd64::Expression::GotBasePc ||
            rule.value().expression == amd64::Expression::GotBaseRelative)
          gotBase = true;
        if (bound.value().type == elf::ifunc &&
            rule.value().expression != amd64::Expression::SymbolSize) {
          if (!ifuncs_.count(key)) {
            ifuncs_[key] = static_cast<uint32_t>(plan_.ifuncs.size());
            uint64_t index = plan_.ifuncs.size();
            plan_.ifuncs.push_back({key, index * 16, index * 8, index * 24});
          }
        }
      }
    }
    for (const auto &state : plan_.resolution().symbols.all())
      if (state.definition.kind == DefinitionKind::Synthetic &&
          state.definition.synthetic.substr(0, 5) == "@got:" &&
          (state.strongReference || state.weakReference))
        gotBase = true;
    if (gotBase) {
      auto id =
          generated(".got", elf::progbits, elf::alloc | elf::write, 8, SegmentClass::Relro, 440,
                    std::vector<uint8_t>(std::max<size_t>(8, plan_.slots.size() * 8)), 8);
      if (!id)
        return id.error();
      plan_.got = id.value();
    }
    if (!plan_.ifuncs.empty()) {
      auto id =
          generated(".iplt", elf::progbits, elf::alloc | elf::exec, 16, SegmentClass::Executable,
                    260, std::vector<uint8_t>(plan_.ifuncs.size() * 16, 0xcc), 16);
      if (!id)
        return id.error();
      plan_.iplt = id.value();
      id = generated(".igot.plt", elf::progbits, elf::alloc | elf::write, 8, SegmentClass::Relro,
                     450, std::vector<uint8_t>(plan_.ifuncs.size() * 8), 8);
      if (!id)
        return id.error();
      plan_.igot = id.value();
      id = generated(".rela.iplt", elf::rela, elf::alloc, 8, SegmentClass::ReadOnly, 160,
                     std::vector<uint8_t>(plan_.ifuncs.size() * 24), 24);
      if (!id)
        return id.error();
      plan_.relaIplt = id.value();
    }
    return {};
  }
  Result<void> linkOrder() {
    std::map<SectionRef, uint8_t> colors;
    std::function<Result<void>(SectionRef)> visit = [&](SectionRef ref) -> Result<void> {
      auto color = colors[ref];
      if (color == 2)
        return {};
      if (color == 1)
        return resourceError("cyclic SHF_LINK_ORDER association");
      colors[ref] = 1;
      const auto &object = *plan_.resolution().objects[ref.object.index].object;
      const auto &section = object.sections[ref.section];
      if (section.flags & elf::linkOrder) {
        if (!section.link || section.link >= object.sections.size() ||
            !plan_.inputs.count({ref.object, section.link}))
          return resourceError("SHF_LINK_ORDER target is missing or discarded");
        for (auto id : plan_.inputs.at({ref.object, section.link})) {
          plan_.chunks[id.index].orderable = false;
          plan_.chunks[id.index].barrier = true;
        }
        auto visited = visit({ref.object, section.link});
        if (!visited)
          return visited;
      }
      colors[ref] = 2;
      return {};
    };
    for (const auto &entry : plan_.inputs) {
      auto done = visit(entry.first);
      if (!done)
        return done;
    }
    return {};
  }

public:
  Planner(nova::ValidatedProgram program, const TargetDescriptor &target)
      : plan_(std::move(program)), target_(target) {}
  Result<ResourcePlan> run() {
    for (auto action : {&Planner::ordinary, &Planner::common, &Planner::eh, &Planner::relocations,
                        &Planner::linkOrder}) {
      auto done = (this->*action)();
      if (!done)
        return done.error();
    }
    auto ordinaryNotes = notes_.ordinary(target_.minimumOs);
    if (!ordinaryNotes)
      return ordinaryNotes.error();
    if (!ordinaryNotes.value().empty()) {
      auto id = generated(".note", elf::note, elf::alloc, 4, SegmentClass::ReadOnly, 20,
                          std::move(ordinaryNotes.value()));
      if (!id)
        return id.error();
    }
    auto propertyNotes = notes_.properties();
    if (!propertyNotes)
      return propertyNotes.error();
    if (!propertyNotes.value().empty()) {
      auto id = generated(".note.gnu.property", elf::note, elf::alloc, 8, SegmentClass::ReadOnly,
                          30, std::move(propertyNotes.value()));
      if (!id)
        return id.error();
    }
    for (auto &section : plan_.sections)
      std::stable_sort(section.chunks.begin(), section.chunks.end(), [&](ChunkId a, ChunkId b) {
        return plan_.chunk(a).priority < plan_.chunk(b).priority;
      });
    return std::move(plan_);
  }
};
} // namespace
Result<ResourcePlan> planResources(nova::ValidatedProgram program, const TargetDescriptor &target) {
  return Planner(std::move(program), target).run();
}
Result<Bytes> chunkBytes(const ResourcePlan &plan, const Chunk &chunk) {
  if (chunk.source == ChunkSource::Generated)
    return Bytes(chunk.generated);
  if (chunk.source == ChunkSource::Zero)
    return Bytes{};
  if (!chunk.input)
    return resourceError("input chunk has no source");
  const auto &object = *plan.resolution().objects.at(chunk.input->object.index).object;
  auto data = object.sectionData(chunk.input->section);
  if (!data)
    return data.error();
  return data.value().slice(chunk.inputOffset, chunk.size);
}
} // namespace nvld
