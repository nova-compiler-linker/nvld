#pragma once
#include "nvld/resolve/Resolution.h"
#include "nvld/support/Json.h"
namespace nvld::cache {
inline constexpr int64_t shapeVersion = 2, policyVersion = 2;
struct ResolutionShape {
  Json declarations;
  Digest digest;
  std::vector<std::string> unsupported;
};
std::string unsignedHex(uint64_t value);
Result<uint64_t> parseUnsignedHex(std::string_view text);
Json objectKey(InputOccurrenceId occurrence, std::optional<uint32_t> member);
Json symbolState(const SymbolState &state);
Result<ResolutionShape> resolutionShape(const elf::ObjectFile &object);
Result<Json> resolutionEnvironment(const InputStore &store, const InputGraph &graph,
                                   const ResolutionOptions &options, const Json &semanticContext,
                                   const std::string &producerBuild);
Result<Digest> jsonDigest(const Json &value);
} // namespace nvld::cache
