#include "nvld/driver/CompilerLink.h"
namespace nvld {
Result<Json> compilerLinkRequest(const CompilerLink &options) {
  auto cwd = std::filesystem::current_path();
  auto sdkPath = absolutePath(cwd, options.sdk.string());
  auto output = absolutePath(cwd, options.output.string());
  if (!sdkPath)
    return sdkPath.error();
  if (!output)
    return output.error();
  auto sdk = readFile(sdkPath.value(), uint64_t{64} << 20);
  if (!sdk)
    return sdk.error();
  auto document = parseJson(Bytes(sdk.value().bytes).text());
  if (!document)
    return document.error();
  auto recipe = parseSdk(document.value(), sdkPath.value().parent_path());
  if (!recipe)
    return recipe.error();
  Json::Array inputs, roles;
  for (const auto &input : options.inputs) {
    const char *role;
    switch (input.role) {
    case InputRole::Application:
      role = "application";
      break;
    case InputRole::Package:
      role = "package";
      break;
    case InputRole::Native:
      role = "native";
      break;
    default:
      return fail("NOVA-L-COMPILER-LINK", "CRT inputs must come from the explicit SDK",
                  FailureClass::Request);
    }
    auto path = absolutePath(cwd, input.path.string());
    if (!path)
      return path.error();
    auto file = readFile(path.value());
    if (!file)
      return file.error();
    inputs.emplace_back(Json::Object{{"path", path.value().string()},
                                     {"kind", "object"},
                                     {"digest", digestString(file.value().digest)}});
    roles.emplace_back(role);
  }
  const auto &target = *document.value().get("target");
  Json result(Json::Object{
      {"schema", int64_t{1}},
      {"request-id", options.requestId},
      {"operation", "link"},
      {"requires", Json::Array{Json("nvc-2.0-static-link")}},
      {"base-dir", cwd.string()},
      {"product-kind", "executable"},
      {"abi", novaAbi},
      {"target", target},
      {"runtime", *target.get("runtime")},
      {"inputs", std::move(inputs)},
      {"outputs", Json::Object{{"primary", output.value().string()}}},
      {"exports", Json::Array{}},
      {"extensions",
       Json::Object{
           {"nvc-2.0-static-link",
            Json::Object{{"sdk", Json::Object{{"path", sdkPath.value().string()},
                                              {"digest", digestString(sdk.value().digest)}}},
                         {"root-package", options.rootPackage},
                         {"roles", std::move(roles)},
                         {"optimizations", options.optimizations}}}}}});
  auto normalized = normalizeRequest(result);
  if (!normalized)
    return normalized.error();
  auto valid = validateSdk(normalized.value(), recipe.value());
  if (!valid)
    return valid.error();
  return result;
}
} // namespace nvld
