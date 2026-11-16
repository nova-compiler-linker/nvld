#include "nvld/nova/Validator.h"
#include <map>
#include <set>
namespace nvld::nova {
namespace {
Failure abi(std::string message) {
  return fail("NOVA-L-ABI", std::move(message), FailureClass::Input, Phase::Abi);
}
bool reserved(std::string_view name) {
  return name.substr(0, 3) == "_NV" || name.substr(0, 7) == "__nova_";
}
struct SdkEntity {
  Entity entity;
  std::optional<std::filesystem::path> archive;
  bool intrinsic = false;
};
Result<std::vector<SdkEntity>> sdkEntities(const SdkRecipe &sdk, const NormalizedRequest &request) {
  std::vector<SdkEntity> result;
  std::set<std::string> ids;
  for (const auto &item : sdk.provides.array()) {
    if (!item.isObject())
      return abi("SDK provides item must be an entity object");
    Json::Object entityFields;
    for (const auto &field : item.object())
      if (field.first != "archive" && field.first != "intrinsic")
        entityFields.push_back(field);
    auto entity = parseEntity(Json(std::move(entityFields)));
    if (!entity)
      return entity.error();
    if (!ids.insert(entity.value().id).second)
      return abi("duplicate SDK entity");
    SdkEntity record;
    record.entity = std::move(entity.value());
    const auto *archive = item.get("archive"), *intrinsic = item.get("intrinsic");
    if (bool(archive) == bool(intrinsic))
      return abi("SDK entity requires exactly one archive or intrinsic binding");
    if (archive) {
      if (!archive->isString())
        return abi("SDK entity archive must be a path");
      auto path = absolutePath(request.sdk.path.parent_path(), archive->string());
      if (!path)
        return path.error();
      bool found = false;
      for (const auto &group : sdk.libraries)
        for (const auto &file : group.archives)
          if (file.path == path.value())
            found = true;
      if (!found)
        return abi("SDK entity archive is not a declared library");
      record.archive = path.value();
    } else {
      if ((!intrinsic->isBool() || !intrinsic->boolean()) &&
          (!intrinsic->isString() || intrinsic->string().empty()))
        return abi("invalid intrinsic binding");
      record.intrinsic = true;
    }
    result.push_back(std::move(record));
  }
  return result;
}
Result<void> promisedDefinition(const ResolvedObject &object, const Entity &entity) {
  if (!entity.symbol)
    return {};
  const auto &file = *object.object;
  const elf::Symbol *provided = nullptr;
  for (const auto &s : file.symbols)
    if (s.name == *entity.symbol && s.binding == elf::global &&
        s.kind == elf::SymbolSection::Regular && object.keptSections[s.sectionIndex]) {
      provided = &s;
      break;
    }
  if (!provided)
    return abi("promised export missing from owning object: " + *entity.symbol);
  const auto &section = file.sections[provided->sectionIndex];
  if (!section.allocated())
    return abi("export is not in an allocated section");
  if (entity.kind == EntityKind::Storage) {
    if (provided->type != elf::object)
      return abi("storage export has non-object ELF type");
    auto size = entity.contract.get("size")->integer(),
         alignment = entity.contract.get("alignment")->integer();
    bool writable = entity.contract.get("writable")->boolean();
    bool relro = section.name.rfind(".data.rel.ro", 0) == 0;
    if (provided->size != static_cast<uint64_t>(size) ||
        section.alignment < static_cast<uint64_t>(alignment) ||
        provided->value % static_cast<uint64_t>(alignment) != 0 ||
        writable != bool(section.writable() && !relro))
      return abi("ELF storage does not fulfill declared layout: " + *entity.symbol);
  } else if (provided->type != elf::function || !section.executable())
    return abi("function export is not an executable ELF function: " + *entity.symbol);
  return {};
}
Result<void> match(const Entity &need, const Entity &provided) {
  if (need.id != provided.id || need.kind != provided.kind || need.symbol != provided.symbol)
    return abi("ABI provider identity does not match actual symbol");
  if (need.contractDigest != provided.contractDigest) {
    auto d = firstDifference(need.contract, provided.contract);
    return abi("ABI mismatch for " + need.id +
               (d ? " at " + d->path + ": expected " + d->expected + ", actual " + d->actual : ""));
  }
  return {};
}
class Validator {
  const ResolvedLink &link_;
  const InputStore &store_;
  const NormalizedRequest &request_;
  const SdkRecipe &sdk_;
  std::vector<SdkEntity> sdkEntities_;
  std::map<std::string, std::string> packages_;
  std::map<std::pair<std::string, std::string>, ObjectId> modules_;
  std::map<std::string, std::pair<ObjectId, size_t>> entityOwners_;
  std::vector<std::optional<Record>> records_;
  std::vector<ContractBinding> bindings_;
  Failure atObject(Failure error, const ResolvedObject &object) const {
    if (error.category != FailureClass::Resource)
      error.category = FailureClass::Input;
    for (auto &d : error.diagnostics) {
      d.phase = Phase::Abi;
      d.origin.path = store_.get(object.snapshot).contents.path.string();
      if (object.key.member)
        d.origin.path += "(" + object.key.memberName + ")";
    }
    return error;
  }
  Failure atNeed(Failure error, const ResolvedObject &object, const Record &record,
                 const Entity &need) const {
    auto result = atObject(std::move(error), object);
    for (const auto &use : record.uses)
      if (use.id == need.id && use.location) {
        for (auto &d : result.diagnostics)
          d.location = use.location;
        break;
      }
    return result;
  }
  const Entity *sdkProvider(const Entity &need, const ResolvedObject &provider) const {
    const auto &path = store_.get(provider.snapshot).contents.path;
    for (const auto &item : sdkEntities_)
      if (item.archive && *item.archive == path && item.entity.id == need.id &&
          item.entity.symbol == need.symbol)
        return &item.entity;
    return nullptr;
  }
  bool sdkReserved(std::string_view symbol, const ResolvedObject &object, bool definition) const {
    for (const auto &item : sdkEntities_)
      if (item.entity.symbol && *item.entity.symbol == symbol &&
          (!definition ||
           (item.archive && *item.archive == store_.get(object.snapshot).contents.path)))
        return true;
    return false;
  }
  Result<void> readRecords() {
    records_.resize(link_.data->objects.size());
    for (const auto &object : link_.data->objects) {
      std::optional<uint32_t> index;
      for (uint32_t i = 0; i < object.object->sections.size(); ++i)
        if (object.object->sections[i].name == ".nova.abi") {
          if (index)
            return atObject(abi("multiple Nova ABI sections"), object);
          index = i;
        }
      if (!index) {
        if (object.role == InputRole::Application || object.role == InputRole::Package)
          return atObject(abi("managed object lacks Nova ABI record"), object);
        continue;
      }
      if (object.key.member)
        return atObject(abi("Nova metadata in binary archives is not supported"), object);
      const auto &section = object.object->sections[*index];
      if (section.type != elf::progbits || section.flags != 0 || section.alignment != 1)
        return atObject(abi("invalid Nova ABI section attributes"), object);
      auto bytes = object.object->sectionData(*index);
      if (!bytes)
        return atObject(bytes.error(), object);
      auto record = decodeRecord(bytes.value());
      if (!record)
        return atObject(record.error(), object);
      if (record.value().target.abi != request_.abi ||
          record.value().runtime.family != request_.runtime.family ||
          compare(record.value().runtime.minimum, sdk_.runtimeVersion) > 0 ||
          compare(record.value().target.minimumOs, request_.target.minimumOs) > 0 ||
          compare(record.value().target.minimumLibc, sdk_.target.minimumLibc) > 0)
        return atObject(abi("object target/Runtime is incompatible with this SDK or deployment"),
                        object);
      if (object.role == InputRole::Application &&
          record.value().packageName != request_.rootPackage)
        return atObject(abi("application object does not belong to root-package"), object);
      auto package = packages_.emplace(record.value().packageName, record.value().packageIdentity);
      if (!package.second && package.first->second != record.value().packageIdentity)
        return atObject(abi("one language package is bound to multiple release identities"),
                        object);
      if (!modules_
               .emplace(std::make_pair(record.value().packageName, record.value().module),
                        object.id)
               .second)
        return atObject(abi("duplicate Nova module"), object);
      for (size_t i = 0; i < record.value().provides.size(); ++i) {
        const auto &entity = record.value().provides[i];
        auto status = promisedDefinition(object, entity);
        if (!status)
          return atObject(status.error(), object);
        if (!entityOwners_.emplace(entity.id, std::make_pair(object.id, i)).second)
          return atObject(abi("entity promised by multiple modules"), object);
      }
      records_[object.id.index] = std::move(record.value());
    }
    return {};
  }
  Result<void> reservedPolicy() {
    for (const auto &object : link_.data->objects) {
      const auto &record = records_[object.id.index];
      for (uint32_t i = 0; i < object.object->symbols.size(); ++i) {
        const auto &s = object.object->symbols[i];
        if (s.binding == elf::local || !reserved(s.name))
          continue;
        bool definition = s.defined() && (s.kind != elf::SymbolSection::Regular ||
                                          object.keptSections[s.sectionIndex]);
        if (definition) {
          bool covered = false;
          if (record)
            for (const auto &e : record->provides)
              if (e.symbol && *e.symbol == s.name)
                covered = true;
          if (record && record->entry && record->entry->symbol == s.name)
            covered = true;
          if (!covered && !sdkReserved(s.name, object, true))
            return atObject(abi("reserved Nova definition has no provider contract: " + s.name),
                            object);
        }
      }
      for (size_t i = 0; i < object.object->relocations.size(); ++i) {
        if (!object.activeRelocations[i])
          continue;
        const auto &r = object.object->relocations[i];
        const auto &symbol = object.object->symbols[r.symbol];
        if (symbol.binding == elf::local || !reserved(symbol.name))
          continue;
        auto id = link_.data->symbols.find(symbol.name);
        if (id && link_.data->symbols.get(*id).definition.source.object == object.id)
          continue;
        bool covered = false;
        if (record)
          for (const auto &e : record->needs)
            if (e.symbol && *e.symbol == symbol.name)
              covered = true;
        if (!covered && !sdkReserved(symbol.name, object, false))
          return atObject(abi("reserved Nova reference lacks a need contract: " + symbol.name),
                          object);
      }
    }
    return {};
  }
  Result<void> matchNeeds() {
    for (const auto &object : link_.data->objects) {
      const auto &record = records_[object.id.index];
      if (!record)
        continue;
      std::map<std::string, std::string> symbolContracts;
      for (const auto &need : record->needs) {
        if (need.symbol) {
          auto inserted = symbolContracts.emplace(*need.symbol, need.contractDigest);
          if (!inserted.second && inserted.first->second != need.contractDigest)
            return atObject(abi("conflicting contracts for one physical reference"), object);
        }
        const Entity *provider = nullptr;
        ObjectId providerObject;
        bool sdkProvided = false;
        if (need.kind == EntityKind::ClassLayout) {
          auto owner = entityOwners_.find(need.id);
          if (owner == entityOwners_.end())
            return atObject(abi("missing class layout provider: " + need.id), object);
          providerObject = owner->second.first;
          provider = &records_[providerObject.index]->provides[owner->second.second];
        } else {
          bool active = false;
          for (size_t i = 0; i < object.object->relocations.size(); ++i)
            if (object.activeRelocations[i] &&
                object.object->symbols[object.object->relocations[i].symbol].name == *need.symbol) {
              active = true;
              break;
            }
          if (!active)
            continue;
          auto symbol = link_.data->symbols.find(*need.symbol);
          if (!symbol)
            return atObject(abi("ABI need lacks final ELF symbol"), object);
          const auto &state = link_.data->symbols.get(*symbol);
          if (!state.definition.source.object.valid())
            return atObject(
                abi("ABI need is bound to zero/COMMON/synthetic without provider metadata"),
                object);
          providerObject = state.definition.source.object;
          const auto &actual = link_.data->objects[providerObject.index];
          if (records_[providerObject.index])
            for (const auto &entity : records_[providerObject.index]->provides)
              if (entity.id == need.id && entity.symbol == need.symbol) {
                provider = &entity;
                break;
              }
          if (!provider) {
            provider = sdkProvider(need, actual);
            sdkProvided = provider != nullptr;
          }
          if (!provider)
            return atObject(
                abi("actual ELF provider lacks required entity contract: " + *need.symbol), object);
        }
        auto status = match(need, *provider);
        if (!status)
          return atNeed(status.error(), object, *record, need);
        bindings_.push_back({object.id, need.id, providerObject, sdkProvided});
      }
    }
    return {};
  }
  Result<void> entry() {
    std::optional<ObjectId> owner;
    const Entry *entry = nullptr;
    for (const auto &object : link_.data->objects) {
      const auto &record = records_[object.id.index];
      if (!record || !record->entry)
        continue;
      if (owner)
        return atObject(abi("multiple Nova main entries"), object);
      if (object.role != InputRole::Application)
        return atObject(abi("main declared outside application objects"), object);
      owner = object.id;
      entry = &*record->entry;
    }
    if (!owner || !entry)
      return abi("no Nova main entry");
    const auto &object = link_.data->objects[owner->index];
    if ((entry->execution != "sync" && entry->execution != "async") ||
        !entry->params.array().empty() || !entry->result.isString() ||
        entry->result.string() != "int" || !entry->adapter || *entry->adapter != "main")
      return atObject(abi("main must be sync/async (), return int, and have C adapter main"),
                      object);
    Json identity(Json::Object{{"kind", Json("function")},
                               {"package", Json(records_[owner->index]->packageName)},
                               {"module", Json(records_[owner->index]->module)},
                               {"owner", Json()},
                               {"name", Json("main")},
                               {"execution", Json(entry->execution)},
                               {"params", entry->params}});
    auto digest = identityDigest(identity);
    if (!digest)
      return digest.error();
    if (digest.value() != entry->id)
      return atObject(abi("entry id does not identify this module's top-level main"), object);
    bool function = false;
    for (const auto &s : object.object->symbols)
      if (s.name == entry->symbol && s.type == elf::function &&
          s.kind == elf::SymbolSection::Regular && object.keptSections[s.sectionIndex] &&
          object.object->sections[s.sectionIndex].executable())
        function = true;
    if (!function)
      return atObject(abi("Nova main symbol missing from owning object"), object);
    auto main = link_.data->symbols.find("main");
    if (!main)
      return atObject(abi("C adapter main is missing"), object);
    const auto &adapter = link_.data->symbols.get(*main).definition;
    if (adapter.kind != DefinitionKind::Strong || adapter.source.object != *owner)
      return atObject(abi("C main adapter is supplied by the wrong object"), object);
    const auto &adapterSymbol = object.object->symbols[adapter.source.symbol];
    if (adapterSymbol.type != elf::function || adapterSymbol.kind != elf::SymbolSection::Regular ||
        !object.keptSections[adapterSymbol.sectionIndex] ||
        !object.object->sections[adapterSymbol.sectionIndex].executable())
      return atObject(abi("C main adapter is not a function"), object);
    auto start = link_.data->symbols.find("_start");
    if (!start)
      return abi("SDK CRT entry _start is missing");
    const auto &crt = link_.data->symbols.get(*start).definition;
    if (crt.kind != DefinitionKind::Strong || !crt.source.object.valid() ||
        link_.data->objects[crt.source.object.index].role != InputRole::Crt)
      return abi("_start must be supplied by SDK CRT");
    return {};
  }

public:
  Validator(const ResolvedLink &link, const InputStore &store, const NormalizedRequest &request,
            const SdkRecipe &sdk)
      : link_(link), store_(store), request_(request), sdk_(sdk) {}
  Result<void> run() {
    auto entities = sdkEntities(sdk_, request_);
    if (!entities)
      return entities.error();
    sdkEntities_ = std::move(entities.value());
    auto r = readRecords();
    if (!r)
      return r.error();
    r = reservedPolicy();
    if (!r)
      return r.error();
    r = matchNeeds();
    if (!r)
      return r.error();
    return entry();
  }
  std::vector<std::optional<Record>> takeRecords() { return std::move(records_); }
  std::vector<ContractBinding> takeBindings() { return std::move(bindings_); }
};
} // namespace
ValidatedProgram::ValidatedProgram(ResolvedLink link, std::vector<std::optional<Record>> records,
                                   std::vector<ContractBinding> bindings, bool raw)
    : link_(std::move(link)), records_(std::move(records)), bindings_(std::move(bindings)),
      raw_(raw) {}
Result<ValidatedProgram> validateNova(ResolvedLink link, const InputStore &store,
                                      const NormalizedRequest &request, const SdkRecipe &sdk) {
  if (!link.data)
    return abi("missing parsed program");
  Validator validator(link, store, request, sdk);
  auto result = validator.run();
  if (!result)
    return result.error();
  return ValidatedProgram(std::move(link), validator.takeRecords(), validator.takeBindings(),
                          false);
}
Result<ValidatedProgram> validateRawElfForTesting(ResolvedLink link) {
  if (!link.data)
    return abi("missing parsed native test program");
  return ValidatedProgram(std::move(link), {}, {}, true);
}
} // namespace nvld::nova
