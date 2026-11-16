#pragma once
#include "nvld/driver/Request.h"
#include "nvld/support/Frame.h"
namespace nvld::nova {
enum class EntityKind { Function, Storage, ClassLayout, Runtime };
struct Entity {
  std::string id, contractDigest;
  EntityKind kind = EntityKind::Function;
  Json identity, contract;
  std::optional<std::string> symbol;
};
struct Entry {
  std::string id, symbol, execution;
  Json params, result;
  std::optional<std::string> adapter;
};
struct Use {
  std::string id, operation;
  Json member;
  std::optional<SourceLocation> location;
};
struct Record {
  TargetDescriptor target;
  RuntimeRequirement runtime;
  std::string packageName, packageIdentity, module;
  SemVer packageVersion;
  std::vector<Entity> provides, needs;
  std::vector<Use> uses;
  std::optional<Entry> entry;
  Json payload;
};
struct Difference {
  std::string path, expected, actual;
};
Result<Entity> parseEntity(const Json &value);
Result<Record> decodeRecord(Bytes bytes);
Result<Record> parseRecord(const Json &value);
Result<std::string> identityDigest(const Json &value);
std::optional<Difference> firstDifference(const Json &expected, const Json &actual);
Result<void> validateContract(EntityKind kind, const Json &contract);
} // namespace nvld::nova
