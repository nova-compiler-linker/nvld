#pragma once
#include "nvld/support/Json.h"
namespace nvld::nova {
// The linker compares producer-owned lowering descriptions verbatim. It checks
// their schema without inferring machine calling conventions from instructions.
Result<void> validatePhysicalSignature(const Json &value);
Result<void> validateAbiType(const Json &value);
Result<void> validateAbiName(std::string_view value, std::string_view field);
} // namespace nvld::nova
