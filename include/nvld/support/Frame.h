#pragma once
#include "nvld/support/Json.h"
#include "nvld/support/Sha256.h"
namespace nvld {
Result<std::vector<uint8_t>> encodeFrame(std::string_view magic, const Json &payload,
                                         JsonLimits limits = {});
Result<Json> decodeFrame(Bytes bytes, std::string_view magic, JsonLimits limits = {});
} // namespace nvld
