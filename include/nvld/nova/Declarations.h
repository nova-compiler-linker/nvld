#pragma once
#include "nvld/nova/Record.h"
namespace nvld::nova {
// Compiler-side semantic declarations retain the ABI schema's fields but may
// omit entity digests, use identity objects for references, and provide a full
// virtual-slot contract instead of its digest. No semantic field is inferred.
Result<Record> materializeRecordDeclarations(const Json &declarations,
                                             const Json *runtimeProviders = nullptr);
} // namespace nvld::nova
