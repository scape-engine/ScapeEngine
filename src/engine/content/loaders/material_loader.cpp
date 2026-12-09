#include "material_loader.h"

#include <assimp/DefaultIOSystem.h>
#include <assimp/GltfMaterial.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/Importer.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <system_error>

#include "engine/content/cache/image_cache.h"
#include "engine/content/loaders/image_loader.h"
#include "engine/core/logger.h"

namespace Content {

namespace {

struct TextureSource {
  std::string key;
  std::vector<std::string> udim_tiles;
};

std::string TextureReference(const aiMaterial* material,
                             std::initializer_list<aiTextureType> types) {
  aiString reference;
  for (aiTextureType type : types) {
    if (material->GetTexture(type, 0, &reference) == AI_SUCCESS)
      break;
    reference.Clear();
  }
  return reference.C_Str();
}

// Embedded images are decoded while the scene that owns them is alive.
std::string TextureKey(const aiScene* scene, const std::string& reference,
                       const std::string& model_path,
                       const std::filesystem::path& base_dir) {
  // Embedded: "*<index>" references, or the image name in some formats
  if (const aiTexture* embedded = scene->GetEmbeddedTexture(reference.c_str())) {
    const std::string key = model_path + "#" + reference;
    auto& cache = ImageCache::Instance();

    // Compressed (PNG, JPG, ...) when mHeight is 0, mWidth is the byte size
    if (!cache.Contains(key) && embedded->mHeight == 0) {
      cache.Put(key, ImageLoader::LoadMemory(embedded->pcData,
                                             embedded->mWidth));
    }

    // TODO: uncompressed embedded texels (mHeight > 0, BGRA aiTexel)
    return cache.Contains(key) ? key : std::string{};
  }

  // TODO: decode URL-encoded URIs (e.g. "%20")
  return (base_dir / reference).lexically_normal().string();
}

std::set<int> RequiredUdimTiles(const aiScene* scene,
                                unsigned int material_index,
                                const std::string& model_path) {
  std::set<int> tiles;
  const auto tile_for_uv = [&](const aiVector3D& uv) -> int {
    if (!std::isfinite(uv.x) || !std::isfinite(uv.y))
      return -1;
    const double u_tile = std::floor(static_cast<double>(uv.x));
    const double v_tile = std::floor(static_cast<double>(uv.y));
    if (u_tile < 0.0 || u_tile >= 10.0 || v_tile < 0.0 ||
        v_tile > 99.0) {
      return -1;
    }
    const int tile = 1001 + static_cast<int>(u_tile) +
                     10 * static_cast<int>(v_tile);
    return tile <= 1999 ? tile : -1;
  };

  for (unsigned int mesh_index = 0; mesh_index < scene->mNumMeshes;
       ++mesh_index) {
    const aiMesh* mesh = scene->mMeshes[mesh_index];
    if (mesh->mMaterialIndex != material_index ||
        !mesh->HasTextureCoords(0))
      continue;

    for (unsigned int face_index = 0; face_index < mesh->mNumFaces;
         ++face_index) {
      const aiFace& face = mesh->mFaces[face_index];
      if (face.mNumIndices == 0)
        continue;

      int min_u = 10;
      int max_u = -1;
      int min_v = 100;
      int max_v = -1;
      bool valid_face = true;
      for (unsigned int i = 0; i < face.mNumIndices; ++i) {
        const unsigned int vertex = face.mIndices[i];
        if (vertex >= mesh->mNumVertices) {
          valid_face = false;
          break;
        }
        const aiVector3D& uv = mesh->mTextureCoords[0][vertex];
        const int tile = tile_for_uv(uv);
        if (tile < 0) {
          valid_face = false;
          break;
        }
        const int offset = tile - 1001;
        const int u = offset % 10;
        const int v = offset / 10;
        min_u = std::min(min_u, u);
        max_u = std::max(max_u, u);
        min_v = std::min(min_v, v);
        max_v = std::max(max_v, v);
      }
      if (!valid_face) {
        Logger::getInstance().Log(
            LogLevel::Warning,
            "[MaterialLoader] UDIM UV outside supported tile range in " +
                model_path);
        return {};
      }
      for (int v = min_v; v <= max_v; ++v) {
        for (int u = min_u; u <= max_u; ++u) {
          const int tile = 1001 + u + 10 * v;
          if (tile <= 1999)
            tiles.insert(tile);
        }
      }
    }
  }
  return tiles;
}

TextureSource LoadTextureSource(const aiScene* scene,
                                const aiMaterial* material,
                                std::initializer_list<aiTextureType> types,
                                unsigned int material_index,
                                const std::string& model_path,
                                const std::filesystem::path& base_dir) {
  const std::string reference = TextureReference(material, types);
  if (reference.empty())
    return {};

  if (scene->GetEmbeddedTexture(reference.c_str()) ||
      reference.find("<UDIM>") == std::string::npos) {
    return {TextureKey(scene, reference, model_path, base_dir), {}};
  }

  // UDIM is an importer convention for external texture paths; the glTF
  // material schema itself only describes a single image per texture.
  const std::set<int> required =
      RequiredUdimTiles(scene, material_index, model_path);
  if (required.empty())
    return {};

  const int max_layer = *required.rbegin() - 1001;
  std::vector<std::string> tile_keys(static_cast<size_t>(max_layer + 1));
  bool found_tile = false;
  for (int tile : required) {
    std::string tile_reference = reference;
    const size_t marker = tile_reference.find("<UDIM>");
    tile_reference.replace(marker, 6, std::to_string(tile));
    const std::filesystem::path tile_path =
        (base_dir / tile_reference).lexically_normal();
    std::error_code error;
    if (!std::filesystem::exists(tile_path, error) || error) {
      Logger::getInstance().Log(
          LogLevel::Warning, "[MaterialLoader] Missing UDIM tile " +
                                 std::to_string(tile) + " for " + model_path);
      continue;
    }
    tile_keys[static_cast<size_t>(tile - 1001)] = tile_path.string();
    found_tile = true;
  }
  if (!found_tile)
    return {};
  return {{}, std::move(tile_keys)};
}

}  // namespace

std::vector<MaterialData> MaterialLoader::ExtractMaterials(
    const aiScene* scene, const std::string& model_path) {
  std::vector<MaterialData> materials;
  materials.reserve(scene->mNumMaterials);

  const std::filesystem::path base_dir =
      std::filesystem::path(model_path).parent_path();

  // Query Assimp's shading model
  for (unsigned int i = 0; i < scene->mNumMaterials; ++i) {
    const aiMaterial* ai_mat = scene->mMaterials[i];
    MaterialData mat;

    aiString name;
    if (ai_mat->Get(AI_MATKEY_NAME, name) == AI_SUCCESS)
      mat.name = name.C_Str();

    // Detect shading model to know which keys to query
    int shading_model = 0;
    ai_mat->Get(AI_MATKEY_SHADING_MODEL, shading_model);
    bool is_pbr = (shading_model == aiShadingMode_PBR_BRDF);

    // If shading model is unclear, check for PBR keys directly
    if (!is_pbr) {
      float metallic = 0.0f;
      is_pbr = (ai_mat->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS);
    }

    aiColor4D color;
    if (is_pbr) {
      if (ai_mat->Get(AI_MATKEY_BASE_COLOR, color) == AI_SUCCESS)
        mat.base_color = glm::vec4(color.r, color.g, color.b, color.a);
    } else {
      if (ai_mat->Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS)
        mat.base_color = glm::vec4(color.r, color.g, color.b, color.a);
    }

    // PBR factors
    if (is_pbr) {
      ai_mat->Get(AI_MATKEY_METALLIC_FACTOR, mat.metallic);
      ai_mat->Get(AI_MATKEY_ROUGHNESS_FACTOR, mat.roughness);
    } else {
      // Map Phong specular to rough approximation
      float shininess = 0.0f;
      if (ai_mat->Get(AI_MATKEY_SHININESS, shininess) == AI_SUCCESS)
        mat.roughness = 1.0f - glm::clamp(shininess / 256.0f, 0.0f, 1.0f);
    }

    // Texture slots. Assimp's glTF 2.0 importer stores metallic-roughness in
    // aiTextureType_GLTF_METALLIC_ROUGHNESS and occlusion in
    // aiTextureType_LIGHTMAP; the other types cover other formats
    const auto source = [&](std::initializer_list<aiTextureType> types) {
      return LoadTextureSource(scene, ai_mat, types, i, model_path, base_dir);
    };
    auto albedo = source({aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE});
    mat.albedo_map = std::move(albedo.key);
    mat.albedo_udim_tiles = std::move(albedo.udim_tiles);
    auto normal = source({aiTextureType_NORMALS});
    mat.normal_map = std::move(normal.key);
    mat.normal_udim_tiles = std::move(normal.udim_tiles);
    auto metallic_roughness =
        source({aiTextureType_GLTF_METALLIC_ROUGHNESS, aiTextureType_UNKNOWN});
    mat.metallic_roughness_map = std::move(metallic_roughness.key);
    mat.metallic_roughness_udim_tiles =
        std::move(metallic_roughness.udim_tiles);
    auto ao = source({aiTextureType_LIGHTMAP, aiTextureType_AMBIENT_OCCLUSION});
    mat.ao_map = std::move(ao.key);
    mat.ao_udim_tiles = std::move(ao.udim_tiles);
    auto emissive_source = source({aiTextureType_EMISSIVE});
    mat.emissive_map = std::move(emissive_source.key);
    mat.emissive_udim_tiles = std::move(emissive_source.udim_tiles);

    aiColor3D emissive;
    if (ai_mat->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS)
      mat.emissive = glm::vec3(emissive.r, emissive.g, emissive.b);
    ai_mat->Get(AI_MATKEY_EMISSIVE_INTENSITY, mat.emissive_strength);

    // glTF alpha mode; an unlit blended material adds its light
    mat.unlit = shading_model == aiShadingMode_Unlit;
    aiString alpha_mode;
    if (ai_mat->Get(AI_MATKEY_GLTF_ALPHAMODE, alpha_mode) == AI_SUCCESS) {
      const std::string mode = alpha_mode.C_Str();
      if (mode == "MASK")
        mat.blend = MaterialBlend::Mask;
      else if (mode == "BLEND")
        mat.blend = mat.unlit ? MaterialBlend::Additive : MaterialBlend::Blend;
    }
    ai_mat->Get(AI_MATKEY_GLTF_ALPHACUTOFF, mat.alpha_cutoff);
    int two_sided = 0;
    if (ai_mat->Get(AI_MATKEY_TWOSIDED, two_sided) == AI_SUCCESS)
      mat.double_sided = two_sided != 0;

    // ? store on MaterialData for shader selection later
    mat.is_pbr = is_pbr;
    materials.push_back(mat);
  }

  Logger::getInstance().Log(LogLevel::Debug,
                            "[MaterialLoader] Extracted " +
                                std::to_string(materials.size()) +
                                " materials from " + model_path);

  return materials;
}

std::vector<MaterialData> MaterialLoader::LoadFromScene(
    const std::string& path) {
  Assimp::Importer importer;

  // Extract base directory and set it as the working path
  std::string base_dir = path.substr(0, path.find_last_of("/\\") + 1);
  Logger::getInstance().Log(
      LogLevel::Debug, "[MaterialLoader] Loading from base_dir: " + base_dir);

  const aiScene* scene = importer.ReadFile(
      path, aiProcess_Triangulate | aiProcess_GenSmoothNormals |
                aiProcess_JoinIdenticalVertices | aiProcess_CalcTangentSpace);

  if (!scene || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) ||
      !scene->mRootNode) {
    Logger::getInstance().Log(LogLevel::Error,
                              "[MaterialLoader] Failed to load scene: " + path +
                                  " - " + importer.GetErrorString());
    return {};
  }

  return ExtractMaterials(scene, path);
}

}  // namespace Content