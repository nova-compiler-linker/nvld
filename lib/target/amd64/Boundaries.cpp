#include "nvld/target/Boundaries.h"
#include <map>
namespace nvld::amd64 {
Result<std::vector<BoundaryRecipe>> boundaryRecipes(const std::vector<BoundaryRecipe> &sdk) {
  std::vector<BoundaryRecipe> result{{"__ehdr_start", "@elf-header", false},
                                     {"_GLOBAL_OFFSET_TABLE_", "@got", false},
                                     {"__rela_iplt_start", "@iplt-relocs", false},
                                     {"__rela_iplt_end", "@iplt-relocs", true},
                                     {"__preinit_array_start", ".preinit_array", false},
                                     {"__preinit_array_end", ".preinit_array", true},
                                     {"__init_array_start", ".init_array", false},
                                     {"__init_array_end", ".init_array", true},
                                     {"__fini_array_start", ".fini_array", false},
                                     {"__fini_array_end", ".fini_array", true},
                                     {"__bss_start", "@bss", false},
                                     {"_end", "@image", true},
                                     {"end", "@image", true},
                                     {"_edata", "@initialized-data", true},
                                     {"edata", "@initialized-data", true},
                                     {"_etext", "@last-readonly", true},
                                     {"etext", "@last-readonly", true},
                                     {"_TLS_MODULE_BASE_", "@tls", false}};
  std::map<std::string, size_t> names;
  for (size_t i = 0; i < result.size(); ++i)
    names[result[i].name] = i;
  for (auto recipe : sdk) {
    if (recipe.section == ".got")
      recipe.section = "@got";
    if (recipe.section == ".rela.iplt")
      recipe.section = "@iplt-relocs";
    auto found = names.find(recipe.name);
    if (found != names.end()) {
      const auto &fixed = result[found->second];
      if (fixed.section != recipe.section || fixed.end != recipe.end)
        return fail("NOVA-L-BOUNDARY", "SDK conflicts with fixed target boundary " + recipe.name,
                    FailureClass::Request, Phase::Request);
    } else {
      names[recipe.name] = result.size();
      result.push_back(std::move(recipe));
    }
  }
  return result;
}
} // namespace nvld::amd64
