#include "nvld/driver/Request.h"
#include <algorithm>
#include <map>
#include <set>
namespace nvld {
namespace {
Failure sdkError(std::string message) {
  return fail("NOVA-L-SDK", std::move(message), FailureClass::Request, Phase::Request);
}
Result<FileSpec> sdkFile(const Json &value, const std::filesystem::path &base, InputKind kind) {
  auto keys = rejectUnknownKeys(value, {"path", "digest"});
  if (!keys)
    return keys.error();
  auto p = jsonString(value, "path");
  if (!p)
    return p.error();
  auto path = absolutePath(base, p.value());
  if (!path)
    return path.error();
  auto d = jsonString(value, "digest");
  if (!d)
    return d.error();
  auto digest = parseDigest(d.value());
  if (!digest)
    return digest.error();
  return FileSpec{path.value(), digest.value(), kind,
                  kind == InputKind::Object ? InputRole::Crt : InputRole::Native};
}
Result<const Json::Array *> items(const Json &value, std::string_view name) {
  auto field = required(value, name);
  if (!field)
    return field.error();
  if (!field.value()->isArray())
    return sdkError("expected array: " + std::string(name));
  return &field.value()->array();
}
} // namespace
static Result<SdkRecipe> parseSdkImpl(const Json &value, const std::filesystem::path &directory) {
  if (!directory.is_absolute())
    return sdkError("SDK directory must be absolute");
  auto keys =
      rejectUnknownKeys(value, {"schema", "target", "triple", "runtime-version", "crt-before",
                                "crt-after", "libraries", "provides", "linker-symbols"});
  if (!keys)
    return keys.error();
  auto schema = jsonInteger(value, "schema");
  if (!schema)
    return schema.error();
  if (schema.value() != 1)
    return sdkError("unsupported SDK schema");
  auto triple = jsonString(value, "triple");
  if (!triple)
    return triple.error();
  if (triple.value() != targetTriple)
    return sdkError("unsupported target triple");
  auto t = required(value, "target");
  if (!t)
    return t.error();
  auto target = parseTarget(*t.value());
  if (!target)
    return target.error();
  auto text = jsonString(value, "runtime-version");
  if (!text)
    return text.error();
  auto runtime = parseSemVer(text.value());
  if (!runtime)
    return runtime.error();
  SdkRecipe result;
  result.target = target.value();
  result.runtimeVersion = runtime.value();
  std::set<std::filesystem::path> crtPaths;
  for (auto pair : {std::pair<const char *, std::vector<FileSpec> *>{"crt-before", &result.before},
                    {"crt-after", &result.after}}) {
    auto array = items(value, pair.first);
    if (!array)
      return array.error();
    for (const auto &item : *array.value()) {
      auto file = sdkFile(item, directory, InputKind::Object);
      if (!file)
        return file.error();
      if (!crtPaths.insert(file.value().path).second)
        return sdkError("duplicate CRT object");
      pair.second->push_back(file.value());
    }
  }
  auto libraries = items(value, "libraries");
  if (!libraries)
    return libraries.error();
  std::map<std::filesystem::path, Digest> archiveDigests;
  for (const auto &item : *libraries.value()) {
    ArchiveGroupSpec group;
    if (const auto *members = item.get("group")) {
      keys = rejectUnknownKeys(item, {"group"});
      if (!keys)
        return keys.error();
      if (!members->isArray() || members->array().empty())
        return sdkError("archive group must be nonempty");
      group.grouped = true;
      for (const auto &member : members->array()) {
        auto file = sdkFile(member, directory, InputKind::Archive);
        if (!file)
          return file.error();
        group.archives.push_back(file.value());
      }
    } else {
      auto file = sdkFile(item, directory, InputKind::Archive);
      if (!file)
        return file.error();
      group.archives.push_back(file.value());
    }
    for (const auto &archive : group.archives) {
      auto found = archiveDigests.find(archive.path);
      if (found != archiveDigests.end() && found->second != archive.digest)
        return sdkError("same archive has conflicting digests");
      archiveDigests[archive.path] = archive.digest;
    }
    result.libraries.push_back(std::move(group));
  }
  auto provides = required(value, "provides");
  if (!provides)
    return provides.error();
  if (!provides.value()->isArray())
    return sdkError("provides must be an array");
  result.provides = *provides.value();
  auto boundaries = items(value, "linker-symbols");
  if (!boundaries)
    return boundaries.error();
  std::set<std::string> names;
  for (const auto &item : *boundaries.value()) {
    keys = rejectUnknownKeys(item, {"name", "section", "boundary"});
    if (!keys)
      return keys.error();
    auto name = jsonString(item, "name");
    if (!name)
      return name.error();
    auto section = jsonString(item, "section");
    if (!section)
      return section.error();
    auto end = jsonString(item, "boundary");
    if (!end)
      return end.error();
    if (name.value().empty() || section.value().empty() || !names.insert(name.value()).second ||
        (end.value() != "start" && end.value() != "end"))
      return sdkError("invalid or duplicate boundary recipe");
    if (section.value()[0] == '@' && section.value() != "@elf-header" &&
        section.value() != "@got" && section.value() != "@iplt-relocs" &&
        section.value() != "@bss" && section.value() != "@last-readonly" &&
        section.value() != "@initialized-data" && section.value() != "@image")
      return sdkError("unknown boundary selector");
    result.boundaries.push_back({name.value(), section.value(), end.value() == "end"});
  }
  return result;
}
Result<SdkRecipe> parseSdk(const Json &value, const std::filesystem::path &directory) {
  auto result = parseSdkImpl(value, directory);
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
Result<void> validateSdk(const NormalizedRequest &request, const SdkRecipe &sdk) {
  if (sdk.target.profile != request.target.profile || sdk.target.abi != request.abi ||
      sdk.target.runtime.family != request.runtime.family)
    return sdkError("SDK target or ABI mismatch");
  if (compare(sdk.runtimeVersion, request.runtime.minimum) < 0 ||
      compare(sdk.runtimeVersion, request.target.runtime.minimum) < 0 ||
      compare(sdk.runtimeVersion, sdk.target.runtime.minimum) < 0)
    return sdkError("SDK Runtime is too old");
  if (compare(sdk.target.minimumOs, request.target.minimumOs) > 0)
    return sdkError("SDK requires a newer deployment kernel");
  if (compare(sdk.target.minimumLibc, request.target.minimumLibc) < 0)
    return sdkError("SDK libc does not meet request minimum");
  for (const auto &feature : sdk.target.cpuFeatures)
    if (std::find(request.target.cpuFeatures.begin(), request.target.cpuFeatures.end(), feature) ==
            request.target.cpuFeatures.end() &&
        feature != "sse2" && feature != "x86-64-v1")
      return sdkError("SDK requires unavailable CPU feature");
  auto check = [&](const FileSpec &file) -> Result<void> {
    if (file.path == request.output)
      return sdkError("output path aliases SDK input");
    return {};
  };
  for (const auto &file : sdk.before) {
    auto r = check(file);
    if (!r)
      return r.error();
  }
  for (const auto &file : sdk.after) {
    auto r = check(file);
    if (!r)
      return r.error();
  }
  for (const auto &group : sdk.libraries)
    for (const auto &file : group.archives) {
      auto r = check(file);
      if (!r)
        return r.error();
    }
  return {};
}
} // namespace nvld
