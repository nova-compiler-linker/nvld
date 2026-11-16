#include "nvld/nova/Record.h"
#include <set>
namespace nvld::nova {
namespace {
Failure abi(std::string message) {
  return fail("NOVA-L-ABI", std::move(message), FailureClass::Input, Phase::Abi);
}
Result<std::optional<SourceLocation>> sourceLocation(const Json &value) {
  if (value.isNull())
    return std::optional<SourceLocation>{};
  auto keys = rejectUnknownKeys(value, {"path", "start", "end"});
  if (!keys)
    return keys.error();
  auto path = jsonString(value, "path");
  if (!path)
    return path.error();
  if (path.value().empty() || path.value().find('\0') != std::string::npos)
    return abi("invalid source location path");
  SourceLocation result;
  result.path = path.value();
  for (auto item :
       {std::pair<const char *, SourcePoint *>{"start", &result.start}, {"end", &result.end}}) {
    auto point = required(value, item.first);
    if (!point)
      return point.error();
    keys = rejectUnknownKeys(*point.value(), {"byte", "line", "column"});
    if (!keys)
      return keys.error();
    auto byte = jsonInteger(*point.value(), "byte"), line = jsonInteger(*point.value(), "line"),
         column = jsonInteger(*point.value(), "column");
    if (!byte)
      return byte.error();
    if (!line)
      return line.error();
    if (!column)
      return column.error();
    if (byte.value() < 0 || line.value() < 1 || column.value() < 1)
      return abi("invalid source point");
    *item.second = {static_cast<uint64_t>(byte.value()), static_cast<uint64_t>(line.value()),
                    static_cast<uint64_t>(column.value())};
  }
  if (result.end.byte < result.start.byte || result.end.line < result.start.line ||
      (result.end.line == result.start.line && result.end.column < result.start.column) ||
      (result.end.byte == result.start.byte &&
       (result.end.line != result.start.line || result.end.column != result.start.column)))
    return abi("reversed/inconsistent source range");
  return std::optional<SourceLocation>(std::move(result));
}
Result<Record> parseImpl(const Json &value) {
  auto keys = rejectUnknownKeys(value, {"schema", "requires", "abi", "target", "runtime", "package",
                                        "series", "variant", "interface-digests", "provides",
                                        "needs", "initialization", "extensions"});
  if (!keys)
    return keys.error();
  auto schema = jsonInteger(value, "schema");
  if (!schema)
    return schema.error();
  auto abiName = jsonString(value, "abi");
  if (!abiName)
    return abiName.error();
  auto series = jsonString(value, "series");
  if (!series)
    return series.error();
  auto variant = jsonString(value, "variant");
  if (!variant)
    return variant.error();
  if (schema.value() != 1 || abiName.value() != novaAbi || series.value() != "v1" ||
      variant.value() != "default")
    return abi("unsupported Nova ABI record family");
  auto
    requires
  = required(value, "requires");
  if (!requires)
  return
    requires
      .error();
  if (!requires.value()->isArray())
    return abi("requires must be an array");
  std::set<std::string> seen;
  for (const auto &r : requires.value()->array()) {
    if (!r.isString() || !seen.insert(r.string()).second || r.string() != "nvc-2.0-static-link")
      return abi("unknown or duplicate record capability");
  }
  if (!seen.count("nvc-2.0-static-link"))
    return abi("record must require Nova static-link capability");
  Record out;
  auto target = required(value, "target");
  if (!target)
    return target.error();
  auto t = parseTarget(*target.value());
  if (!t)
    return t.error();
  out.target = t.value();
  auto runtime = required(value, "runtime");
  if (!runtime)
    return runtime.error();
  auto rt = parseRuntime(*runtime.value());
  if (!rt)
    return rt.error();
  out.runtime = rt.value();
  if (compare(out.runtime.minimum, out.target.runtime.minimum) != 0)
    return abi("record and target Runtime requirements disagree");
  auto package = required(value, "package");
  if (!package)
    return package.error();
  keys = rejectUnknownKeys(*package.value(), {"origin", "namespace", "name", "version"});
  if (!keys)
    return keys.error();
  auto name = jsonString(*package.value(), "name");
  if (!name)
    return name.error();
  auto version = jsonString(*package.value(), "version");
  if (!version)
    return version.error();
  auto ns = jsonString(*package.value(), "namespace");
  if (!ns)
    return ns.error();
  auto origin = required(*package.value(), "origin");
  if (!origin)
    return origin.error();
  if (name.value().empty() || (!origin.value()->isString() && !origin.value()->isObject()))
    return abi("invalid package identity");
  auto v = parseSemVer(version.value());
  if (!v)
    return v.error();
  auto pi = identityDigest(*package.value());
  if (!pi)
    return pi.error();
  out.packageName = name.value();
  out.packageVersion = v.value();
  out.packageIdentity = pi.value();
  auto interfaces = required(value, "interface-digests");
  if (!interfaces)
    return interfaces.error();
  if (!interfaces.value()->isArray())
    return abi("interface-digests must be an array");
  for (const auto &d : interfaces.value()->array())
    if (!d.isString() || !parseDigest(d.string()))
      return abi("invalid interface digest");
  auto init = required(value, "initialization");
  if (!init)
    return init.error();
  if (!init.value()->isArray() || !init.value()->array().empty())
    return abi("custom module initialization is unsupported");
  auto extensions = required(value, "extensions");
  if (!extensions)
    return extensions.error();
  auto ext = required(*extensions.value(), "nvc-2.0-static-link");
  if (!ext)
    return ext.error();
  keys = rejectUnknownKeys(
      *ext.value(), {"semantic-baseline", "triple", "data-layout", "module", "entry", "uses"});
  if (!keys)
    return keys.error();
  auto baseline = jsonString(*ext.value(), "semantic-baseline");
  if (!baseline)
    return baseline.error();
  auto triple = jsonString(*ext.value(), "triple");
  if (!triple)
    return triple.error();
  auto layout = jsonString(*ext.value(), "data-layout");
  if (!layout)
    return layout.error();
  auto module = jsonString(*ext.value(), "module");
  if (!module)
    return module.error();
  if (baseline.value() != "nova-2.0-2026-10-15" || triple.value() != targetTriple ||
      layout.value() != "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128" ||
      module.value().empty())
    return abi("incompatible Nova producer baseline, layout or module");
  out.module = module.value();
  for (auto pair : {std::pair<const char *, std::vector<Entity> *>{"provides", &out.provides},
                    {"needs", &out.needs}}) {
    auto array = required(value, pair.first);
    if (!array)
      return array.error();
    if (!array.value()->isArray())
      return abi("entity list must be an array");
    std::set<std::string> ids;
    for (const auto &item : array.value()->array()) {
      auto entity = parseEntity(item);
      if (!entity)
        return entity.error();
      if (!ids.insert(entity.value().id).second)
        return abi("duplicate entity in ABI record");
      if (std::string(pair.first) == "provides" &&
          (entity.value().identity.get("package")->string() != out.packageName ||
           entity.value().identity.get("module")->string() != out.module))
        return abi("provided entity does not belong to the declaring module");
      pair.second->push_back(std::move(entity.value()));
    }
  }
  auto entry = required(*ext.value(), "entry");
  if (!entry)
    return entry.error();
  if (!entry.value()->isNull()) {
    const auto &e = *entry.value();
    keys = rejectUnknownKeys(e, {"id", "symbol", "execution", "params", "result", "c-adapter"});
    if (!keys)
      return keys.error();
    Entry en;
    auto id = jsonString(e, "id");
    if (!id)
      return id.error();
    auto symbol = jsonString(e, "symbol");
    if (!symbol)
      return symbol.error();
    auto execution = jsonString(e, "execution");
    if (!execution)
      return execution.error();
    auto params = required(e, "params");
    if (!params)
      return params.error();
    auto result = required(e, "result");
    if (!result)
      return result.error();
    auto adapter = required(e, "c-adapter");
    if (!adapter)
      return adapter.error();
    if (!parseDigest(id.value()) || symbol.value().empty() || !params.value()->isArray() ||
        (!adapter.value()->isNull() && !adapter.value()->isString()))
      return abi("invalid entry description");
    en.id = id.value();
    en.symbol = symbol.value();
    en.execution = execution.value();
    en.params = *params.value();
    en.result = *result.value();
    if (adapter.value()->isString())
      en.adapter = adapter.value()->string();
    out.entry = std::move(en);
  }
  if (const auto *uses = ext.value()->get("uses")) {
    if (!uses->isArray())
      return abi("uses must be an array");
    std::set<std::string> needIds;
    for (const auto &need : out.needs)
      needIds.insert(need.id);
    for (const auto &item : uses->array()) {
      keys = rejectUnknownKeys(item, {"id", "operation", "member", "location"});
      if (!keys)
        return keys.error();
      auto id = jsonString(item, "id");
      if (!id)
        return id.error();
      auto operation = jsonString(item, "operation");
      if (!operation)
        return operation.error();
      auto member = required(item, "member");
      if (!member)
        return member.error();
      auto location = required(item, "location");
      if (!location)
        return location.error();
      if (!needIds.count(id.value()) ||
          (operation.value() != "field-access" && operation.value() != "virtual-call" &&
           operation.value() != "allocation" && operation.value() != "direct-call" &&
           operation.value() != "storage-access"))
        return abi("use evidence does not identify a valid need/operation");
      auto decodedLocation = sourceLocation(*location.value());
      if (!decodedLocation)
        return decodedLocation.error();
      out.uses.push_back(
          {id.value(), operation.value(), *member.value(), std::move(decodedLocation.value())});
    }
  }
  out.payload = value;
  return out;
}
} // namespace
Result<Record> parseRecord(const Json &value) {
  auto result = parseImpl(value);
  if (!result) {
    auto error = result.error();
    if (error.category != FailureClass::Resource)
      error.category = FailureClass::Input;
    for (auto &d : error.diagnostics) {
      d.phase = Phase::Abi;
      d.code = "NOVA-L-ABI";
    }
    return error;
  }
  return result;
}
Result<Record> decodeRecord(Bytes bytes) {
  auto frame = decodeFrame(bytes, "NOVAABI1");
  if (!frame) {
    auto error = frame.error();
    if (error.category != FailureClass::Resource)
      error.category = FailureClass::Input;
    for (auto &d : error.diagnostics) {
      d.phase = Phase::Abi;
      d.code = "NOVA-L-ABI";
    }
    return error;
  }
  return parseRecord(frame.value());
}
} // namespace nvld::nova
