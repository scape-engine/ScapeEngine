#ifndef MATERIAL_H
#define MATERIAL_H

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include "engine/core/types/material_data.h"
#include "engine/renderer/texture/texture_registry.h"

// A texture a material binds to one stage of its program
struct MaterialTexture {
  bgfx::UniformHandle sampler = BGFX_INVALID_HANDLE;
  uint8_t stage = 0;
  TextureId texture = INVALID_TEXTURE;

  // Bound while the texture is unset or failed to load, so the sampler is
  // never left unbound (e.g. white for color/masks, flat normal for normals)
  bgfx::TextureHandle fallback = BGFX_INVALID_HANDLE;
  // Sampler flags (BGFX_SAMPLER_*) in place of the texture's own; UINT32_MAX:
  // the texture's
  uint32_t flags = UINT32_MAX;
};

// A material's programs for a depth pass, one per way a mesh draws
struct DepthPrograms {
  bgfx::ProgramHandle instanced = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle plain = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle skinned = BGFX_INVALID_HANDLE;
};

// A vec4 uniform value of a material
struct MaterialParam {
  bgfx::UniformHandle uniform = BGFX_INVALID_HANDLE;
  glm::vec4 value{0.0f};
};

// What a draw needs from its material: a program and the values it reads.
// Shading is entirely up to the program, so any shader can be used as a
// material (see StandardMaterial for the default PBR one)
struct Material {
  std::string name;
  bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
  // The same shading with the model matrix per instance (i_data0..3), for
  // instanced draws; invalid: the material only draws one mesh at a time
  bgfx::ProgramHandle instanced_program = BGFX_INVALID_HANDLE;
  // The same shading skinned by u_bones (DrawList::SetBones); invalid: skinned
  // meshes draw in their bind pose
  bgfx::ProgramHandle skinned_program = BGFX_INVALID_HANDLE;
  // Its own programs for the depth passes (pre-pass, shadows), e.g. to cut
  // out by alpha; invalid: the pass's own. A Mask material draws in them
  // only with its own (DrawList::DepthProgram)
  DepthPrograms pre_pass_programs;
  DepthPrograms shadow_programs;
  std::vector<MaterialTexture> textures;  // stages below MATERIAL_STAGE_COUNT
  std::vector<MaterialParam> params;
  // Opaque and Mask draw in the depth passes (pre-pass, shadows); Blend and
  // Additive draw after the opaque scene, without writing depth
  Content::MaterialBlend blend = Content::MaterialBlend::Opaque;
  // Blended draws go lowest order first (equal: as gathered)
  int order = 0;
  // Blended: drawn into the HDR layer (HdrLayerPass), its program writing
  // linear colour there, not display colour over the scene; the layer is
  // tone mapped over the scene at the lowest order drawing into it
  bool hdr_layer = false;
  bool double_sided = false;  // drawn unculled (DrawList::Cull)
  // Drawn from inside: its front faces culled, its back ones drawn (e.g. a
  // shell's far side)
  bool inside = false;
};

#endif  // MATERIAL_H
