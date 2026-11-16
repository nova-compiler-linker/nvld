#include "nvld/nova/ObjectRecord.h"
#include <algorithm>
#include <map>
namespace nvld::nova {
namespace {
Failure abi(std::string message) {
  return fail("NOVA-L-ABI", std::move(message), FailureClass::Input, Phase::Abi);
}
const elf::Symbol *strongDefinition(const elf::ObjectFile &object, const std::string &name,
                                    const std::vector<bool> *kept) {
  for (const auto &symbol : object.symbols)
    if (symbol.name == name && symbol.binding == elf::global &&
        symbol.kind == elf::SymbolSection::Regular && (!kept || (*kept)[symbol.sectionIndex]))
      return &symbol;
  return nullptr;
}
Result<void> entryDefinition(const elf::ObjectFile &object, const std::string &name) {
  const auto *symbol = strongDefinition(object, name, nullptr);
  if (!symbol || symbol->type != elf::function ||
      !object.sections[symbol->sectionIndex].allocated() ||
      !object.sections[symbol->sectionIndex].executable())
    return abi("entry declaration lacks a strong executable ELF function: " + name);
  return {};
}
} // namespace
Result<void> validateProvidedEntity(const elf::ObjectFile &object, const Entity &entity,
                                    const std::vector<bool> *kept) {
  if (kept && kept->size() != object.sections.size())
    return fail("NOVA-L-ABI", "kept-section mask differs from current object",
                FailureClass::Internal, Phase::Abi);
  auto validContract = validateContract(entity.kind, entity.contract);
  if (!validContract)
    return validContract.error();
  if (!entity.symbol) {
    if (entity.kind != EntityKind::ClassLayout)
      return abi("callable or storage entity lacks a physical symbol");
    return {};
  }
  if (!entity.contract.get("symbol") || !entity.contract.get("symbol")->isString() ||
      entity.contract.get("symbol")->string() != *entity.symbol)
    return abi("physical symbol differs from contract");
  const auto *symbol = strongDefinition(object, *entity.symbol, kept);
  if (!symbol)
    return abi("promised export missing from owning object: " + *entity.symbol);
  const auto &section = object.sections[symbol->sectionIndex];
  if (!section.allocated())
    return abi("export is not in an allocated section");
  if (entity.kind == EntityKind::Storage) {
    if (symbol->type != elf::object)
      return abi("storage export has non-object ELF type");
    auto size = entity.contract.get("size")->integer(),
         alignment = entity.contract.get("alignment")->integer();
    bool writable = entity.contract.get("writable")->boolean();
    bool relro = section.name.rfind(".data.rel.ro", 0) == 0;
    if (symbol->size != static_cast<uint64_t>(size) ||
        section.alignment < static_cast<uint64_t>(alignment) ||
        symbol->value % static_cast<uint64_t>(alignment) != 0 ||
        writable != bool(section.writable() && !relro))
      return abi("ELF storage does not fulfill declared layout: " + *entity.symbol);
  } else if (symbol->type != elf::function || !section.executable())
    return abi("function export is not an executable ELF function: " + *entity.symbol);
  return {};
}
Result<void> validateObjectRecord(const elf::ObjectFile &object, const Record &record) {
  // Public callers may construct a Record by hand. Revalidate its payload first.
  auto parsed = parseRecord(record.payload);
  if (!parsed)
    return parsed.error();
  for (const auto &entity : parsed.value().provides) {
    auto valid = validateProvidedEntity(object, entity);
    if (!valid)
      return valid.error();
  }
  if (parsed.value().entry) {
    auto valid = entryDefinition(object, parsed.value().entry->symbol);
    if (!valid)
      return valid.error();
    if (!parsed.value().entry->adapter || *parsed.value().entry->adapter != "main")
      return abi("entry must declare the C main adapter");
    valid = entryDefinition(object, *parsed.value().entry->adapter);
    if (!valid)
      return valid.error();
  }
  return {};
}
Result<BoundObject> bindObjectRecord(Bytes bytes, const Json &payload, uint64_t maxBytes) {
  if (bytes.size() > maxBytes)
    return fail("NOVA-L-OBJECT-BUDGET", "object exceeds binding budget", FailureClass::Resource,
                Phase::Prepare);
  auto object = elf::readObject(bytes);
  if (!object)
    return object.error();
  auto record = parseRecord(payload);
  if (!record)
    return record.error();
  auto valid = validateObjectRecord(object.value(), record.value());
  if (!valid)
    return valid.error();
  auto frame = encodeFrame("NOVAABI1", record.value().payload);
  if (!frame)
    return frame.error();
  std::optional<uint32_t> existing;
  for (uint32_t i = 0; i < object.value().sections.size(); ++i)
    if (object.value().sections[i].name == ".nova.abi") {
      if (existing)
        return abi("multiple Nova ABI sections");
      existing = i;
    }
  BoundObject result;
  if (existing) {
    const auto &section = object.value().sections[*existing];
    auto data = object.value().sectionData(*existing);
    if (!data)
      return data.error();
    if (section.type != elf::progbits || section.flags != 0 || section.alignment != 1 ||
        data.value().size() != frame.value().size() ||
        !std::equal(frame.value().begin(), frame.value().end(), data.value().data()))
      return abi("existing Nova ABI record differs; regenerate the object from its producer");
    result.bytes.assign(bytes.data(), bytes.data() + bytes.size());
    result.alreadyBound = true;
  } else {
    auto output =
        elf::appendMetadata(bytes, {{".nova.abi", 1, std::move(frame.value())}}, maxBytes);
    if (!output)
      return output.error();
    result.bytes = std::move(output.value().bytes);
  }
  result.digest = sha256(Bytes(result.bytes));
  return result;
}
} // namespace nvld::nova
