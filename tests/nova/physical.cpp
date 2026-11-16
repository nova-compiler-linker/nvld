#include "nvld/nova/Physical.h"
#include "../Test.h"
#include "Fixture.h"
using namespace nvld;
Json changed(const Json &json, const std::string &key, Json value) {
  auto fields = json.object();
  for (auto &field : fields)
    if (field.first == key) {
      field.second = std::move(value);
      return Json(std::move(fields));
    }
  fields.emplace_back(key, std::move(value));
  return Json(std::move(fields));
}
void run() {
  auto entity = fixture::function();
  auto contract = *entity.get("contract");
  auto physical = *contract.get("physical");
  CHECK(nova::validatePhysicalSignature(physical));
  CHECK(!nova::validatePhysicalSignature(changed(physical, "result", Json())));
  CHECK(!nova::validatePhysicalSignature(changed(physical, "params", Json(Json::Array{Json()}))));
  auto result = *physical.get("result");
  CHECK(!nova::validatePhysicalSignature(
      changed(physical, "result", changed(result, "type", Json("")))));
  CHECK(!nova::validatePhysicalSignature(
      changed(physical, "result",
              changed(result, "attributes", Json(Json::Array{Json("signext"), Json("signext")})))));
  CHECK(!nova::validatePhysicalSignature(changed(physical, "new-required-field", Json(true))));
  CHECK(!nova::validateAbiType(Json(Json::Object{})));
  CHECK(!nova::validateAbiType(Json(std::string("a\0b", 3))));
  auto invalid = changed(contract, "physical", changed(physical, "result", Json()));
  CHECK(!nova::parseEntity(fixture::entity(*entity.get("identity"), invalid)));
  auto layout = fixture::layout();
  auto layoutContract = *layout.get("contract");
  CHECK(!nova::validateContract(nova::EntityKind::ClassLayout,
                                changed(layoutContract, "base", Json("not-an-id"))));
  CHECK(!nova::validateContract(nova::EntityKind::ClassLayout,
                                changed(layoutContract, "vtable-header-bytes", Json(int64_t{8}))));
}
int main() {
  try {
    run();
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
