#include "nvld/nova/Physical.h"
#include <set>
namespace nvld::nova {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-ABI", message, FailureClass::Input, Phase::Abi);
}
Result<void> value(const Json &row, const std::string &path) {
  auto keys = rejectUnknownKeys(row, {"type", "attributes"});
  if (!keys)
    return bad("invalid physical lowering at " + path);
  auto type = row.get("type"), attributes = row.get("attributes");
  if (!type || !attributes || !attributes->isArray())
    return bad("physical type and attribute array required at " + path);
  auto valid = validateAbiType(*type);
  if (!valid)
    return valid;
  if (attributes->array().size() > 4096)
    return bad("physical attribute budget exceeded at " + path);
  std::set<std::string> seen;
  for (const auto &attribute : attributes->array()) {
    if (attribute.isString()) {
      valid = validateAbiName(attribute.string(), "physical attribute");
      if (!valid)
        return valid;
    } else if (!attribute.isObject() || attribute.object().empty())
      return bad("physical attribute must be a name or non-empty descriptor at " + path);
    auto canonical = canonicalJson(attribute);
    if (!canonical)
      return canonical.error();
    if (!seen.insert(canonical.value()).second)
      return bad("duplicate physical attribute at " + path);
  }
  return {};
}
} // namespace
Result<void> validateAbiName(std::string_view name, std::string_view field) {
  if (name.empty() || name.find('\0') != std::string_view::npos)
    return bad(std::string(field) + " must be nonempty and NUL-free");
  return {};
}
Result<void> validateAbiType(const Json &type) {
  if (type.isString())
    return validateAbiName(type.string(), "ABI type");
  if (!type.isObject() || type.object().empty())
    return bad("ABI type must be a non-empty name or structural descriptor");
  // Structural nominal/reference/array descriptions belong to the producer.
  // Preserve every field in the contract digest; do not guess a target type.
  auto canonical = canonicalJson(type);
  if (!canonical)
    return canonical.error();
  return {};
}
Result<void> validatePhysicalSignature(const Json &signature) {
  auto keys = rejectUnknownKeys(signature, {"params", "result"});
  if (!keys)
    return bad("unknown physical signature field");
  auto parameters = signature.get("params"), result = signature.get("result");
  if (!parameters || !parameters->isArray() || !result)
    return bad("physical signature requires params and result");
  if (parameters->array().size() > 65536)
    return bad("physical parameter budget exceeded");
  for (size_t i = 0; i < parameters->array().size(); ++i) {
    auto valid = value(parameters->array()[i], "/physical/params/" + std::to_string(i));
    if (!valid)
      return valid;
  }
  return value(*result, "/physical/result");
}
} // namespace nvld::nova
