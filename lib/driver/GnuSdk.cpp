#include "nvld/driver/GnuSdk.h"
#include "nvld/input/Archive.h"
#include <set>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-SDK-IMPORT", message, FailureClass::Input, Phase::Prepare);
}
bool under(const std::filesystem::path &path, const std::filesystem::path &root) {
  auto p = path.begin();
  for (auto r = root.begin(); r != root.end(); ++r, ++p)
    if (p == path.end() || *p != *r)
      return false;
  return true;
}
class Importer {
  const Json &input_;
  std::filesystem::path root_, output_;
  const InputStore *protected_;
  InputStore sources_;
  Json::Array audit_;
  std::set<std::filesystem::path> stack_, audited_;
  std::map<std::filesystem::path, Digest> digests_;
  Result<std::filesystem::path> path(std::string_view name, const std::filesystem::path &base) {
    if (name.empty() || name.find('\0') != std::string_view::npos)
      return bad("invalid SDK source path");
    if (name.front() == '=')
      name.remove_prefix(1);
    if (name.empty())
      return bad("empty sysroot-relative SDK path");
    std::filesystem::path relative{std::string(name)};
    auto resolved = relative.is_absolute() ? root_ / relative.relative_path() : base / relative;
    std::error_code error;
    resolved = std::filesystem::weakly_canonical(resolved, error);
    if (error || !under(resolved, root_))
      return bad("SDK path escapes explicit sysroot: " + std::string(name));
    return resolved;
  }
  Result<SnapshotId> read(const std::filesystem::path &name) {
    auto file = readFile(name, uint64_t{512} << 20);
    if (!file)
      return file.error();
    auto previous = digests_.find(name);
    if (previous != digests_.end() && previous->second != file.value().digest)
      return bad("SDK source changed while importing: " + name.string());
    digests_[name] = file.value().digest;
    auto id = sources_.adopt(std::move(file.value()));
    if (!id)
      return id.error();
    if (audited_.insert(name).second) {
      const auto &source = sources_.get(id.value()).contents;
      audit_.emplace_back(Json::Object{{"path", name.string()},
                                       {"digest", digestString(source.digest)},
                                       {"bytes", int64_t(source.bytes.size())}});
    }
    return id;
  }
  Result<std::filesystem::path> descriptorPath(const Json &file) {
    auto fields = rejectUnknownKeys(file, {"path", "digest"});
    if (!fields)
      return fields.error();
    auto name = jsonString(file, "path");
    if (!name)
      return name.error();
    return path(name.value(), root_);
  }
  static void flatten(Json::Array &into, const Json &entry) {
    if (auto group = entry.get("group"))
      into.insert(into.end(), group->array().begin(), group->array().end());
    else
      into.push_back(entry);
  }
  Result<Json::Array> archive(const std::filesystem::path &name, unsigned depth) {
    if (depth > 16)
      return bad("SDK script include-depth limit exceeded");
    if (!stack_.insert(name).second)
      return bad("SDK archive script cycle: " + name.string());
    auto source = read(name);
    if (!source)
      return source.error();
    const auto &file = sources_.get(source.value()).contents;
    Bytes bytes(file.bytes);
    if (bytes.text().substr(0, 8) == "!<arch>\n") {
      auto directory = readArchive(bytes);
      if (!directory)
        return directory.error().withOrigin({name.string(), {}, {}, {}});
      stack_.erase(name);
      return Json::Array{
          Json(Json::Object{{"path", name.string()}, {"digest", digestString(file.digest)}})};
    }
    auto script = parseStaticArchiveScript(bytes.text());
    if (!script) {
      auto error = script.error();
      for (auto &diagnostic : error.diagnostics)
        diagnostic.origin.path = name.string();
      return error;
    }
    Json::Array result;
    for (const auto &reference : script.value().paths) {
      auto childPath = path(reference, name.parent_path());
      if (!childPath)
        return childPath.error();
      auto child = archive(childPath.value(), depth + 1);
      if (!child)
        return child.error();
      for (const auto &entry : child.value()) {
        if (script.value().grouped)
          flatten(result, entry);
        else
          result.push_back(entry);
      }
    }
    stack_.erase(name);
    if (script.value().grouped)
      return Json::Array{Json(Json::Object{{"group", Json(std::move(result))}})};
    return result;
  }
  Result<Json> crt(std::string_view field) {
    auto rows = input_.get(field);
    if (!rows || !rows->isArray())
      return bad("missing CRT array: " + std::string(field));
    Json::Array result;
    for (const auto &row : rows->array()) {
      auto name = descriptorPath(row);
      if (!name)
        return name.error();
      auto source = read(name.value());
      if (!source)
        return source.error();
      const auto &file = sources_.get(source.value()).contents;
      result.emplace_back(
          Json::Object{{"path", name.value().string()}, {"digest", digestString(file.digest)}});
    }
    return Json(std::move(result));
  }
  Result<Json> libraries() {
    auto rows = input_.get("libraries");
    if (!rows || !rows->isArray())
      return bad("missing SDK library array");
    Json::Array result;
    for (const auto &row : rows->array()) {
      if (auto group = row.get("group")) {
        auto fields = rejectUnknownKeys(row, {"group"});
        if (!fields || !group->isArray() || group->array().empty())
          return bad("invalid SDK group template");
        Json::Array combined;
        for (const auto &entry : group->array()) {
          auto name = descriptorPath(entry);
          if (!name)
            return name.error();
          auto expanded = archive(name.value(), 0);
          if (!expanded)
            return expanded.error();
          for (const auto &item : expanded.value())
            flatten(combined, item);
        }
        result.emplace_back(Json::Object{{"group", Json(std::move(combined))}});
      } else {
        auto name = descriptorPath(row);
        if (!name)
          return name.error();
        auto expanded = archive(name.value(), 0);
        if (!expanded)
          return expanded.error();
        result.insert(result.end(), expanded.value().begin(), expanded.value().end());
      }
    }
    return Json(std::move(result));
  }
  Result<Json> provides() {
    auto rows = input_.get("provides");
    if (!rows || !rows->isArray())
      return bad("missing SDK provides array");
    Json::Array result;
    for (const auto &row : rows->array()) {
      if (!row.isObject())
        return bad("invalid SDK provides entry");
      auto fields = row.object();
      for (auto &field : fields)
        if (field.first == "archive") {
          if (!field.second.isString())
            return bad("provider archive must be a path");
          auto name = path(field.second.string(), root_);
          if (!name)
            return name.error();
          field.second = Json(name.value().string());
        }
      result.emplace_back(std::move(fields));
    }
    return Json(std::move(result));
  }

public:
  Importer(const Json &input, std::filesystem::path root, std::filesystem::path output,
           const InputStore *protectedInputs)
      : input_(input), root_(std::move(root)), output_(std::move(output)),
        protected_(protectedInputs) {}
  Result<ImportedSdk> run() {
    if (!root_.is_absolute() || !output_.is_absolute())
      return bad("sysroot and output must be absolute paths");
    std::error_code error;
    root_ = std::filesystem::canonical(root_, error);
    if (error || !std::filesystem::is_directory(root_))
      return bad("explicit SDK sysroot is not a directory");
    auto before = crt("crt-before"), after = crt("crt-after"), archives = libraries(),
         entities = provides();
    if (!before)
      return before.error();
    if (!after)
      return after.error();
    if (!archives)
      return archives.error();
    if (!entities)
      return entities.error();
    auto fields = input_.isObject() ? input_.object() : Json::Object{};
    for (auto &field : fields) {
      if (field.first == "crt-before")
        field.second = before.value();
      else if (field.first == "crt-after")
        field.second = after.value();
      else if (field.first == "libraries")
        field.second = archives.value();
      else if (field.first == "provides")
        field.second = entities.value();
    }
    auto safe = sources_.protectOutput(output_);
    if (!safe)
      return safe.error();
    if (protected_) {
      safe = protected_->protectOutput(output_);
      if (!safe)
        return safe.error();
    }
    auto descriptor =
        bindSdkTemplate(Json(std::move(fields)), output_.parent_path(), output_, &sources_);
    if (!descriptor)
      return descriptor.error();
    auto verify = [&](const Json &row) -> Result<void> {
      auto name = jsonString(row, "path"), digest = jsonString(row, "digest");
      if (!name || !digest)
        return bad("invalid materialized SDK file");
      auto found = digests_.find(std::filesystem::path(name.value()));
      if (found == digests_.end() || digestString(found->second) != digest.value())
        return bad("SDK source changed between expansion and binding: " + name.value());
      return {};
    };
    for (auto key : {"crt-before", "crt-after", "libraries"})
      for (const auto &row : descriptor.value().get(key)->array()) {
        if (auto group = row.get("group")) {
          for (const auto &file : group->array()) {
            auto valid = verify(file);
            if (!valid)
              return valid.error();
          }
        } else {
          auto valid = verify(row);
          if (!valid)
            return valid.error();
        }
      }
    return ImportedSdk{std::move(descriptor.value()), Json(std::move(audit_))};
  }
};
} // namespace
Result<ImportedSdk> importGnuSdk(const Json &value, const std::filesystem::path &sysroot,
                                 const std::filesystem::path &output,
                                 const InputStore *protectedInputs) {
  return Importer(value, sysroot, output, protectedInputs).run();
}
Result<BoundSdkDescriptor> writeImportedGnuSdk(const std::filesystem::path &templatePath,
                                               const std::filesystem::path &sysroot,
                                               const std::filesystem::path &output) {
  auto source = readFile(templatePath, uint64_t{64} << 20);
  if (!source)
    return source.error();
  auto value = parseJson(Bytes(source.value().bytes).text());
  if (!value)
    return value.error();
  InputStore protectedInputs;
  auto adopted = protectedInputs.adopt(std::move(source.value()));
  if (!adopted)
    return adopted.error();
  auto imported = importGnuSdk(value.value(), sysroot, output, &protectedInputs);
  if (!imported)
    return imported.error();
  auto text = canonicalJson(imported.value().descriptor);
  if (!text)
    return text.error();
  text.value().push_back('\n');
  auto transaction = AtomicFile::create(output);
  if (!transaction)
    return transaction.error();
  auto done = transaction.value().resize(text.value().size());
  if (!done)
    return done.error();
  done = transaction.value().write(0, Bytes(text.value()));
  if (!done)
    return done.error();
  BoundSdkDescriptor result{
      output,
      sha256(Bytes(text.value())),
      text.value().size(),
      {false, "GNU SDK descriptor published; directory sync status unavailable"}};
  auto reread = transaction.value().read(text.value().size());
  if (!reread)
    return reread.error();
  if (sha256(Bytes(reread.value())) != result.digest)
    return fail("NOVA-L-SDK-IMPORT", "written descriptor digest differs", FailureClass::Output,
                Phase::Write);
  try {
    auto published = transaction.value().publish(0644);
    if (!published)
      return published.error();
    result.outcome = std::move(published.value());
  } catch (...) {
    if (!transaction.value().published())
      throw;
  }
  return result;
}
} // namespace nvld
