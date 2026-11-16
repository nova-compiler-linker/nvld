#include "nvld/resolve/Symbol.h"
#include <algorithm>
namespace nvld {
namespace {
uint8_t mergedVisibility(uint8_t a, uint8_t b) {
  if (a == 0)
    return b;
  if (b == 0)
    return a;
  return std::min(a, b);
}
bool typeConflict(uint8_t a, uint8_t b) {
  return a != elf::noType && b != elf::noType && ((a == elf::tlsType) != (b == elf::tlsType));
}
Failure conflict(std::string_view name, std::string message) {
  auto f = fail("NOVA-L-SYMBOL", std::move(message), FailureClass::Input, Phase::Resolve);
  f.diagnostics[0].origin.symbol = std::string(name);
  return f;
}
} // namespace
Result<NameId> NamePool::intern(std::string_view name) {
  auto found = lookup_.find(name);
  if (found != lookup_.end())
    return found->second;
  auto index = checkedIndex(names_.size());
  if (!index)
    return index.error();
  NameId id{index.value()};
  names_.emplace_back(name);
  lookup_.emplace(names_.back(), id);
  return id;
}
Result<SymbolId> SymbolTable::intern(std::string_view name) {
  if (name.empty())
    return conflict(name, "global symbol name must be nonempty");
  auto found = lookup_.find(name);
  if (found != lookup_.end())
    return found->second;
  auto ni = names_.intern(name);
  if (!ni)
    return ni.error();
  auto index = checkedIndex(symbols_.size());
  if (!index)
    return index.error();
  SymbolId id{index.value()};
  SymbolState state;
  state.name = ni.value();
  symbols_.push_back(std::move(state));
  lookup_.emplace(names_.get(ni.value()), id);
  return id;
}
std::optional<SymbolId> SymbolTable::find(std::string_view name) const {
  auto i = lookup_.find(name);
  return i == lookup_.end() ? std::nullopt : std::optional<SymbolId>(i->second);
}
Result<bool> SymbolTable::define(SymbolId id, Definition next, ReasonId reason) {
  if (id.index >= symbols_.size() || next.kind == DefinitionKind::None)
    return fail("NOVA-L-INTERNAL", "invalid symbol definition", FailureClass::Internal,
                Phase::Resolve);
  if (next.visibility > 3 ||
      (next.kind == DefinitionKind::Common && !isPowerOfTwo(next.commonAlignment)))
    return fail("NOVA-L-SYMBOL", "invalid definition attributes", FailureClass::Input,
                Phase::Resolve);
  const auto incomingSource = next.source;
  auto &state = symbols_[id.index];
  auto text = names_.get(state.name);
  if (observer_)
    observer_->readSymbol(text, state);
  if (typeConflict(state.referenceType, next.type) ||
      typeConflict(state.definition.type, next.type))
    return conflict(text, "TLS and non-TLS declarations disagree");
  auto current = state.definition.kind;
  if (current == DefinitionKind::Synthetic || next.kind == DefinitionKind::Synthetic) {
    if (current == DefinitionKind::Synthetic && next.kind == DefinitionKind::Synthetic &&
        state.definition.synthetic == next.synthetic)
      return false;
    if (current != DefinitionKind::None)
      return conflict(text, "input conflicts with a reserved synthetic definition");
  }
  if (current == DefinitionKind::Strong && next.kind == DefinitionKind::Strong) {
    auto error = conflict(text, "duplicate strong definition");
    error.diagnostics[0].code = "NOVA-L-DUPLICATE";
    return error;
  }
  bool replace = current == DefinitionKind::None ||
                 (current == DefinitionKind::Weak &&
                  (next.kind == DefinitionKind::Common || next.kind == DefinitionKind::Strong)) ||
                 (current == DefinitionKind::Common && next.kind == DefinitionKind::Strong);
  bool changed = false;
  DecisionKind decision = DecisionKind::IgnoredDefinition;
  uint8_t visibility = mergedVisibility(state.visibility, next.visibility);
  if (visibility != state.visibility) {
    state.visibility = visibility;
    changed = true;
  }
  if (current == DefinitionKind::Common && next.kind == DefinitionKind::Common) {
    uint64_t size = std::max(state.definition.commonSize, next.commonSize),
             alignment = std::max(state.definition.commonAlignment, next.commonAlignment);
    if (size != state.definition.commonSize || alignment != state.definition.commonAlignment) {
      state.definition.commonSize = size;
      state.definition.commonAlignment = alignment;
      changed = true;
    }
    state.commonSources.push_back(next.source);
    decision = DecisionKind::CommonMerge;
  } else if (replace) {
    state.definition = std::move(next);
    state.commonSources.clear();
    if (state.definition.kind == DefinitionKind::Common)
      state.commonSources.push_back(state.definition.source);
    changed = true;
    decision = DecisionKind::Definition;
  }
  if (changed) {
    ++state.generation;
    changes_.push_back(id);
  }
  if (observer_)
    observer_->decided(text, {decision, id, incomingSource, reason, state.generation}, state);
  return changed;
}
Result<bool> SymbolTable::reference(SymbolId id, bool strong, uint8_t type, uint8_t visibility,
                                    ReasonId reason) {
  if (id.index >= symbols_.size())
    return fail("NOVA-L-INTERNAL", "invalid symbol reference", FailureClass::Internal,
                Phase::Resolve);
  auto &state = symbols_[id.index];
  auto text = names_.get(state.name);
  if (observer_)
    observer_->readSymbol(text, state);
  if (typeConflict(state.definition.type, type) || typeConflict(state.referenceType, type))
    return conflict(text, "TLS reference type mismatch");
  bool changed = false;
  if (strong && !state.strongReference) {
    state.strongReference = true;
    state.firstStrong = reason;
    changed = true;
  }
  if (!strong && !state.weakReference) {
    state.weakReference = true;
    state.firstWeak = reason;
    changed = true;
  }
  if (state.referenceType == elf::noType && type != elf::noType) {
    state.referenceType = type;
    changed = true;
  }
  auto v = mergedVisibility(state.visibility, visibility);
  if (v != state.visibility) {
    state.visibility = v;
    changed = true;
  }
  if (changed) {
    ++state.generation;
    changes_.push_back(id);
  }
  if (observer_)
    observer_->decided(text, {DecisionKind::Reference, id, {}, reason, state.generation}, state);
  return changed;
}
Definition fromElfSymbol(const elf::Symbol &s, DefinitionRef source) {
  Definition d;
  d.source = source;
  d.type = s.type;
  d.visibility = s.visibility;
  d.binding = s.binding;
  if (!s.defined())
    return d;
  if (s.kind == elf::SymbolSection::Common) {
    d.kind = DefinitionKind::Common;
    d.commonSize = s.size;
    d.commonAlignment = s.value;
    if (d.type == elf::common)
      d.type = elf::object;
  } else
    d.kind = s.weakLike() ? DefinitionKind::Weak : DefinitionKind::Strong;
  return d;
}
} // namespace nvld
