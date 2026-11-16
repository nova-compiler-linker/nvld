#pragma once
#include "nvld/image/EhFrame.h"
#include "nvld/input/Archive.h"
#include "nvld/input/Snapshot.h"
#include "nvld/resolve/Reason.h"
#include "nvld/resolve/Symbol.h"
#include "nvld/target/TlsTransforms.h"
#include <memory>
namespace nvld {
class PreparedInputs;
class CancellationToken;
struct ObjectKey {
  InputOccurrenceId occurrence;
  std::optional<uint32_t> member;
  std::string memberName;
};
struct ResolvedObject {
  ObjectId id;
  ObjectKey key;
  SnapshotId snapshot;
  InputRole role;
  std::shared_ptr<const elf::ObjectFile> object;
  std::vector<bool> keptSections, activeRelocations;
  std::vector<std::optional<SymbolId>> globalSymbols;
  std::vector<EhFrame> eh;
  amd64::TlsNormalization tls;
  ReasonId reason;
};
struct GroupOwner {
  ObjectId object;
  uint32_t group = 0;
};
class ResolutionObserver : public SymbolObserver {
public:
  void readSymbol(std::string_view, const SymbolState &) override {}
  void decided(std::string_view, const SymbolDecision &, const SymbolState &) override {}
  virtual void prepared(InputOccurrenceId, std::optional<uint32_t>, const elf::ObjectFile &) {}
  virtual void archiveQuery(InputOccurrenceId, std::string_view, const std::vector<uint32_t> &) {}
  virtual void groupQuery(std::string_view, const std::optional<GroupOwner> &) {}
  virtual void admitted(const ResolvedObject &) {}
};
std::vector<bool> previewSections(const elf::ObjectFile &object,
                                  const std::map<std::string, GroupOwner> &groups,
                                  ResolutionObserver *observer = nullptr);
bool candidateQualifies(const elf::ObjectFile &object, const std::vector<bool> &kept,
                        const SymbolState &state, std::string_view name);
struct ResolutionStatistics {
  uint64_t archiveVisits = 0, archiveStateChecks = 0, archiveQueries = 0, candidateProbes = 0;
};
struct ResolutionData {
  ResolutionStatistics statistics;
  NamePool names;
  SymbolTable symbols;
  ReasonGraph reasons;
  std::vector<ResolvedObject> objects;
  std::map<std::string, GroupOwner> groups;
  explicit ResolutionData(ResolutionObserver *observer = nullptr) : symbols(names, observer) {}
};
struct ResolvedLink {
  std::unique_ptr<ResolutionData> data;
};
struct ResolutionOptions {
  std::vector<std::string> roots{"_start"};
  std::vector<BoundaryRecipe> boundaries;
  bool allowUnresolved = false;
  const CancellationToken *cancellation = nullptr;
};
struct ReplayAdmission {
  InputOccurrenceId occurrence;
  std::optional<uint32_t> member;
  std::string memberName, trigger;
};
namespace detail {
// The cache validator proves the recorded order before using this path.
Result<ResolvedLink> replayInputs(const InputStore &store, const InputGraph &graph,
                                  const ResolutionOptions &options,
                                  const std::vector<ReplayAdmission> &admissions,
                                  PreparedInputs *prepared = nullptr);
} // namespace detail
Result<ResolvedLink> resolveInputs(const InputStore &store, const InputGraph &graph,
                                   const ResolutionOptions &options = {},
                                   ResolutionObserver *observer = nullptr,
                                   PreparedInputs *prepared = nullptr);
} // namespace nvld
