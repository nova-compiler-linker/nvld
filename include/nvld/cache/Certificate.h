#pragma once
#include "nvld/cache/Shape.h"
#include "nvld/support/Frame.h"
#include <set>
namespace nvld::cache {
struct Certificate {
  Json payload;
};
struct PersistentObject {
  InputOccurrenceId occurrence;
  std::optional<uint32_t> member;
};
Result<PersistentObject> decodeObjectKey(const Json &value);
class CertificateRecorder : public ResolutionObserver {
  const InputStore &store_;
  const InputGraph &graph_;
  Json environment_;
  std::string build_;
  Json::Array shapes_, reads_, decisions_;
  std::vector<ObjectKey> owners_;
  std::map<std::string, Digest> prepared_;
  PreparedInputs *preparation_;
  std::map<SnapshotId, ArchiveIndex> archives_;
  uint64_t event_ = 0;
  std::optional<Failure> failure_;
  std::string unsupported_;
  bool lean_ = false;
  void read(std::string kind, Json key, Json value);
  void write(std::string kind, Json key, Json value);

public:
  CertificateRecorder(const InputStore &store, const InputGraph &graph, Json environment,
                      std::string build, PreparedInputs *prepared = nullptr);
  void readSymbol(std::string_view name, const SymbolState &state) override;
  void decided(std::string_view name, const SymbolDecision &decision,
               const SymbolState &state) override;
  void prepared(InputOccurrenceId occurrence, std::optional<uint32_t> member,
                const elf::ObjectFile &object) override;
  void archiveQuery(InputOccurrenceId occurrence, std::string_view name,
                    const std::vector<uint32_t> &members) override;
  void groupQuery(std::string_view name, const std::optional<GroupOwner> &owner) override;
  void admitted(const ResolvedObject &object) override;
  bool applicable() const { return unsupported_.empty() && !failure_; }
  const std::string &unsupportedReason() const { return unsupported_; }
  Result<Certificate> finish(const ResolvedLink &link);
};
// Certificates contain many small observer records; retain the 64 MiB byte cap.
inline JsonLimits certificateCodecLimits() {
  return {64 * 1024 * 1024, 4000000, 16 * 1024 * 1024, 128};
}
Result<std::vector<uint8_t>> encodeCertificate(const Certificate &certificate);
Result<Certificate> decodeCertificate(Bytes bytes);
Result<void> validateCertificate(const Certificate &certificate);
Json certificateSymbolState(const SymbolState &state, const std::vector<ObjectKey> &owners);
Json groupOwners(const ResolutionData &data);
Json finalBindings(const ResolutionData &data);
} // namespace nvld::cache
