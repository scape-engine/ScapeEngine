#ifndef INSTANCE_EDITS_H
#define INSTANCE_EDITS_H

#include <cstdint>
#include <optional>
#include <string>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "engine/ecs/ecs_collection.h"
#include "engine/pcg/generator_resource.h"

// Hand edits on what generators placed, from the Inspector: a picked
// instance is removed, moved, made another object or given another seed, and
// a generator's edit layer is shown and cleared. Each change hands the
// generator a new edit layer (PCG::EditLayer); the generator remakes what it
// changes
namespace InstanceEdits {

// Whether the instance (of the entity's InstancedMeshComponent) takes edits;
// instance -1: the entity, an object made as an entity of its own (an
// animated model, a primitive)
// TODO: edits on a region generator's objects; only a planet's objects,
// buildings and creatures take them
bool Editable(Entity entity, int instance);

// The instance's fields, as rows of the Inspector's Instance section, marked
// where they override what its generator placed (right-click: Revert)
void Draw(Entity entity, int instance);

// Under its name, as Unity's prefab row: an Overrides dropdown listing what
// overrides the generator (Revert All), and Remove
void DrawOverrides(Entity entity, int instance);

// An .object asset (project-relative) placed by hand at a world point on a
// planet volume, with a new seed, and selected once made. False: the volume
// can't place it there
bool Place(Entity volume, const std::string& object, const glm::vec3& point);

// The instance takes another seed
void SetSeed(Entity entity, int instance, uint64_t seed);

// The generator's edit layer: its file, how many edits, those whose
// instances its rules no longer place (`orphans`), and clearing it
void DrawLayer(PCG::GeneratorResource& resource, size_t orphans);

// Once per frame: an edited instance, made again, is selected again
void Update();

// A generated entity whose components take overrides (a planet's sky,
// SkyStage): its components' settings as JSON, read before the Inspector
// draws them; none: it takes none
std::optional<nlohmann::json> Settings(Entity entity);

// After the Inspector drew its components: the fields changed since
// `before` become overrides in its generator's edit layer, applied over
// its stage's settings
void Override(Entity entity, const nlohmann::json& before);

// Its overrides: how many, and Revert All back to its stage's settings
// TODO: overridden fields marked, each with its own Revert
void DrawSettingsOverrides(Entity entity);

// A spawned generator's volume (a star system's planet): its generator's
// settings as JSON, read before the Inspector draws them; none: not one
std::optional<nlohmann::json> GeneratorSettings(Entity entity);

// After the Inspector drew it: the settings changed since `before` become
// this generator's own overrides in its edit layer, which its spawner applies
// over its template and point whenever it spawns it again
void OverrideGenerator(Entity entity, const nlohmann::json& before);

// Says its edits are its own, how many, and Revert All (its spawner makes
// it again from its template and point)
void DrawGeneratorOverrides(Entity entity);

}  // namespace InstanceEdits

#endif  // INSTANCE_EDITS_H
