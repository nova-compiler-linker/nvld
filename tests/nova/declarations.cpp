#include "nvld/nova/Declarations.h"
#include "../Test.h"
#include "Fixture.h"
using namespace nvld;
Json replace(const Json &value, const std::string &key, Json replacement) {
  auto fields = value.object();
  for (auto &field : fields)
    if (field.first == key) {
      field.second = std::move(replacement);
      return Json(std::move(fields));
    }
  fields.emplace_back(key, std::move(replacement));
  return Json(std::move(fields));
}
Json draft(const Json &entity) {
  return Json(
      Json::Object{{"identity", *entity.get("identity")}, {"contract", *entity.get("contract")}});
}
void run() {
  auto main = fixture::function(), layout = fixture::layout();
  auto strict = fixture::record({main}, {layout});
  auto declarations = replace(strict, "provides", Json(Json::Array{draft(main)}));
  declarations = replace(declarations, "needs", Json(Json::Array{draft(layout)}));
  auto extension = *declarations.get("extensions")->get("nvc-2.0-static-link");
  extension =
      replace(extension, "entry", replace(*extension.get("entry"), "id", *main.get("identity")));
  extension = replace(extension, "uses",
                      Json(Json::Array{Json(Json::Object{{"id", *layout.get("identity")},
                                                         {"operation", "allocation"},
                                                         {"member", Json()},
                                                         {"location", Json()}})}));
  declarations =
      replace(declarations, "extensions",
              replace(*declarations.get("extensions"), "nvc-2.0-static-link", extension));
  auto prepared = nova::materializeRecordDeclarations(declarations);
  CHECK(prepared && prepared.value().entry->id == main.get("id")->string());
  CHECK(prepared.value().provides[0].id == main.get("id")->string());
  CHECK(prepared.value().needs[0].id == layout.get("id")->string());
  CHECK(prepared.value().uses[0].id == layout.get("id")->string());
  CHECK(nova::parseRecord(prepared.value().payload));
  auto again = nova::materializeRecordDeclarations(prepared.value().payload);
  CHECK(again && equalJson(again.value().payload, prepared.value().payload).value());
  auto invalid =
      replace(declarations, "provides",
              Json(Json::Array{replace(draft(main), "id", "sha256:" + std::string(64, '0'))}));
  CHECK(!nova::materializeRecordDeclarations(invalid));
  auto base = replace(*layout.get("identity"), "module", "base");
  auto contract = replace(*layout.get("contract"), "base", base);
  contract = replace(contract, "vptr-offset", int64_t{0});
  contract = replace(contract, "vtable-header-bytes", int64_t{24});
  auto slot = Json(Json::Object{{"index", int64_t{0}},
                                {"symbol", "_NV4demo3app4main_vE"},
                                {"contract", *main.get("contract")}});
  contract = replace(contract, "slots", Json(Json::Array{slot}));
  auto layoutDraft = replace(draft(layout), "contract", contract);
  auto classDeclarations = replace(declarations, "needs", Json(Json::Array{layoutDraft}));
  prepared = nova::materializeRecordDeclarations(classDeclarations);
  CHECK(prepared);
  auto expectedBase = nova::identityDigest(base).value();
  CHECK(prepared.value().needs[0].contract.get("base")->string() == expectedBase);
  CHECK(prepared.value()
            .needs[0]
            .contract.get("slots")
            ->array()[0]
            .get("contract-digest")
            ->string() == main.get("contract-digest")->string());
  auto wrongSlot = replace(slot, "symbol", "another");
  auto wrongLayout =
      replace(layoutDraft, "contract", replace(contract, "slots", Json(Json::Array{wrongSlot})));
  CHECK(!nova::materializeRecordDeclarations(
      replace(declarations, "needs", Json(Json::Array{wrongLayout}))));
  auto runtimeIdentity =
      replace(*fixture::function("__nova_rt_v1_test", "nova", "runtime", "test").get("identity"),
              "kind", "runtime");
  auto runtime =
      fixture::entity(runtimeIdentity, *fixture::function("__nova_rt_v1_test").get("contract"));
  Json providers(Json::Array{runtime});
  auto runtimeExtension =
      replace(extension, "runtime-requirements",
              Json(Json::Array{
                  Json(Json::Object{{"symbol", "__nova_rt_v1_test"},
                                    {"physical", *runtime.get("contract")->get("physical")}})}));
  auto withRuntime =
      replace(declarations, "extensions",
              replace(*declarations.get("extensions"), "nvc-2.0-static-link", runtimeExtension));
  CHECK(!nova::materializeRecordDeclarations(withRuntime));
  auto runtimeRecord = nova::materializeRecordDeclarations(withRuntime, &providers);
  CHECK(runtimeRecord && runtimeRecord.value().needs.size() == 2 &&
        runtimeRecord.value().uses.size() == 2);
  CHECK(!runtimeRecord.value()
             .payload.get("extensions")
             ->get("nvc-2.0-static-link")
             ->get("runtime-requirements"));
  Json ambiguous(Json::Array{runtime, runtime});
  CHECK(!nova::materializeRecordDeclarations(withRuntime, &ambiguous));
  Json invalidProviders(Json::Array{Json(int64_t{1})});
  CHECK(!nova::materializeRecordDeclarations(withRuntime, &invalidProviders));
  auto physical = replace(*runtime.get("contract")->get("physical"), "result",
                          Json(Json::Object{{"type", "i64"}, {"attributes", Json::Array{}}}));
  auto wrongRuntimeExtension =
      replace(runtimeExtension, "runtime-requirements",
              Json(Json::Array{
                  Json(Json::Object{{"symbol", "__nova_rt_v1_test"}, {"physical", physical}})}));
  CHECK(!nova::materializeRecordDeclarations(
      replace(
          declarations, "extensions",
          replace(*declarations.get("extensions"), "nvc-2.0-static-link", wrongRuntimeExtension)),
      &providers));
  auto duplicate = declarations.object();
  duplicate.push_back(duplicate[0]);
  CHECK(!nova::materializeRecordDeclarations(Json(std::move(duplicate))));
  CHECK(
      !nova::materializeRecordDeclarations(replace(declarations, "provides", Json(Json::Array{}))));
}
TEST_MAIN(run())
