#include "nvld/nova/Declarations.h"
#include "nvld/nova/Physical.h"
#include <set>
namespace nvld::nova {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-ABI-DECLARATIONS", message, FailureClass::Input, Phase::Abi);
}
Json replace(const Json &value, const std::string &key, Json replacement) {
  Json::Object fields;
  bool seen = false;
  for (const auto &field : value.object()) {
    fields.emplace_back(field.first, field.first == key ? replacement : field.second);
    seen |= field.first == key;
  }
  if (!seen)
    fields.emplace_back(key, std::move(replacement));
  return Json(std::move(fields));
}
Result<std::string> reference(const Json &value) {
  if (value.isString()) {
    if (!parseDigest(value.string()))
      return bad("invalid declaration reference digest");
    return value.string();
  }
  if (!value.isObject())
    return bad("declaration reference must be a digest or identity object");
  auto kind = jsonString(value, "kind");
  if (!kind || (kind.value() != "class-layout" && kind.value() != "function" &&
                kind.value() != "runtime" && kind.value() != "storage"))
    return bad("invalid declaration reference kind");
  return identityDigest(value);
}
Result<Json> classContract(const Json &input) {
  if (!input.isObject())
    return bad("class contract must be an object");
  Json result = input;
  if (auto base = input.get("base"); base && !base->isNull() && base->isObject()) {
    auto kind = jsonString(*base, "kind");
    if (!kind || kind.value() != "class-layout")
      return bad("class base must identify a class layout");
    auto fields = rejectUnknownKeys(*base, {"kind", "package", "module", "owner", "name"});
    if (!fields)
      return fields.error();
    for (auto key : {"package", "module", "name"}) {
      auto name = jsonString(*base, key);
      if (!name)
        return name.error();
      auto valid = validateAbiName(name.value(), key);
      if (!valid)
        return valid.error();
    }
    auto owner = base->get("owner");
    if (!owner || (!owner->isNull() && !owner->isString()))
      return bad("invalid class base owner");
    if (owner->isString()) {
      auto valid = validateAbiName(owner->string(), "class base owner");
      if (!valid)
        return valid.error();
    }
    auto id = reference(*base);
    if (!id)
      return id.error();
    result = replace(result, "base", Json(std::move(id.value())));
  }
  if (auto slots = input.get("slots")) {
    if (!slots->isArray())
      return bad("virtual slots must be an array");
    Json::Array output;
    for (const auto &slot : slots->array()) {
      auto keys = rejectUnknownKeys(slot, {"index", "symbol", "contract", "contract-digest"});
      if (!keys)
        return keys.error();
      const auto *contract = slot.get("contract");
      if (!contract) {
        output.push_back(slot);
        continue;
      }
      auto valid = validateContract(EntityKind::Function, *contract);
      if (!valid)
        return valid.error();
      auto symbol = jsonString(slot, "symbol"), physical = jsonString(*contract, "symbol");
      if (!symbol || !physical || symbol.value() != physical.value())
        return bad("virtual-slot symbol differs from its function contract");
      auto digest = identityDigest(*contract);
      if (!digest)
        return digest.error();
      if (auto prior = slot.get("contract-digest");
          prior && (!prior->isString() || prior->string() != digest.value()))
        return bad("provided virtual-slot digest differs from declarations");
      Json::Object fields;
      for (const auto &field : slot.object())
        if (field.first != "contract" && field.first != "contract-digest")
          fields.push_back(field);
      fields.emplace_back("contract-digest", Json(std::move(digest.value())));
      output.emplace_back(std::move(fields));
    }
    result = replace(result, "slots", Json(std::move(output)));
  }
  return result;
}
Result<Json> entityDeclaration(const Json &input) {
  auto keys = rejectUnknownKeys(input, {"identity", "contract", "id", "contract-digest"});
  if (!keys)
    return keys.error();
  auto identity = input.get("identity"), contract = input.get("contract");
  if (!identity || !contract || !identity->isObject())
    return bad("entity identity and contract required");
  Json normalized = *contract;
  auto kind = jsonString(*identity, "kind");
  if (!kind)
    return kind.error();
  if (kind.value() == "class-layout") {
    auto layout = classContract(*contract);
    if (!layout)
      return layout.error();
    normalized = std::move(layout.value());
  }
  auto id = identityDigest(*identity), digest = identityDigest(normalized);
  if (!id)
    return id.error();
  if (!digest)
    return digest.error();
  if (auto prior = input.get("id"); prior && (!prior->isString() || prior->string() != id.value()))
    return bad("provided entity digest differs from identity");
  if (auto prior = input.get("contract-digest");
      prior && (!prior->isString() || prior->string() != digest.value()))
    return bad("provided contract digest differs from declarations");
  Json result(Json::Object{{"identity", *identity},
                           {"contract", std::move(normalized)},
                           {"id", Json(std::move(id.value()))},
                           {"contract-digest", Json(std::move(digest.value()))}});
  auto valid = parseEntity(result);
  if (!valid)
    return valid.error();
  return result;
}
} // namespace
Result<Record> materializeRecordDeclarations(const Json &input, const Json *runtimeProviders) {
  auto size = jsonEncodedSize(input);
  if (!size)
    return size.error();
  if (!input.isObject())
    return bad("record declarations must be an object");
  if (runtimeProviders) {
    auto valid = jsonEncodedSize(*runtimeProviders);
    if (!valid)
      return valid.error();
  }
  Json result = input;
  std::set<std::string> provided;
  for (auto key : {"provides", "needs"}) {
    auto rows = input.get(key);
    if (!rows || !rows->isArray())
      return bad("entity declarations must be arrays");
    Json::Array output;
    for (const auto &row : rows->array()) {
      auto entity = entityDeclaration(row);
      if (!entity)
        return entity.error();
      if (std::string_view(key) == "provides")
        provided.insert(entity.value().get("id")->string());
      output.push_back(std::move(entity.value()));
    }
    result = replace(result, key, Json(std::move(output)));
  }
  const auto *extensionField = result.get("extensions");
  if (!extensionField || !extensionField->isObject())
    return bad("ABI declarations lack extensions");
  Json extensions = *extensionField;
  const auto *specific = extensions.get("nvc-2.0-static-link");
  if (!specific || !specific->isObject())
    return bad("ABI declarations lack static-link extension");
  Json extension = *specific;
  if (const auto *entry = extension.get("entry"); entry && !entry->isNull()) {
    if (!entry->isObject() || !entry->get("id"))
      return bad("entry declaration lacks an identity");
    auto id = reference(*entry->get("id"));
    if (!id)
      return id.error();
    if (!provided.count(id.value()))
      return bad("entry is not one of this module's provided entities");
    extension = replace(extension, "entry", replace(*entry, "id", Json(std::move(id.value()))));
  }
  if (const auto *uses = extension.get("uses")) {
    if (!uses->isArray())
      return bad("uses must be an array");
    Json::Array output;
    for (const auto &use : uses->array()) {
      if (!use.isObject() || !use.get("id"))
        return bad("use declaration lacks an identity");
      auto id = reference(*use.get("id"));
      if (!id)
        return id.error();
      output.push_back(replace(use, "id", Json(std::move(id.value()))));
    }
    extension = replace(extension, "uses", Json(std::move(output)));
  }
  result = replace(result, "extensions", replace(extensions, "nvc-2.0-static-link", extension));
  auto requirements = extension.get("runtime-requirements");
  if (requirements) {
    if (!requirements->isArray())
      return bad("runtime-requirements must be an array");
    if (!requirements->array().empty() && (!runtimeProviders || !runtimeProviders->isArray()))
      return bad("Runtime requirements require explicit checked interface providers");
    Json::Array needs = result.get("needs")->array();
    Json::Array uses = extension.get("uses") ? extension.get("uses")->array() : Json::Array{};
    for (const auto &requirement : requirements->array()) {
      auto keys = rejectUnknownKeys(requirement, {"symbol", "physical", "location"});
      auto symbol = jsonString(requirement, "symbol");
      auto physical = requirement.get("physical");
      if (!keys || !symbol || !physical)
        return bad("invalid Runtime requirement");
      auto valid = validatePhysicalSignature(*physical);
      if (!valid)
        return valid.error();
      std::optional<Json> selected;
      for (const auto &provider : runtimeProviders->array()) {
        if (!provider.isObject())
          return bad("invalid Runtime provider row");
        Json::Object fields;
        for (const auto &field : provider.object())
          if (field.first != "archive")
            fields.push_back(field);
        Json entity(std::move(fields));
        auto parsed = parseEntity(entity);
        if (!parsed)
          return parsed.error();
        if (parsed.value().kind != EntityKind::Runtime || !parsed.value().symbol ||
            *parsed.value().symbol != symbol.value())
          continue;
        if (selected)
          return bad("ambiguous Runtime interface provider");
        auto same = equalJson(*physical, *parsed.value().contract.get("physical"));
        if (!same || !same.value())
          return bad("Runtime call physical ABI differs from shared interface: " + symbol.value());
        selected = std::move(entity);
      }
      if (!selected)
        return bad("Runtime symbol absent from explicit interface: " + symbol.value());
      bool present = false;
      for (const auto &need : needs)
        if (need.get("id")->string() == selected->get("id")->string()) {
          auto same = equalJson(need, *selected);
          if (!same || !same.value())
            return bad("Runtime requirement disagrees with existing entity need");
          present = true;
        }
      if (!present)
        needs.push_back(*selected);
      uses.emplace_back(Json::Object{
          {"id", *selected->get("id")},
          {"operation", "direct-call"},
          {"member", Json()},
          {"location", requirement.get("location") ? *requirement.get("location") : Json()}});
    }
    result = replace(result, "needs", Json(std::move(needs)));
    extension = replace(extension, "uses", Json(std::move(uses)));
    Json::Object fields;
    for (const auto &field : extension.object())
      if (field.first != "runtime-requirements")
        fields.push_back(field);
    extension = Json(std::move(fields));
    result = replace(result, "extensions", replace(extensions, "nvc-2.0-static-link", extension));
  }
  return parseRecord(result);
}
} // namespace nvld::nova
