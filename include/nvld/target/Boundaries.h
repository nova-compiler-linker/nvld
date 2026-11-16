#pragma once
#include "nvld/driver/Request.h"
namespace nvld::amd64 {
Result<std::vector<BoundaryRecipe>> boundaryRecipes(const std::vector<BoundaryRecipe> &sdk);
}
