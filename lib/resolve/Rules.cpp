#include "nvld/resolve/Resolution.h"
#include <set>
namespace nvld {
std::vector<bool> previewSections(const elf::ObjectFile &object,
                                  const std::map<std::string, GroupOwner> &groups,
                                  ResolutionObserver *observer) {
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
    auto found = groups.find(group.signature);
    std::optional<GroupOwner> owner;
    if (found != groups.end())
      owner = found->second;
    if (observer)
      observer->groupQuery(group.signature, owner);
    if (owner || !local.insert(group.signature).second)
      for (auto index : group.members)
        kept[index] = false;
  }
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
bool candidateQualifies(const elf::ObjectFile &object, const std::vector<bool> &kept,
                        const SymbolState &state, std::string_view name) {
  if (!state.unresolvedStrong() && state.definition.kind != DefinitionKind::Common)
    return false;
  for (const auto &symbol : object.symbols) {
    if (symbol.name != name || !symbol.defined() || symbol.binding == elf::local ||
        symbol.name.empty())
      continue;
    if (symbol.kind == elf::SymbolSection::Regular &&
        (!kept[symbol.sectionIndex] || !object.sections[symbol.sectionIndex].allocated()))
      continue;
    if (state.unresolvedStrong())
      return true;
    if (symbol.binding != elf::global || symbol.kind != elf::SymbolSection::Regular)
      continue;
    const auto &section = object.sections[symbol.sectionIndex];
    bool tls = state.definition.type == elf::tlsType;
    if (section.executable() || section.isTls() != tls)
      continue;
    if (symbol.type == elf::noType || symbol.type == elf::object ||
        (tls && symbol.type == elf::tlsType))
      return true;
  }
  return false;
}
} // namespace nvld
