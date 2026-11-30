#include "splat_material.h"

#include <glm/glm.hpp>

#include "engine/content/loaders/image_loader.h"
#include "engine/context/engine_context.h"
#include "engine/renderer/graphics_renderer.h"
#include "engine/renderer/texture/image_array.h"

namespace {

// Must match varying_splat.def.sc
struct SplatVertex {
  glm::vec3 position;
  glm::vec3 normal;
  glm::vec4 weights_low;  // layers 0-3
  glm::vec3 smooth_normal;  // the selection outline's
  glm::vec4 weights_high;  // layers 4-7
};
static_assert(sizeof(SplatVertex) == 17 * sizeof(float),
              "SplatVertex has unexpected padding");

const bgfx::VertexLayout& _Layout() {
  static bgfx::VertexLayout layout;
  if (layout.getStride() == 0)
    layout.begin()
        .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 4, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord1, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord2, 4, bgfx::AttribType::Float)
        .end();
  return layout;
}

}  // namespace

void SplatMaterial::Textures::Destroy() {
  if (bgfx::isValid(constants))
    bgfx::destroy(constants);
  if (bgfx::isValid(albedo))
    bgfx::destroy(albedo);
  constants = albedo = BGFX_INVALID_HANDLE;
}

SplatMaterial::Textures SplatMaterial::CreateTextures(
    const std::vector<Layer>& layers, std::string& error) {
  // Per layer (columns): row 0 the base colour, row 1 metallic, roughness,
  // 1 / tiling and 1 where it has an albedo map
  glm::vec4 constants[2][kLayers] = {};
  std::vector<Content::ImageData> images(kLayers);
  int width = 0, height = 0;
  for (int i = 0; i < kLayers && i < int(layers.size()); ++i) {
    const Content::MaterialData& material = layers[i].material;
    constants[0][i] = material.base_color;
    constants[1][i] = glm::vec4(material.metallic, material.roughness,
                                1.0f / std::max(layers[i].tiling, 0.01f), 0.0f);
    if (material.albedo_map.empty())
      continue;
    Content::ImageData image =
        Content::ImageLoader::LoadFile(material.albedo_map);
    if (!image.Valid() || image.format != Content::ImageFormat::RGBA8) {
      error += "Can't load " + material.albedo_map + "\n";
      continue;
    }
    if (width == 0) {
      width = image.width;
      height = image.height;
    } else if (image.width != width || image.height != height) {
      error += material.albedo_map + " is not " + std::to_string(width) +
               " x " + std::to_string(height) + "\n";
      continue;
    }
    constants[1][i].w = 1.0f;
    images[i] = std::move(image);
  }
  if (width == 0)
    width = height = 4;

  Textures textures;
  textures.constants = bgfx::createTexture2D(
      kLayers, 2, false, 1, bgfx::TextureFormat::RGBA32F,
      BGFX_SAMPLER_POINT | BGFX_SAMPLER_UVW_CLAMP,
      bgfx::copy(constants, sizeof(constants)));
  textures.albedo =
      CreateImageArray(images, width, height, glm::u8vec4(255));
  return textures;
}

Material SplatMaterial::Build(const Textures& textures) {
  auto& graphics = static_cast<GraphicsRenderer&>(EngineContext::Renderer());
  Material material;
  material.name = "Splat";
  material.program = EngineContext::Shader().LoadProgram(
      "splat", "vs_splat.bin", "fs_splat.bin");
  // Not registry textures: the fallbacks are the ones always bound. Must
  // match fs_splat.sc
  material.textures = {
      MaterialTexture{graphics.CreateUniform("s_layerConstants",
                                             bgfx::UniformType::Sampler),
                      0, INVALID_TEXTURE, textures.constants},
      MaterialTexture{graphics.CreateUniform("s_layerAlbedo",
                                             bgfx::UniformType::Sampler),
                      1, INVALID_TEXTURE, textures.albedo},
  };
  return material;
}

std::unique_ptr<Mesh> SplatMaterial::MakeMesh(
    const Geometry::MeshData& mesh, const std::vector<Weights>& weights) {
  std::vector<SplatVertex> vertices;
  vertices.reserve(mesh.vertices.size());
  for (size_t i = 0; i < mesh.vertices.size(); ++i) {
    const Geometry::VertexData& vertex = mesh.vertices[i];
    const Weights w = i < weights.size() ? weights[i] : Weights{};
    vertices.push_back({vertex.position, vertex.normal,
                        glm::vec4(w[0], w[1], w[2], w[3]), vertex.normal,
                        glm::vec4(w[4], w[5], w[6], w[7])});
  }
  return std::make_unique<Mesh>(vertices.data(),
                                static_cast<uint32_t>(vertices.size()),
                                _Layout(), mesh.indices);
}
