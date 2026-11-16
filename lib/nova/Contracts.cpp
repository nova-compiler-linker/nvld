#include "nvld/nova/Physical.h"
#include "nvld/nova/Record.h"
#include <algorithm>
#include <set>
namespace nvld::nova {
namespace {
Failure abi(std::string message) {
  return fail("NOVA-L-ABI", std::move(message), FailureClass::Input, Phase::Abi);
}
Result<uint64_t> natural(const Json &value, std::string_view key) {
  auto r = jsonInteger(value, key);
  if (!r)
    return r.error();
  if (r.value() < 0)
    return abi("negative ABI quantity: " + std::string(key));
  return static_cast<uint64_t>(r.value());
}
Result<void> present(const Json &value, std::initializer_list<const char *> fields) {
  for (auto key : fields) {
    auto r = required(value, key);
    if (!r)
      return r.error();
  }
  return {};
}
Result<void> logicalParameter(const Json &value) {
  auto r = rejectUnknownKeys(value, {"mode", "type"});
  if (!r)
    return r.error();
  auto mode = jsonString(value, "mode");
  if (!mode)
    return mode.error();
  auto name = validateAbiName(mode.value(), "parameter mode");
  if (!name)
    return name;
  auto type = required(value, "type");
  if (!type)
    return type.error();
  return validateAbiType(*type.value());
}
std::string pointerToken(std::string_view value) {
  std::string result;
  for (char c : value) {
    if (c == '~')
      result += "~0";
    else if (c == '/')
      result += "~1";
    else
      result += c;
  }
  return result;
}
std::string show(const Json &value) {
  auto r = canonicalJson(value);
  return r ? r.value() : "<invalid>";
}
std::optional<Difference> difference(const Json &a, const Json &b, const std::string &path,
                                     size_t depth) {
  if (depth > 128)
    return Difference{path, "<depth limit>", "<depth limit>"};
  if (a.isObject() && b.isObject()) {
    std::set<std::string> keys;
    for (const auto &x : a.object())
      keys.insert(x.first);
    for (const auto &x : b.object())
      keys.insert(x.first);
    for (const auto &key : keys) {
      auto x = a.get(key), y = b.get(key);
      std::string p = path + "/" + pointerToken(key);
      if (!x || !y)
        return Difference{p, x ? show(*x) : "<missing>", y ? show(*y) : "<missing>"};
      auto d = difference(*x, *y, p, depth + 1);
      if (d)
        return d;
    }
    return {};
  }
  if (a.isArray() && b.isArray()) {
    for (size_t i = 0; i < std::min(a.array().size(), b.array().size()); ++i) {
      auto d = difference(a.array()[i], b.array()[i], path + "/" + std::to_string(i), depth + 1);
      if (d)
        return d;
    }
    if (a.array().size() != b.array().size())
      return Difference{path + "/length", std::to_string(a.array().size()),
                        std::to_string(b.array().size())};
    return {};
  }
  auto x = show(a), y = show(b);
  if (x != y)
    return Difference{path, x, y};
  return {};
}
} // namespace
Result<std::string> identityDigest(const Json &value) {
  auto text = canonicalJson(value);
  if (!text)
    return text.error();
  return digestString(sha256(Bytes(text.value())));
}
std::optional<Difference> firstDifference(const Json &a, const Json &b) {
  return difference(a, b, "", 0);
}
Result<void> validateContract(EntityKind kind, const Json &contract) {
  if (!contract.isObject())
    return abi("entity contract must be an object");
  if (kind == EntityKind::Function || kind == EntityKind::Runtime) {
    auto keys = rejectUnknownKeys(
        contract, {"symbol", "cc", "execution", "receiver", "params", "result", "physical"});
    if (!keys)
      return keys.error();
    auto fields = present(contract, {"receiver", "params", "result", "physical"});
    if (!fields)
      return fields.error();
    auto symbol = jsonString(contract, "symbol");
    if (!symbol)
      return symbol.error();
    auto cc = jsonString(contract, "cc");
    if (!cc)
      return cc.error();
    auto execution = jsonString(contract, "execution");
    if (!execution)
      return execution.error();
    if (symbol.value().empty() || cc.value().empty() ||
        (execution.value() != "sync" && execution.value() != "async" &&
         execution.value() != "stream"))
      return abi("invalid function calling contract");
    if (!contract.get("params")->isArray() || !contract.get("physical")->isObject())
      return abi("invalid physical or logical function signature");
    for (const auto &p : contract.get("params")->array()) {
      auto r = logicalParameter(p);
      if (!r)
        return r.error();
    }
    auto result = logicalParameter(*contract.get("result"));
    if (!result)
      return result.error();
    const auto *receiver = contract.get("receiver");
    if (!receiver->isNull() && !receiver->isString() && !receiver->isObject())
      return abi("invalid receiver type");
    if (!receiver->isNull()) {
      auto valid = validateAbiType(*receiver);
      if (!valid)
        return valid.error();
    }
    return validatePhysicalSignature(*contract.get("physical"));
  }
  if (kind == EntityKind::Storage) {
    auto keys = rejectUnknownKeys(contract, {"symbol", "type", "size", "alignment", "writable"});
    if (!keys)
      return keys.error();
    auto symbol = jsonString(contract, "symbol");
    if (!symbol)
      return symbol.error();
    auto type = required(contract, "type");
    if (!type)
      return type.error();
    if (symbol.value().empty() || (!type.value()->isString() && !type.value()->isObject()))
      return abi("invalid storage identity/type");
    auto size = natural(contract, "size");
    if (!size)
      return size.error();
    auto alignment = natural(contract, "alignment");
    if (!alignment)
      return alignment.error();
    auto validType = validateAbiType(*type.value());
    if (!validType)
      return validType;
    if (!isPowerOfTwo(alignment.value()))
      return abi("invalid storage alignment");
    auto writable = required(contract, "writable");
    if (!writable)
      return writable.error();
    if (!writable.value()->isBool())
      return abi("storage writable must be boolean");
    return {};
  }
  auto keys = rejectUnknownKeys(contract, {"base", "size", "alignment", "vptr-offset",
                                           "vtable-header-bytes", "fields", "slots"});
  if (!keys)
    return keys.error();
  auto fields = present(contract, {"base", "vptr-offset", "fields", "slots"});
  if (!fields)
    return fields.error();
  auto size = natural(contract, "size");
  if (!size)
    return size.error();
  auto alignment = natural(contract, "alignment");
  if (!alignment)
    return alignment.error();
  auto header = natural(contract, "vtable-header-bytes");
  if (!header)
    return header.error();
  if (!isPowerOfTwo(alignment.value()) || size.value() % alignment.value() != 0)
    return abi("class size/alignment mismatch");
  const auto *base = contract.get("base"), *vptr = contract.get("vptr-offset");
  if (!base->isNull() && (!base->isString() || !parseDigest(base->string())))
    return abi("class base must be an entity digest or null");
  if (!vptr->isNull() && (!vptr->isInteger() || vptr->integer() < 0 ||
                          static_cast<uint64_t>(vptr->integer()) > size.value() ||
                          size.value() - static_cast<uint64_t>(vptr->integer()) < 8))
    return abi("vptr outside class layout");
  if (header.value() % 8 || (!vptr->isNull() && (vptr->integer() % 8 || alignment.value() < 8)) ||
      (vptr->isNull() && header.value() != 0))
    return abi("invalid virtual table pointer/header alignment");
  if (!contract.get("fields")->isArray() || !contract.get("slots")->isArray())
    return abi("class fields/slots must be arrays");
  uint64_t previous = 0;
  std::set<std::pair<std::string, std::string>> names;
  for (const auto &field : contract.get("fields")->array()) {
    keys = rejectUnknownKeys(field, {"owner", "name", "type", "offset"});
    if (!keys)
      return keys.error();
    auto owner = jsonString(field, "owner");
    if (!owner)
      return owner.error();
    auto name = jsonString(field, "name");
    if (!name)
      return name.error();
    auto type = required(field, "type");
    if (!type)
      return type.error();
    auto offset = natural(field, "offset");
    if (!offset)
      return offset.error();
    if (offset.value() < previous || offset.value() > size.value() ||
        !names.insert({owner.value(), name.value()}).second ||
        (!type.value()->isString() && !type.value()->isObject()))
      return abi("invalid or unsorted class field");
    auto fieldOwner = validateAbiName(owner.value(), "field owner"),
         fieldName = validateAbiName(name.value(), "field name");
    if (!fieldOwner)
      return fieldOwner;
    if (!fieldName)
      return fieldName;
    auto fieldType = validateAbiType(*type.value());
    if (!fieldType)
      return fieldType;
    previous = offset.value();
  }
  uint64_t slot = 0;
  for (const auto &entry : contract.get("slots")->array()) {
    keys = rejectUnknownKeys(entry, {"index", "symbol", "contract-digest"});
    if (!keys)
      return keys.error();
    auto index = natural(entry, "index");
    if (!index)
      return index.error();
    auto symbol = jsonString(entry, "symbol");
    if (!symbol)
      return symbol.error();
    auto digest = jsonString(entry, "contract-digest");
    if (!digest)
      return digest.error();
    if (index.value() != slot++ || symbol.value().empty() || !parseDigest(digest.value()))
      return abi("invalid virtual slot contract");
  }
  if (vptr->isNull() && !contract.get("slots")->array().empty())
    return abi("virtual slots require a vptr");
  return {};
}
Result<Entity> parseEntity(const Json &value) {
  auto keys = rejectUnknownKeys(value, {"id", "identity", "contract", "contract-digest"});
  if (!keys)
    return keys.error();
  Entity out;
  auto id = jsonString(value, "id");
  if (!id)
    return id.error();
  auto digest = jsonString(value, "contract-digest");
  if (!digest)
    return digest.error();
  auto identity = required(value, "identity");
  if (!identity)
    return identity.error();
  auto contract = required(value, "contract");
  if (!contract)
    return contract.error();
  if (!identity.value()->isObject())
    return abi("identity must be an object");
  auto kind = jsonString(*identity.value(), "kind");
  if (!kind)
    return kind.error();
  if (kind.value() == "function")
    out.kind = EntityKind::Function;
  else if (kind.value() == "storage")
    out.kind = EntityKind::Storage;
  else if (kind.value() == "class-layout")
    out.kind = EntityKind::ClassLayout;
  else if (kind.value() == "runtime")
    out.kind = EntityKind::Runtime;
  else
    return abi("unknown entity kind");
  auto identityKeys = rejectUnknownKeys(
      *identity.value(),
      out.kind == EntityKind::Function || out.kind == EntityKind::Runtime
          ? std::vector<std::string_view>{"kind", "package", "module", "owner", "name", "execution",
                                          "params"}
          : std::vector<std::string_view>{"kind", "package", "module", "owner", "name"});
  if (!identityKeys)
    return identityKeys.error();
  for (auto key : {"package", "module", "name"}) {
    auto text = jsonString(*identity.value(), key);
    if (!text)
      return text.error();
    auto valid = validateAbiName(text.value(), key);
    if (!valid)
      return valid.error();
  }
  auto owner = required(*identity.value(), "owner");
  if (!owner)
    return owner.error();
  if (!owner.value()->isNull() && !owner.value()->isString())
    return abi("entity owner must be name or null");
  if (owner.value()->isString()) {
    auto valid = validateAbiName(owner.value()->string(), "entity owner");
    if (!valid)
      return valid.error();
  }
  if (out.kind == EntityKind::Function || identity.value()->get("execution") ||
      identity.value()->get("params")) {
    auto execution = jsonString(*identity.value(), "execution");
    if (!execution)
      return execution.error();
    auto params = required(*identity.value(), "params");
    if (!params)
      return params.error();
    if (!params.value()->isArray())
      return abi("identity params must be an array");
  }
  if (out.kind == EntityKind::Function) {
    auto ce = contract.value()->get("execution"), cp = contract.value()->get("params");
    if (!ce || !cp || firstDifference(*ce, *identity.value()->get("execution")) ||
        firstDifference(*cp, *identity.value()->get("params")))
      return abi("identity and contract signature disagree");
  }
  auto valid = validateContract(out.kind, *contract.value());
  if (!valid)
    return valid.error();
  auto expected = identityDigest(*identity.value());
  if (!expected)
    return expected.error();
  auto cd = identityDigest(*contract.value());
  if (!cd)
    return cd.error();
  if (id.value() != expected.value() || digest.value() != cd.value())
    return abi("entity identity or contract digest mismatch");
  out.id = id.value();
  out.contractDigest = digest.value();
  out.identity = *identity.value();
  out.contract = *contract.value();
  if (out.kind != EntityKind::ClassLayout)
    out.symbol = out.contract.get("symbol")->string();
  return out;
}
} // namespace nvld::nova
