#include "nvld/driver/Request.h"
#include "nvld/support/Io.h"
#include <algorithm>
#include <set>
namespace nvld {
namespace {
Failure schema(std::string message) {
  return fail("NOVA-L-LINK-REQUEST", std::move(message), FailureClass::Request, Phase::Request);
}
Result<const Json::Array *> arrayField(const Json &object, std::string_view key) {
  auto r = required(object, key);
  if (!r)
    return r.error();
  if (!r.value()->isArray())
    return schema("expected array: " + std::string(key));
  return &r.value()->array();
}
Result<SemVer> version(std::string text) {
  if (std::count(text.begin(), text.end(), '.') == 1)
    text += ".0";
  return parseSemVer(text);
}
Result<FileSpec> fileSpec(const Json &value, const std::filesystem::path &directory, InputKind kind,
                          InputRole role, bool withKind = false) {
  auto keys =
      rejectUnknownKeys(value, withKind ? std::vector<std::string_view>{"path", "digest", "kind"}
                                        : std::vector<std::string_view>{"path", "digest"});
  if (!keys)
    return keys.error();
  auto p = jsonString(value, "path");
  if (!p)
    return p.error();
  auto path = absolutePath(directory, p.value());
  if (!path)
    return path.error();
  auto d = jsonString(value, "digest");
  if (!d)
    return d.error();
  auto digest = parseDigest(d.value());
  if (!digest)
    return digest.error();
  if (withKind) {
    auto k = jsonString(value, "kind");
    if (!k)
      return k.error();
    if (k.value() != "object")
      return schema("request inputs must be object files");
  }
  return FileSpec{path.value(), digest.value(), kind, role};
}
Result<uint64_t> positiveOption(const Json &v, std::string_view key, uint64_t fallback,
                                bool allowZero = false) {
  auto p = v.get(key);
  if (!p)
    return fallback;
  if (!p->isInteger() || p->integer() < 0 || (!allowZero && p->integer() == 0))
    return schema("invalid numeric option: " + std::string(key));
  return static_cast<uint64_t>(p->integer());
}
Result<OptimizationOptions> options(const Json *value, const std::filesystem::path &base) {
  OptimizationOptions result;
  if (!value)
    return result;
  auto valid = rejectUnknownKeys(*value, {"alignment-scan", "resolution-cache", "startup-order"});
  if (!valid)
    return valid.error();
  if (const auto *scan = value->get("alignment-scan")) {
    valid = rejectUnknownKeys(*scan, {"mode", "block-size", "min-sections"});
    if (!valid)
      return valid.error();
    auto mode = jsonString(*scan, "mode");
    if (!mode)
      return mode.error();
    if (mode.value() == "off")
      result.scan = ScanMode::Off;
    else if (mode.value() == "on")
      result.scan = ScanMode::On;
    else if (mode.value() != "auto")
      return schema("unknown alignment scan mode");
    auto block = positiveOption(*scan, "block-size", 4096);
    if (!block)
      return block.error();
    auto minimum = positiveOption(*scan, "min-sections", 16384);
    if (!minimum)
      return minimum.error();
    if (block.value() > UINT32_MAX || minimum.value() > UINT32_MAX)
      return schema("scan option exceeds supported range");
    result.blockSize = static_cast<uint32_t>(block.value());
    result.minSections = static_cast<uint32_t>(minimum.value());
  }
  if (const auto *cache = value->get("resolution-cache")) {
    valid = rejectUnknownKeys(*cache, {"mode", "directory"});
    if (!valid)
      return valid.error();
    auto mode = jsonString(*cache, "mode");
    if (!mode)
      return mode.error();
    if (mode.value() == "off")
      result.cache = CacheMode::Off;
    else if (mode.value() == "read-only")
      result.cache = CacheMode::ReadOnly;
    else if (mode.value() == "read-write")
      result.cache = CacheMode::ReadWrite;
    else if (mode.value() == "refresh")
      result.cache = CacheMode::Refresh;
    else
      return schema("unknown cache mode");
    if (result.cache != CacheMode::Off || cache->get("directory")) {
      auto d = jsonString(*cache, "directory");
      if (!d)
        return d.error();
      auto path = absolutePath(base, d.value());
      if (!path)
        return path.error();
      result.cacheDirectory = path.value();
    }
  }
  if (const auto *startup = value->get("startup-order")) {
    valid = rejectUnknownKeys(
        *startup, {"mode", "profile", "candidate-budget", "lambda", "mu", "max-growth-bytes"});
    if (!valid)
      return valid.error();
    auto mode = jsonString(*startup, "mode");
    if (!mode)
      return mode.error();
    if (mode.value() != "off" && mode.value() != "joint")
      return schema("unknown startup ordering mode");
    if (mode.value() == "joint") {
      auto p = required(*startup, "profile");
      if (!p)
        return p.error();
      auto spec = fileSpec(*p.value(), base, InputKind::Object, InputRole::Native);
      if (!spec)
        return spec.error();
      result.profile = spec.value();
    }
    auto budget = positiveOption(*startup, "candidate-budget", 4096);
    if (!budget)
      return budget.error();
    if (budget.value() > UINT32_MAX)
      return schema("candidate budget out of range");
    result.candidateBudget = static_cast<uint32_t>(budget.value());
    auto l = positiveOption(*startup, "lambda", 1, true);
    if (!l)
      return l.error();
    result.lambda = l.value();
    auto m = positiveOption(*startup, "mu", 0, true);
    if (!m)
      return m.error();
    result.mu = m.value();
    auto g = positiveOption(*startup, "max-growth-bytes", 65536, true);
    if (!g)
      return g.error();
    result.maxGrowthBytes = g.value();
  }
  return result;
}
} // namespace
Result<RuntimeRequirement> parseRuntime(const Json &value) {
  auto keys = rejectUnknownKeys(value, {"family", "minimum-version"});
  if (!keys)
    return keys.error();
  auto family = jsonString(value, "family");
  if (!family)
    return family.error();
  if (family.value() != runtimeFamily)
    return schema("unsupported Runtime family");
  auto text = jsonString(value, "minimum-version");
  if (!text)
    return text.error();
  auto v = parseSemVer(text.value());
  if (!v)
    return v.error();
  return RuntimeRequirement{family.value(), v.value()};
}
Result<TargetDescriptor> parseTarget(const Json &value) {
  auto keys = rejectUnknownKeys(value, {"profile", "os", "arch", "environment", "cpu-features",
                                        "minimum-os", "minimum-libc", "abi", "runtime"});
  if (!keys)
    return keys.error();
  TargetDescriptor result;
  for (auto pair : {std::pair<const char *, std::string *>{"profile", &result.profile},
                    {"os", &result.os},
                    {"arch", &result.arch},
                    {"environment", &result.environment},
                    {"abi", &result.abi}}) {
    auto s = jsonString(value, pair.first);
    if (!s)
      return s.error();
    *pair.second = s.value();
  }
  if (result.profile != "x86_64-linux-gnu" || result.os != "linux" || result.arch != "x86_64" ||
      result.environment != "gnu" || result.abi != novaAbi)
    return schema("unsupported target or Nova ABI");
  auto features = arrayField(value, "cpu-features");
  if (!features)
    return features.error();
  std::set<std::string> seen;
  for (const auto &feature : *features.value()) {
    if (!feature.isString() || !seen.insert(feature.string()).second)
      return schema("invalid or duplicate CPU feature");
    if (feature.string() != "sse2" && feature.string() != "x86-64-v1")
      return schema("CPU feature is outside current baseline");
    result.cpuFeatures.push_back(feature.string());
  }
  auto os = jsonString(value, "minimum-os");
  if (!os)
    return os.error();
  auto ov = version(os.value());
  if (!ov)
    return ov.error();
  result.minimumOs = ov.value();
  auto libc = jsonString(value, "minimum-libc");
  if (!libc)
    return libc.error();
  auto lv = version(libc.value());
  if (!lv)
    return lv.error();
  result.minimumLibc = lv.value();
  auto runtime = required(value, "runtime");
  if (!runtime)
    return runtime.error();
  auto rv = parseRuntime(*runtime.value());
  if (!rv)
    return rv.error();
  result.runtime = rv.value();
  return result;
}
static Result<NormalizedRequest> normalizeRequestImpl(const Json &value) {
  auto keys = rejectUnknownKeys(value, {"schema", "request-id", "operation", "requires", "base-dir",
                                        "target", "product-kind", "abi", "runtime", "inputs",
                                        "exports", "outputs", "extensions"});
  if (!keys)
    return keys.error();
  auto schemaVersion = jsonInteger(value, "schema");
  if (!schemaVersion)
    return schemaVersion.error();
  if (schemaVersion.value() != 1)
    return schema("unsupported request schema");
  auto id = jsonString(value, "request-id");
  if (!id)
    return id.error();
  if (id.value().empty())
    return schema("empty request id");
  auto operation = jsonString(value, "operation");
  if (!operation)
    return operation.error();
  auto product = jsonString(value, "product-kind");
  if (!product)
    return product.error();
  if (operation.value() != "link" || product.value() != "executable")
    return schema("only executable linking is supported");
  auto requirements = arrayField(value, "requires");
  if (!requirements)
    return requirements.error();
  std::set<std::string>
    requires;
  for (const auto &item : *requirements.value()) {
    if (!item.isString() || !requires.insert(item.string()).second)
      return schema("invalid required capability");
    if (item.string() != "nvc-2.0-static-link" && item.string() != "nvld-align-scan-v1" &&
        item.string() != "nvld-resolution-certificate-v1" &&
        item.string() != "nvld-joint-startup-order-v1")
      return schema("unknown required capability: " + item.string());
  }
  if (!requires.count("nvc-2.0-static-link"))
    return schema("static link extension must be required");
  NormalizedRequest result;
  result.requestId = id.value();
  auto base = jsonString(value, "base-dir");
  if (!base)
    return base.error();
  result.baseDirectory = base.value();
  if (!result.baseDirectory.is_absolute() || base.value().find('\0') != std::string::npos)
    return schema("base-dir must be absolute");
  result.baseDirectory = result.baseDirectory.lexically_normal();
  auto target = required(value, "target");
  if (!target)
    return target.error();
  auto t = parseTarget(*target.value());
  if (!t)
    return t.error();
  result.target = t.value();
  auto abi = jsonString(value, "abi");
  if (!abi)
    return abi.error();
  if (abi.value() != novaAbi || abi.value() != result.target.abi)
    return schema("request and target ABI disagree");
  result.abi = abi.value();
  auto runtime = required(value, "runtime");
  if (!runtime)
    return runtime.error();
  auto r = parseRuntime(*runtime.value());
  if (!r)
    return r.error();
  if (compare(r.value().minimum, result.target.runtime.minimum) != 0)
    return schema("request and target Runtime requirements disagree");
  result.runtime = r.value();
  auto ext = required(value, "extensions");
  if (!ext)
    return ext.error();
  if (!ext.value()->isObject())
    return schema("extensions must be an object");
  auto local = required(*ext.value(), "nvc-2.0-static-link");
  if (!local)
    return local.error();
  keys = rejectUnknownKeys(*local.value(), {"sdk", "root-package", "roles", "optimizations"});
  if (!keys)
    return keys.error();
  auto root = jsonString(*local.value(), "root-package");
  if (!root)
    return root.error();
  if (root.value().empty() || root.value().find('\0') != std::string::npos)
    return schema("empty root package");
  result.rootPackage = root.value();
  auto sdk = required(*local.value(), "sdk");
  if (!sdk)
    return sdk.error();
  auto sdkFile = fileSpec(*sdk.value(), result.baseDirectory, InputKind::Object, InputRole::Native);
  if (!sdkFile)
    return sdkFile.error();
  result.sdk = sdkFile.value();
  auto opt = options(local.value()->get("optimizations"), result.baseDirectory);
  if (!opt)
    return opt.error();
  result.optimizations = opt.value();
  auto inputs = arrayField(value, "inputs");
  if (!inputs)
    return inputs.error();
  auto roles = arrayField(*local.value(), "roles");
  if (!roles)
    return roles.error();
  if (inputs.value()->size() != roles.value()->size() || inputs.value()->empty())
    return schema("roles must correspond to nonempty inputs");
  std::set<std::filesystem::path> paths;
  bool application = false;
  for (size_t i = 0; i < inputs.value()->size(); ++i) {
    const auto &role = (*roles.value())[i];
    if (!role.isString())
      return schema("role must be a string");
    InputRole kind;
    if (role.string() == "application") {
      kind = InputRole::Application;
      application = true;
    } else if (role.string() == "package")
      kind = InputRole::Package;
    else if (role.string() == "native")
      kind = InputRole::Native;
    else
      return schema("unknown input role");
    auto file = fileSpec((*inputs.value())[i], result.baseDirectory, InputKind::Object, kind, true);
    if (!file)
      return file.error();
    if (!paths.insert(file.value().path).second)
      return schema("duplicate object path");
    result.inputs.push_back(file.value());
  }
  if (!application)
    return schema("executable requires an application object");
  auto exports = arrayField(value, "exports");
  if (!exports)
    return exports.error();
  if (!exports.value()->empty())
    return schema("explicit exports are unsupported for this static executable profile");
  auto outputs = required(value, "outputs");
  if (!outputs)
    return outputs.error();
  keys = rejectUnknownKeys(*outputs.value(), {"primary"});
  if (!keys)
    return keys.error();
  auto output = jsonString(*outputs.value(), "primary");
  if (!output)
    return output.error();
  auto path = absolutePath(result.baseDirectory, output.value());
  if (!path)
    return path.error();
  result.output = path.value();
  if (paths.count(result.output) || result.output == result.sdk.path ||
      (result.optimizations.profile && result.output == result.optimizations.profile->path))
    return schema("output aliases an input path");
  return result;
}
Result<NormalizedRequest> normalizeRequest(const Json &value) {
  auto result = normalizeRequestImpl(value);
  if (!result) {
    auto error = result.error();
    if (error.category != FailureClass::Resource)
      error.category = FailureClass::Request;
    for (auto &d : error.diagnostics)
      d.phase = Phase::Request;
    return error;
  }
  return result;
}
static Result<LoadedRequest> loadRequestImpl(const Json &json, InputProvider *provider) {
  auto request = normalizeRequest(json);
  if (!request)
    return request.error();
  auto sdkFile = readInput(provider, request.value().sdk.path, 64 * 1024 * 1024);
  if (!sdkFile)
    return sdkFile.error();
  if (sdkFile.value().digest != request.value().sdk.digest)
    return schema("SDK descriptor digest mismatch");
  auto sdkJson = parseJson(Bytes(sdkFile.value().bytes).text());
  if (!sdkJson)
    return sdkJson.error();
  auto sdk = parseSdk(sdkJson.value(), request.value().sdk.path.parent_path());
  if (!sdk)
    return sdk.error();
  auto valid = validateSdk(request.value(), sdk.value());
  if (!valid)
    return valid.error();
  return LoadedRequest{
      std::move(request.value()), std::move(sdk.value()), std::move(sdkFile.value()), {}};
}
Result<LoadedRequest> loadRequestJson(const Json &value, InputProvider *provider) {
  auto result = loadRequestImpl(value, provider);
  if (!result) {
    auto error = result.error();
    if (error.category != FailureClass::Resource)
      error.category = FailureClass::Request;
    for (auto &d : error.diagnostics)
      d.phase = Phase::Request;
    return error;
  }
  return result;
}
Result<LoadedRequest> loadRequest(const std::filesystem::path &path) {
  auto file = readFile(path, 16 * 1024 * 1024);
  auto requestError = [](Failure error) {
    if (error.category != FailureClass::Resource)
      error.category = FailureClass::Request;
    for (auto &diagnostic : error.diagnostics)
      diagnostic.phase = Phase::Request;
    return error;
  };
  if (!file)
    return requestError(file.error());
  auto json = parseJson(Bytes(file.value().bytes).text());
  if (!json)
    return requestError(json.error());
  auto request = loadRequestJson(json.value());
  if (!request)
    return request.error();
  request.value().requestSnapshot = std::move(file.value());
  return request;
}
Json diagnosticJson(const Diagnostic &d) {
  Json::Object object{{"code", Json(d.code)},
                      {"severity", Json(d.severity == Severity::Error ? "error" : "warning")},
                      {"message", Json(d.message)}};
  if (!d.origin.path.empty())
    object.emplace_back("object", Json(d.origin.path));
  if (!d.origin.symbol.empty())
    object.emplace_back("symbol", Json(d.origin.symbol));
  if (d.origin.offset)
    object.emplace_back("offset", Json(std::to_string(*d.origin.offset)));
  if (d.location) {
    auto point = [](const SourcePoint &p) {
      return Json(Json::Object{{"byte", Json(static_cast<int64_t>(p.byte))},
                               {"line", Json(static_cast<int64_t>(p.line))},
                               {"column", Json(static_cast<int64_t>(p.column))}});
    };
    object.emplace_back("location", Json(Json::Object{{"path", Json(d.location->path)},
                                                      {"start", point(d.location->start)},
                                                      {"end", point(d.location->end)}}));
  }
  return Json(std::move(object));
}
Json failureResponse(const Failure &error, const std::optional<std::string> &id) {
  Json::Array diagnostics;
  for (const auto &d : error.diagnostics)
    diagnostics.push_back(diagnosticJson(d));
  return Json(Json::Object{{"schema", Json(int64_t(1))},
                           {"request-id", id ? Json(*id) : Json()},
                           {"status", Json("error")},
                           {"diagnostics", Json(std::move(diagnostics))},
                           {"outputs", Json(Json::Array{})}});
}
} // namespace nvld
