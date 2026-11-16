#pragma once
#include "nvld/image/AddressMap.h"
#include "nvld/image/SectionPolicy.h"
#include "nvld/nova/Validator.h"
namespace nvld {
struct ChunkTag;
using ChunkId = Id<ChunkTag>;
struct SymbolKey {
  bool global = false;
  uint32_t object = 0, symbol = 0;
  friend bool operator<(SymbolKey a, SymbolKey b) {
    if (a.global != b.global)
      return a.global < b.global;
    return a.object == b.object ? a.symbol < b.symbol : a.object < b.object;
  }
  friend bool operator==(SymbolKey a, SymbolKey b) {
    return a.global == b.global && a.object == b.object && a.symbol == b.symbol;
  }
};
struct SymbolBinding {
  SymbolKey key;
  DefinitionKind kind = DefinitionKind::None;
  std::optional<DefinitionRef> source;
  uint64_t size = 0, alignment = 1;
  uint8_t type = elf::noType, binding = elf::local, visibility = 0;
  std::string name, synthetic;
};
Result<SymbolBinding> bindSymbol(const ResolutionData &data, DefinitionRef reference);
enum class ChunkSource { Input, Generated, Zero };
struct Chunk {
  ChunkId id;
  OutputSectionId output;
  ChunkSource source = ChunkSource::Input;
  std::optional<SectionRef> input;
  uint64_t inputOffset = 0, inputSize = 0, size = 0, alignment = 1;
  uint32_t priority = 65535;
  bool orderable = false, barrier = false;
  std::vector<uint8_t> generated;
};
struct OutputSectionRecipe {
  OutputSectionId id;
  std::string name;
  uint32_t type = elf::progbits, rank = 0;
  uint64_t flags = 0, alignment = 1, entrySize = 0;
  SegmentClass segment = SegmentClass::ReadOnly;
  std::vector<ChunkId> chunks;
};
struct ResourceSlot {
  SymbolKey symbol;
  amd64::SlotKind kind;
  uint64_t offset = 0;
};
struct IfuncResource {
  SymbolKey symbol;
  uint64_t stubOffset = 0, slotOffset = 0, relaOffset = 0;
};
struct EhPiece {
  ObjectId object;
  uint32_t frame = 0, record = 0;
  ChunkId chunk;
  std::optional<ChunkId> cie;
};
struct ResourcePlan {
  nova::ValidatedProgram program;
  std::vector<Chunk> chunks;
  std::vector<OutputSectionRecipe> sections;
  std::vector<ResourceSlot> slots;
  std::vector<IfuncResource> ifuncs;
  std::vector<EhPiece> eh;
  std::map<SymbolKey, ChunkId> common;
  std::map<SectionRef, std::vector<ChunkId>> inputs;
  std::optional<OutputSectionId> got, iplt, igot, relaIplt, ehFrame, ehHeader;
  std::vector<Diagnostic> warnings;
  explicit ResourcePlan(nova::ValidatedProgram value) : program(std::move(value)) {}
  const ResolutionData &resolution() const { return program.resolution(); }
  const OutputSectionRecipe &section(OutputSectionId id) const { return sections.at(id.index); }
  const Chunk &chunk(ChunkId id) const { return chunks.at(id.index); }
};
Result<ResourcePlan> planResources(nova::ValidatedProgram program, const TargetDescriptor &target);
Result<Bytes> chunkBytes(const ResourcePlan &plan, const Chunk &chunk);
} // namespace nvld
