#include "nvld/driver/SdkBind.h"
#include "nvld/input/Archive.h"
#include "nvld/input/Elf.h"
#include "nvld/nova/Record.h"
#include <set>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-SDK-BIND", message, FailureClass::Request, Phase::Request);
}
Result<const Json::Array *> array(const Json &value, std::string_view name) {
  auto row = value.get(name);
  if (!row || !row->isArray())
    return bad("expected array " + std::string(name));
  return &row->array();
}
class Binder {
  const Json &value_;
  const std::filesystem::path &base_, &output_;
  InputStore store_;
  const InputStore *protected_;
  std::set<std::filesystem::path> archives_;
  Result<Json> file(const Json &value, InputKind kind) {
    auto keys = rejectUnknownKeys(value, {"path", "digest"});
    auto name = jsonString(value, "path");
    if (!keys || !name)
      return bad("invalid SDK file template");
    auto path = absolutePath(base_, name.value());
    if (!path)
      return path.error();
    auto bytes = readFile(path.value());
    if (!bytes)
      return bytes.error();
    auto digest = bytes.value().digest;
    auto snapshot = store_.adopt(std::move(bytes.value()));
    if (!snapshot)
      return snapshot.error();
    const auto &data = store_.get(snapshot.value()).contents;
    if (kind == InputKind::Object) {
      auto object = elf::readObject(Bytes(data.bytes));
      if (!object)
        return object.error().withOrigin({path.value().string(), {}, {}, {}});
    } else {
      auto archive = readArchive(Bytes(data.bytes));
      if (!archive)
        return archive.error().withOrigin({path.value().string(), {}, {}, {}});
      archives_.insert(path.value());
    }
    return Json(Json::Object{{"path", Json(path.value().string())},
                             {"digest", Json(digestString(digest))}});
  }
  Result<Json> files(const Json &value, std::string_view key) {
    auto rows = array(value, key);
    if (!rows)
      return rows.error();
    Json::Array output;
    for (const auto &row : *rows.value()) {
      auto bound = file(row, InputKind::Object);
      if (!bound)
        return bound.error();
      output.push_back(std::move(bound.value()));
    }
    return Json(std::move(output));
  }
  Result<Json> libraries() {
    auto rows = array(value_, "libraries");
    if (!rows)
      return rows.error();
    Json::Array output;
    for (const auto &row : *rows.value()) {
      if (auto group = row.get("group")) {
        auto keys = rejectUnknownKeys(row, {"group"});
        if (!keys || !group->isArray() || group->array().empty())
          return bad("invalid SDK archive group template");
        Json::Array archives;
        for (const auto &archive : group->array()) {
          auto bound = file(archive, InputKind::Archive);
          if (!bound)
            return bound.error();
          archives.push_back(std::move(bound.value()));
        }
        output.emplace_back(Json::Object{{"group", Json(std::move(archives))}});
      } else {
        auto bound = file(row, InputKind::Archive);
        if (!bound)
          return bound.error();
        output.push_back(std::move(bound.value()));
      }
    }
    return Json(std::move(output));
  }
  Result<Json> provides() {
    auto rows = array(value_, "provides");
    if (!rows)
      return rows.error();
    Json::Array output;
    for (const auto &row : *rows.value()) {
      if (!row.isObject())
        return bad("SDK provides item must be an entity");
      Json::Object fields, entityFields;
      const auto *archive = row.get("archive"), *intrinsic = row.get("intrinsic");
      if (bool(archive) == bool(intrinsic))
        return bad("SDK entity requires one binding kind");
      for (const auto &field : row.object()) {
        if (field.first == "archive") {
          if (!field.second.isString())
            return bad("SDK archive binding must be a path");
          auto path = absolutePath(base_, field.second.string());
          if (!path)
            return path.error();
          if (!archives_.count(path.value()))
            return bad("SDK entity refers to an undeclared archive");
          fields.emplace_back("archive", Json(path.value().string()));
        } else
          fields.push_back(field);
        if (field.first != "archive" && field.first != "intrinsic")
          entityFields.push_back(field);
      }
      auto entity = nova::parseEntity(Json(std::move(entityFields)));
      if (!entity)
        return entity.error();
      if (intrinsic && ((!intrinsic->isBool() || !intrinsic->boolean()) &&
                        (!intrinsic->isString() || intrinsic->string().empty())))
        return bad("invalid SDK intrinsic binding");
      output.emplace_back(std::move(fields));
    }
    return Json(std::move(output));
  }

public:
  Binder(const Json &value, const std::filesystem::path &base, const std::filesystem::path &output,
         const InputStore *protectedInputs)
      : value_(value), base_(base), output_(output), protected_(protectedInputs) {}
  Result<Json> run() {
    if (!base_.is_absolute() || !output_.is_absolute())
      return bad("SDK template and output paths must be absolute");
    auto keys =
        rejectUnknownKeys(value_, {"schema", "target", "triple", "runtime-version", "crt-before",
                                   "crt-after", "libraries", "provides", "linker-symbols"});
    if (!keys)
      return keys.error();
    auto before = files(value_, "crt-before"), after = files(value_, "crt-after");
    if (!before)
      return before.error();
    if (!after)
      return after.error();
    auto archives = libraries();
    if (!archives)
      return archives.error();
    auto entities = provides();
    if (!entities)
      return entities.error();
    Json::Object fields;
    for (const auto &field : value_.object()) {
      if (field.first == "crt-before")
        fields.emplace_back(field.first, before.value());
      else if (field.first == "crt-after")
        fields.emplace_back(field.first, after.value());
      else if (field.first == "libraries")
        fields.emplace_back(field.first, archives.value());
      else if (field.first == "provides")
        fields.emplace_back(field.first, entities.value());
      else
        fields.push_back(field);
    }
    Json bound(std::move(fields));
    auto sdk = parseSdk(bound, output_.parent_path());
    if (!sdk)
      return sdk.error();
    NormalizedRequest request;
    request.target = sdk.value().target;
    request.abi = request.target.abi;
    request.runtime = request.target.runtime;
    request.output = output_;
    auto valid = validateSdk(request, sdk.value());
    if (!valid)
      return valid.error();
    auto safe = store_.protectOutput(output_);
    if (!safe)
      return safe.error();
    if (protected_) {
      safe = protected_->protectOutput(output_);
      if (!safe)
        return safe.error();
    }
    return bound;
  }
};
} // namespace
Result<Json> bindSdkTemplate(const Json &value, const std::filesystem::path &templateDirectory,
                             const std::filesystem::path &output,
                             const InputStore *protectedInputs) {
  return Binder(value, templateDirectory, output, protectedInputs).run();
}
Result<BoundSdkDescriptor> writeBoundSdk(const std::filesystem::path &templatePath,
                                         const std::filesystem::path &output) {
  auto source = readFile(templatePath, uint64_t{64} << 20);
  if (!source)
    return source.error();
  auto value = parseJson(Bytes(source.value().bytes).text());
  if (!value)
    return value.error();
  InputStore inputs;
  auto snapshot = inputs.adopt(std::move(source.value()));
  if (!snapshot)
    return snapshot.error();
  auto bound = bindSdkTemplate(value.value(), templatePath.parent_path(), output, &inputs);
  if (!bound)
    return bound.error();
  auto bytes = canonicalJson(bound.value());
  if (!bytes)
    return bytes.error();
  bytes.value().push_back('\n');
  auto file = AtomicFile::create(output);
  if (!file)
    return file.error();
  auto written = file.value().resize(bytes.value().size());
  if (!written)
    return written.error();
  written = file.value().write(0, Bytes(bytes.value()));
  if (!written)
    return written.error();
  BoundSdkDescriptor result{output,
                            sha256(Bytes(bytes.value())),
                            bytes.value().size(),
                            {false, "SDK descriptor published; directory sync status unavailable"}};
  auto reread = file.value().read(bytes.value().size());
  if (!reread)
    return reread.error();
  if (sha256(Bytes(reread.value())) != result.digest)
    return fail("NOVA-L-SDK-BIND", "written SDK digest differs", FailureClass::Output,
                Phase::Write);
  try {
    auto published = file.value().publish(0644);
    if (!published)
      return published.error();
    result.outcome = std::move(published.value());
  } catch (...) {
    if (!file.value().published())
      throw;
  }
  return result;
}
} // namespace nvld
