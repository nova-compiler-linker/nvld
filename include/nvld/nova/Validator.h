#pragma once
#include "nvld/nova/Record.h"
#include "nvld/resolve/Resolution.h"
namespace nvld::nova {
struct ContractBinding {
  ObjectId caller;
  std::string entity;
  ObjectId provider;
  bool sdk = false;
};
class ValidatedProgram {
  ResolvedLink link_;
  std::vector<std::optional<Record>> records_;
  std::vector<ContractBinding> bindings_;
  bool raw_ = false;
  ValidatedProgram(ResolvedLink link, std::vector<std::optional<Record>> records,
                   std::vector<ContractBinding> bindings, bool raw);
  friend Result<ValidatedProgram> validateNova(ResolvedLink, const InputStore &,
                                               const NormalizedRequest &, const SdkRecipe &);
  friend Result<ValidatedProgram> validateRawElfForTesting(ResolvedLink);

public:
  ValidatedProgram(ValidatedProgram &&) = default;
  ValidatedProgram &operator=(ValidatedProgram &&) = default;
  const ResolutionData &resolution() const { return *link_.data; }
  const std::vector<std::optional<Record>> &records() const { return records_; }
  const std::vector<ContractBinding> &bindings() const { return bindings_; }
  bool rawEntry() const { return raw_; }
};
Result<ValidatedProgram> validateNova(ResolvedLink link, const InputStore &store,
                                      const NormalizedRequest &request, const SdkRecipe &sdk);
Result<ValidatedProgram> validateRawElfForTesting(ResolvedLink link);
} // namespace nvld::nova
