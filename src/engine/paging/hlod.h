#ifndef HLOD_H
#define HLOD_H

#include <filesystem>

#include "engine/ecs/world.h"

// Shows each HlodComponent's stand-in while its entity is inactive: once a
// frame, after Activation::Update and the systems that set its colour.
// Models load from `root` (the project)
namespace Hlod {

void Update(ECS& ecs, const std::filesystem::path& root);

}  // namespace Hlod

#endif  // HLOD_H
