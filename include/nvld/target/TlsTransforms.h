#pragma once
#include "nvld/target/Amd64.h"
#include <functional>
namespace nvld::amd64 {
enum class TlsTransformKind {
  GeneralDynamicToLocalExec,
  LocalDynamicToLocalExec,
  DescriptorToLocalExec
};
struct TlsTransform {
  TlsTransformKind kind;
  uint32_t section = 0, primaryRelocation = 0;
  uint64_t offset = 0;
  std::vector<uint8_t> original, replacement;
  std::optional<uint32_t> valueOffset;
  int64_t valueAddend = 0;
  std::vector<uint32_t> consumedRelocations;
};
struct TlsNormalization {
  std::vector<TlsTransform> transforms;
  std::vector<bool> consumed, tpRelativeDtpoff;
};
Result<TlsNormalization> planTlsTransforms(const elf::ObjectFile &object,
                                           const std::vector<bool> &keptSections);
Result<std::vector<uint8_t>> materializeTlsTransform(const TlsTransform &transform,
                                                     const elf::ObjectFile &object,
                                                     int64_t tpOffset);
} // namespace nvld::amd64
