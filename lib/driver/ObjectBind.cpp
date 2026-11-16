#include "nvld/driver/ObjectBind.h"
#include "nvld/input/Snapshot.h"
#include "nvld/nova/Declarations.h"
#include "nvld/nova/ObjectRecord.h"
namespace nvld {
Result<BoundObjectFile> writeBoundObject(const std::filesystem::path &objectPath,
                                         const std::filesystem::path &recordPath,
                                         const std::filesystem::path &outputPath, uint64_t maxBytes,
                                         bool declarations) {
  InputStore inputs;
  auto object = readFile(objectPath, maxBytes), record = readFile(recordPath, uint64_t{64} << 20);
  if (!object)
    return object.error();
  if (!record)
    return record.error();
  auto objectId = inputs.adopt(std::move(object.value())),
       recordId = inputs.adopt(std::move(record.value()));
  if (!objectId)
    return objectId.error();
  if (!recordId)
    return recordId.error();
  auto safe = inputs.protectOutput(outputPath);
  if (!safe)
    return safe.error();
  auto payload = parseJson(Bytes(inputs.get(recordId.value()).contents.bytes).text());
  if (!payload)
    return payload.error();
  if (declarations) {
    auto materialized = nova::materializeRecordDeclarations(payload.value());
    if (!materialized)
      return materialized.error();
    payload = std::move(materialized.value().payload);
  }
  auto bound = nova::bindObjectRecord(Bytes(inputs.get(objectId.value()).contents.bytes),
                                      payload.value(), maxBytes);
  if (!bound)
    return bound.error().withOrigin({objectPath.string(), {}, {}, {}});
  auto file = AtomicFile::create(outputPath);
  if (!file)
    return file.error();
  auto done = file.value().resize(bound.value().bytes.size());
  if (!done)
    return done.error();
  done = file.value().write(0, Bytes(bound.value().bytes));
  if (!done)
    return done.error();
  BoundObjectFile result{outputPath,
                         bound.value().digest,
                         bound.value().bytes.size(),
                         bound.value().alreadyBound,
                         {false, "ABI object published; directory sync status unavailable"}};
  auto reread = file.value().read(maxBytes);
  if (!reread)
    return reread.error();
  if (sha256(Bytes(reread.value())) != result.digest)
    return fail("NOVA-L-OBJECT-BIND", "written object digest differs", FailureClass::Output,
                Phase::Write);
  auto checked = elf::readObject(Bytes(reread.value()));
  if (!checked)
    return checked.error();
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
