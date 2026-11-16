#pragma once
#include "nvld/input/Elf.h"
#include "nvld/support/Ids.h"
#include <deque>
#include <unordered_map>
namespace nvld {
class NamePool {
  std::deque<std::string> names_;
  std::unordered_map<std::string_view, NameId> lookup_;

public:
  NamePool() = default;
  NamePool(const NamePool &) = delete;
  NamePool &operator=(const NamePool &) = delete;
  Result<NameId> intern(std::string_view name);
  std::string_view get(NameId id) const { return names_.at(id.index); }
  size_t size() const { return names_.size(); }
};
struct DefinitionRef {
  ObjectId object;
  uint32_t symbol = 0;
  friend bool operator==(DefinitionRef a, DefinitionRef b) {
    return a.object == b.object && a.symbol == b.symbol;
  }
};
enum class DefinitionKind { None, Weak, Common, Strong, Synthetic };
struct Definition {
  DefinitionKind kind = DefinitionKind::None;
  DefinitionRef source;
  uint64_t commonSize = 0, commonAlignment = 1;
  uint8_t type = elf::noType, visibility = 0, binding = elf::global;
  std::string synthetic;
};
struct SymbolState {
  NameId name;
  Definition definition;
  bool strongReference = false, weakReference = false;
  ReasonId firstStrong, firstWeak;
  uint8_t referenceType = elf::noType, visibility = 0;
  uint64_t generation = 0;
  std::vector<DefinitionRef> commonSources;
  bool unresolvedStrong() const {
    return strongReference && definition.kind == DefinitionKind::None;
  }
};
enum class DecisionKind { Reference, Definition, IgnoredDefinition, CommonMerge };
struct SymbolDecision {
  DecisionKind kind;
  SymbolId symbol;
  DefinitionRef source;
  ReasonId reason;
  uint64_t generation;
};
class SymbolObserver {
public:
  virtual ~SymbolObserver() = default;
  virtual void readSymbol(std::string_view name, const SymbolState &state) = 0;
  virtual void decided(std::string_view name, const SymbolDecision &decision,
                       const SymbolState &state) = 0;
};
class SymbolTable {
  NamePool &names_;
  std::unordered_map<std::string_view, SymbolId> lookup_;
  std::vector<SymbolState> symbols_;
  std::vector<SymbolId> changes_;
  SymbolObserver *observer_;

public:
  explicit SymbolTable(NamePool &names, SymbolObserver *observer = nullptr)
      : names_(names), observer_(observer) {}
  const std::vector<SymbolId> &changes() const { return changes_; }
  void detachObserver() { observer_ = nullptr; }
  Result<SymbolId> intern(std::string_view name);
  std::optional<SymbolId> find(std::string_view name) const;
  const SymbolState &get(SymbolId id) const { return symbols_.at(id.index); }
  const SymbolState &read(SymbolId id) const {
    const auto &state = get(id);
    if (observer_)
      observer_->readSymbol(names_.get(state.name), state);
    return state;
  }
  std::string_view name(SymbolId id) const { return names_.get(get(id).name); }
  const std::vector<SymbolState> &all() const { return symbols_; }
  Result<bool> define(SymbolId id, Definition definition, ReasonId reason = {});
  Result<bool> reference(SymbolId id, bool strong, uint8_t type, uint8_t visibility,
                         ReasonId reason = {});
};
Definition fromElfSymbol(const elf::Symbol &symbol, DefinitionRef source);
} // namespace nvld
