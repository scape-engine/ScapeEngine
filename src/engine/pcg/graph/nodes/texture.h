#ifndef PCG_NODES_TEXTURE_H
#define PCG_NODES_TEXTURE_H

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <span>
#include <sstream>
#include <string>

#include <bx/math.h>
#include <glm/gtc/constants.hpp>

#include "../node_types.h"
#include "api/procedural_texture.h"
#include "content_json.h"
#include "engine/content/image_data.h"
#include "engine/content/loaders/image_loader.h"
#include "engine/math/colour_space.h"
#include "engine/math/gradient.h"
#include "engine/pcg/texture/texture_graph.h"

// A texture graph's nodes (TextureGraph): colours, patterns over the UV
// (Input X and Input Y, 0 to 1 across the image, top row first), images and
// worldgen's layered procedural texture. Blender's texture and colour nodes
// stand behind most of them
namespace PCG {

namespace TextureNodes {

using Context = GraphRuntime::ProcessContext;
using Type = NodeType::Param::Type;

inline const glm::vec4 kBlack{0.0f, 0.0f, 0.0f, 1.0f};
inline const glm::vec4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};

// An Enum param's place among its items (0 when it isn't one)
inline int EnumIndex(const CompileContext& ctx, uint32_t param,
                     const std::vector<std::string>& items) {
  const std::string& value = std::get<std::string>(ctx.GetParam(param));
  for (size_t i = 0; i < items.size(); ++i)
    if (items[i] == value)
      return static_cast<int>(i);
  return 0;
}

// Params of a node that only picks among choices
struct Choices {
  int a, b, c;
};

// Writes colour `c` into output lanes `first`..first+3 at sample `s`
inline void Put(Context& ctx, uint32_t first, uint32_t s, const glm::vec4& c) {
  for (int lane = 0; lane < 4; ++lane)
    ctx.Output(first + lane)[s] = c[lane];
}

inline glm::vec4 Get(const Context& ctx, uint32_t first, uint32_t s) {
  return {ctx.Input(first)[s], ctx.Input(first + 1)[s],
          ctx.Input(first + 2)[s], ctx.Input(first + 3)[s]};
}

inline float Luminance(const glm::vec4& c) {
  return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

// An RGBA8 image read at (u, v), repeating or clamped, blended between its
// four nearest texels or the nearest
// An RGBA8 or RGBA16F image at (u, v), linear: an 8-bit `srgb` image's
// colours decoded first (float images are linear already)
inline glm::vec4 SampleImage(const Content::ImageData& image, float u, float v,
                        bool repeat, bool linear, bool srgb = false) {
  const bool half = image.format == Content::ImageFormat::RGBA16F;
  const int w = image.width, h = image.height;
  const auto texel = [&](int x, int y) {
    if (repeat) {
      x = ((x % w) + w) % w;
      y = ((y % h) + h) % h;
    } else {
      x = std::clamp(x, 0, w - 1);
      y = std::clamp(y, 0, h - 1);
    }
    const size_t at = (static_cast<size_t>(y) * w + x) * 4;
    if (half) {
      const auto* p = reinterpret_cast<const uint16_t*>(image.pixels.data());
      return glm::vec4(bx::halfToFloat(p[at]), bx::halfToFloat(p[at + 1]),
                       bx::halfToFloat(p[at + 2]), bx::halfToFloat(p[at + 3]));
    }
    const uint8_t* p = &image.pixels[at];
    if (srgb)
      return glm::vec4(Math::SRGBByteToLinear(p[0]),
                       Math::SRGBByteToLinear(p[1]),
                       Math::SRGBByteToLinear(p[2]), p[3] / 255.0f);
    return glm::vec4(p[0], p[1], p[2], p[3]) / 255.0f;
  };
  const float x = u * w - 0.5f, y = v * h - 0.5f;
  if (!linear)
    return texel(static_cast<int>(std::floor(x + 0.5f)),
                 static_cast<int>(std::floor(y + 0.5f)));
  const int x0 = static_cast<int>(std::floor(x)),
            y0 = static_cast<int>(std::floor(y));
  const float fx = x - x0, fy = y - y0;
  return glm::mix(glm::mix(texel(x0, y0), texel(x0 + 1, y0), fx),
                  glm::mix(texel(x0, y0 + 1), texel(x0 + 1, y0 + 1), fx), fy);
}

// An image as RGBA8 (R8 spread to grey, RGBA16F clamped to 0 to 1 as it
// is); false when it can't be
inline bool ToRGBA8(Content::ImageData& image) {
  if (!image.Valid())
    return false;
  if (image.format == Content::ImageFormat::RGBA8)
    return true;
  if (image.format == Content::ImageFormat::RGBA16F) {
    const auto* halves = reinterpret_cast<const uint16_t*>(image.pixels.data());
    std::vector<uint8_t> rgba(image.pixels.size() / 2);
    for (size_t i = 0; i < rgba.size(); ++i)
      rgba[i] = static_cast<uint8_t>(std::lround(
          std::clamp(bx::halfToFloat(halves[i]), 0.0f, 1.0f) * 255.0f));
    image.pixels = std::move(rgba);
    image.format = Content::ImageFormat::RGBA8;
    return true;
  }
  if (image.format != Content::ImageFormat::R8)
    return false;
  std::vector<uint8_t> rgba(image.pixels.size() * 4);
  for (size_t i = 0; i < image.pixels.size(); ++i)
    rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = image.pixels[i],
             rgba[i * 4 + 3] = 255;
  image.pixels = std::move(rgba);
  image.format = Content::ImageFormat::RGBA8;
  return true;
}

inline float Hash(int x, int y) {
  uint32_t h = static_cast<uint32_t>(x) * 374761393u +
               static_cast<uint32_t>(y) * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return static_cast<float>((h ^ (h >> 16)) & 0xffffff) / 16777215.0f;
}

// RGB <-> HSV, hue 0 to 1
inline glm::vec3 ToHsv(const glm::vec3& c) {
  const float high = std::max({c.r, c.g, c.b});
  const float low = std::min({c.r, c.g, c.b});
  const float range = high - low;
  float h = 0.0f;
  if (range > 0.0f) {
    if (high == c.r)
      h = std::fmod((c.g - c.b) / range, 6.0f);
    else if (high == c.g)
      h = (c.b - c.r) / range + 2.0f;
    else
      h = (c.r - c.g) / range + 4.0f;
    h /= 6.0f;
    if (h < 0.0f)
      h += 1.0f;
  }
  return {h, high > 0.0f ? range / high : 0.0f, high};
}

inline glm::vec3 FromHsv(const glm::vec3& hsv) {
  const float h = (hsv.x - std::floor(hsv.x)) * 6.0f;
  const float c = hsv.z * hsv.y;
  const float x = c * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f));
  glm::vec3 rgb = h < 1.0f   ? glm::vec3(c, x, 0)
                  : h < 2.0f ? glm::vec3(x, c, 0)
                  : h < 3.0f ? glm::vec3(0, c, x)
                  : h < 4.0f ? glm::vec3(0, x, c)
                  : h < 5.0f ? glm::vec3(x, 0, c)
                             : glm::vec3(c, 0, x);
  return rgb + (hsv.z - c);
}

inline const std::vector<std::string> kBlends = {
    "Mix",     "Multiply", "Add",     "Subtract",  "Screen",
    "Overlay", "Darken",   "Lighten", "Difference"};

inline glm::vec3 Blend(int mode, const glm::vec3& a, const glm::vec3& b) {
  switch (mode) {
    case 1: return a * b;
    case 2: return a + b;
    case 3: return a - b;
    case 4: return 1.0f - (1.0f - a) * (1.0f - b);
    case 5:
      return glm::mix(2.0f * a * b, 1.0f - 2.0f * (1.0f - a) * (1.0f - b),
                      glm::step(0.5f, a));
    case 6: return glm::min(a, b);
    case 7: return glm::max(a, b);
    case 8: return glm::abs(a - b);
    default: return b;
  }
}

// What a Layered Texture node composites from, read at compile; its images
// made once per seed
struct Layered {
  Worldgen::TextureContent content;
  Worldgen::TextureInput input;
  std::filesystem::path folder;  // its layers' files are under it
  struct Images {
    Content::ImageData colour, normal, masks;
  };
  std::mutex mutex;
  std::map<uint64_t, Images> made;
  std::map<std::string, Worldgen::TextureImage> files;

  const Images& For(uint64_t seed) {
    std::lock_guard lock(mutex);
    if (auto it = made.find(seed); it != made.end())
      return it->second;
    Worldgen::TextureInput at = input;
    at.seed = seed;
    const Worldgen::ProceduralTexture texture =
        Worldgen::BuildProceduralTexture(content, at);
    const auto load = [&](const std::string& file)
        -> const Worldgen::TextureImage* {
      auto it = files.find(file);
      if (it == files.end()) {
        Content::ImageData image =
            Content::ImageLoader::LoadFile(folder / file);
        Worldgen::TextureImage read;
        if (ToRGBA8(image)) {
          read.width = image.width;
          read.height = image.height;
          read.rgba = std::move(image.pixels);
        }
        it = files.emplace(file, std::move(read)).first;
      }
      return it->second.rgba.empty() ? nullptr : &it->second;
    };
    const auto convert = [](Worldgen::TextureImage made) {
      Content::ImageData image;
      image.width = static_cast<uint16_t>(made.width);
      image.height = static_cast<uint16_t>(made.height);
      image.pixels = std::move(made.rgba);
      return image;
    };
    Images& images = made[seed];
    images.colour = convert(Worldgen::CompositeTexture(texture, load));
    images.normal = convert(
        Worldgen::CompositeMap(texture, Worldgen::TextureMap::Normal, load));
    images.masks = convert(
        Worldgen::CompositeMap(texture, Worldgen::TextureMap::Masks, load));
    return images;
  }
};

}  // namespace TextureNodes

inline void RegisterTextureNodes(std::span<NodeType> types) {
  using namespace TextureNodes;
  const auto make = [&](NodeTypeID id, const char* name,
                        Category category = Category::TEXTURE) -> NodeType& {
    NodeType& t = types[static_cast<size_t>(id)];
    t.name = name;
    t.category = category;
    return t;
  };

  // What the texture is: its input's colour at each pixel
  {
    NodeType& t = make(NodeTypeID::OutputColour, "Output Colour",
                       Category::OUTPUT);
    t.inputs = {{"colour", kBlack}};
  }

  // A shader graph's surface (ShaderGraph), as Blender's Principled BSDF
  // into its Material Output: the lit model's inputs. Normal: a tangent
  // space normal map's colour (unlinked: the mesh's own). As a texture its
  // base colour is the image (the first input, as Output Colour's)
  {
    NodeType& t = make(NodeTypeID::MaterialOutput, "Material Output",
                       Category::OUTPUT);
    t.inputs = {{"base colour", glm::vec4(0.8f, 0.8f, 0.8f, 1.0f)},
                {"metallic", 0.0f},
                {"roughness", 0.5f},
                {"normal", glm::vec4(0.5f, 0.5f, 1.0f, 1.0f)},
                {"emission", kBlack},
                {"alpha", 1.0f},
                {"occlusion", 1.0f}};
  }

  // Exposed inputs: their value here unless whatever uses the texture
  // gives one by name (TextureGraph's inputs); GraphRuntime::Compile makes
  // them constants
  {
    NodeType& t = make(NodeTypeID::ValueInput, "Value Input", Category::INPUT);
    t.outputs = {{"value"}};
    t.params = {{"name", Type::Text, std::string("Value")},
                {"value", Type::Float, 0.0f}};
  }
  {
    NodeType& t =
        make(NodeTypeID::ColourInput, "Colour Input", Category::INPUT);
    t.outputs = {{"colour", kWhite}};
    t.params = {{"name", Type::Text, std::string("Colour")},
                {"colour", Type::Colour, kWhite}};
  }

  {
    NodeType& t = make(NodeTypeID::RGB, "RGB");
    t.outputs = {{"colour", kWhite}};
    t.params = {{"colour", Type::Colour, kWhite}};
    t.compile_func = [](CompileContext& ctx) {
      const glm::vec4 c = std::get<glm::vec4>(ctx.GetParam(0));
      struct { float c[4]; } p{{c.r, c.g, c.b, c.a}};
      ctx.SetParams(p);
    };
    t.process_buffer_func = [](Context& ctx) {
      struct P { float c[4]; };
      const P& p = ctx.GetParams<P>();
      for (uint32_t lane = 0; lane < 4; ++lane)
        std::fill(ctx.Output(lane), ctx.Output(lane) + ctx.Count(), p.c[lane]);
    };
  }

  {
    NodeType& t = make(NodeTypeID::SeparateColour, "Separate Colour");
    t.inputs = {{"colour", kBlack}};
    t.outputs = {{"r"}, {"g"}, {"b"}, {"a"}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t lane = 0; lane < 4; ++lane)
        std::memcpy(ctx.Output(lane), ctx.Input(lane),
                    ctx.Count() * sizeof(float));
    };
  }
  {
    NodeType& t = make(NodeTypeID::CombineColour, "Combine Colour");
    t.inputs = {{"r"}, {"g"}, {"b"}, {"a", 1.0f}};
    t.outputs = {{"colour", kBlack}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t lane = 0; lane < 4; ++lane)
        std::memcpy(ctx.Output(lane), ctx.Input(lane),
                    ctx.Count() * sizeof(float));
    };
  }
  {
    NodeType& t = make(NodeTypeID::ColourToValue, "Colour To Value");
    t.inputs = {{"colour", kBlack}};
    t.outputs = {{"value"}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t s = 0; s < ctx.Count(); ++s)
        ctx.Output(0)[s] = Luminance(Get(ctx, 0, s));
    };
  }

  // A value through a gradient of colours (Blender's Color Ramp)
  {
    NodeType& t = make(NodeTypeID::ColourRamp, "Colour Ramp");
    t.inputs = {{"fac", 0.5f}};
    t.outputs = {{"colour", kBlack}};
    t.params = {{"gradient", Type::Gradient, Math::Gradient{}}};
    t.compile_func = [](CompileContext& ctx) {
      auto* gradient =
          new Math::Gradient(std::get<Math::Gradient>(ctx.GetParam(0)));
      ctx.AddDeleteCleanup(gradient);
      ctx.SetParams(static_cast<const Math::Gradient*>(gradient));
    };
    t.process_buffer_func = [](Context& ctx) {
      const Math::Gradient* gradient = ctx.GetParams<const Math::Gradient*>();
      for (uint32_t s = 0; s < ctx.Count(); ++s)
        Put(ctx, 0, s, Math::Evaluate(*gradient, ctx.Input(0)[s]));
    };
  }

  // b over a by a blend mode, by fac (alpha: mixed)
  {
    NodeType& t = make(NodeTypeID::MixColour, "Mix Colour");
    t.inputs = {{"fac", 0.5f}, {"a", kBlack}, {"b", kWhite}};
    t.outputs = {{"colour", kBlack}};
    t.params = {{"blend", Type::Enum, kBlends[0]},
                {"clamp", Type::Bool, false}};
    t.params[0].enum_items = kBlends;
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(Choices{EnumIndex(ctx, 0, kBlends),
                            std::get<bool>(ctx.GetParam(1)) ? 1 : 0});
    };
    t.process_buffer_func = [](Context& ctx) {
      const Choices& p = ctx.GetParams<Choices>();
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const float fac = ctx.Input(0)[s];
        const glm::vec4 a = Get(ctx, 1, s), b = Get(ctx, 5, s);
        glm::vec3 rgb = glm::mix(glm::vec3(a),
                                  Blend(p.a, glm::vec3(a), glm::vec3(b)), fac);
        if (p.b)
          rgb = glm::clamp(rgb, 0.0f, 1.0f);
        Put(ctx, 0, s, glm::vec4(rgb, glm::mix(a.a, b.a, fac)));
      }
    };
  }

  // Hue turned by hue - 0.5, saturation and value scaled (Blender's)
  {
    NodeType& t = make(NodeTypeID::HSV, "Hue Saturation Value");
    t.inputs = {{"colour", kWhite}, {"hue", 0.5f}, {"saturation", 1.0f},
                {"value", 1.0f}, {"fac", 1.0f}};
    t.outputs = {{"colour", kBlack}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const glm::vec4 c = Get(ctx, 0, s);
        glm::vec3 hsv = ToHsv(glm::vec3(c));
        hsv.x += ctx.Input(4)[s] - 0.5f;
        hsv.y = std::clamp(hsv.y * ctx.Input(5)[s], 0.0f, 1.0f);
        hsv.z *= ctx.Input(6)[s];
        Put(ctx, 0, s,
            glm::vec4(glm::mix(glm::vec3(c), FromHsv(hsv), ctx.Input(7)[s]),
                      c.a));
      }
    };
  }
  {
    NodeType& t = make(NodeTypeID::InvertColour, "Invert Colour");
    t.inputs = {{"fac", 1.0f}, {"colour", kBlack}};
    t.outputs = {{"colour", kBlack}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const glm::vec4 c = Get(ctx, 1, s);
        Put(ctx, 0, s,
            glm::vec4(glm::mix(glm::vec3(c), 1.0f - glm::vec3(c),
                               ctx.Input(0)[s]),
                      c.a));
      }
    };
  }

  // The UV scaled and turned about the middle, then moved
  {
    NodeType& t = make(NodeTypeID::UVTransform, "UV Transform");
    t.inputs = {{"x"}, {"y"}, {"scale x", 1.0f}, {"scale y", 1.0f},
                {"rotation"}, {"offset x"}, {"offset y"}};
    t.outputs = {{"x"}, {"y"}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const float turn = glm::radians(ctx.Input(4)[s]);
        const float x = (ctx.Input(0)[s] - 0.5f) * ctx.Input(2)[s];
        const float y = (ctx.Input(1)[s] - 0.5f) * ctx.Input(3)[s];
        const float c = std::cos(turn), n = std::sin(turn);
        ctx.Output(0)[s] = x * c - y * n + 0.5f + ctx.Input(5)[s];
        ctx.Output(1)[s] = x * n + y * c + 0.5f + ctx.Input(6)[s];
      }
    };
  }

  // Squares `scale` to a side across the UV
  {
    NodeType& t = make(NodeTypeID::Checker, "Checker Texture");
    t.inputs = {{"x"}, {"y"}, {"scale", 8.0f}, {"a", kWhite}, {"b", kBlack}};
    t.outputs = {{"colour", kBlack}, {"fac"}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const float scale = ctx.Input(2)[s];
        const int cell = static_cast<int>(std::floor(ctx.Input(0)[s] * scale)) +
                         static_cast<int>(std::floor(ctx.Input(1)[s] * scale));
        const bool odd = (cell & 1) != 0;
        Put(ctx, 0, s, odd ? Get(ctx, 7, s) : Get(ctx, 3, s));
        ctx.Output(4)[s] = odd ? 0.0f : 1.0f;
      }
    };
  }

  // Rows of bricks `scale` high across the UV, `aspect` times as wide as
  // high, each row moved along by `row offset` of a brick; fac 1 on a
  // brick, 0 in the mortar; cell a value per brick, 0 to 1
  {
    NodeType& t = make(NodeTypeID::Brick, "Brick Texture");
    t.inputs = {{"x"}, {"y"}, {"scale", 8.0f}, {"aspect", 2.0f},
                {"mortar", 0.05f}, {"row offset", 0.5f}};
    t.outputs = {{"fac"}, {"cell"}};
    t.process_buffer_func = [](Context& ctx) {
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const float scale = ctx.Input(2)[s];
        const float aspect = std::max(ctx.Input(3)[s], 1e-3f);
        const float y = ctx.Input(1)[s] * scale;
        const int row = static_cast<int>(std::floor(y));
        const float x =
            ctx.Input(0)[s] * scale / aspect + row * ctx.Input(5)[s];
        const int column = static_cast<int>(std::floor(x));
        const float mortar = ctx.Input(4)[s];
        const float fx = (x - column) * aspect, fy = y - row;
        const float edge = std::min({fx, aspect - fx, fy, 1.0f - fy});
        ctx.Output(0)[s] = edge < mortar ? 0.0f : 1.0f;
        ctx.Output(1)[s] = Hash(column, row);
      }
    };
  }

  // A ramp over the UV
  {
    static const std::vector<std::string> kKinds = {
        "Linear", "Quadratic", "Diagonal", "Radial", "Spherical"};
    NodeType& t = make(NodeTypeID::GradientTexture, "Gradient Texture");
    t.inputs = {{"x"}, {"y"}};
    t.outputs = {{"fac"}};
    t.params = {{"kind", Type::Enum, kKinds[0]}};
    t.params[0].enum_items = kKinds;
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(Choices{EnumIndex(ctx, 0, kKinds)});
    };
    t.process_buffer_func = [](Context& ctx) {
      const int kind = ctx.GetParams<Choices>().a;
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const float x = ctx.Input(0)[s], y = ctx.Input(1)[s];
        const float dx = x - 0.5f, dy = y - 0.5f;
        float f = x;
        if (kind == 1)
          f = x * x;
        else if (kind == 2)
          f = (x + y) * 0.5f;
        else if (kind == 3)
          f = std::atan2(dy, dx) / (2.0f * glm::pi<float>()) + 0.5f;
        else if (kind == 4)
          f = std::max(0.0f, 1.0f - 2.0f * std::sqrt(dx * dx + dy * dy));
        ctx.Output(0)[s] = std::clamp(f, 0.0f, 1.0f);
      }
    };
  }

  // Bands or rings `scale` times across the UV, wobbled by distortion
  {
    static const std::vector<std::string> kKinds = {"Bands", "Rings"};
    static const std::vector<std::string> kProfiles = {"Sine", "Saw",
                                                       "Triangle"};
    NodeType& t = make(NodeTypeID::Wave, "Wave Texture");
    t.inputs = {{"x"}, {"y"}, {"scale", 4.0f}, {"distortion"}};
    t.outputs = {{"fac"}};
    t.params = {{"kind", Type::Enum, kKinds[0]},
                {"profile", Type::Enum, kProfiles[0]}};
    t.params[0].enum_items = kKinds;
    t.params[1].enum_items = kProfiles;
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(
          Choices{EnumIndex(ctx, 0, kKinds), EnumIndex(ctx, 1, kProfiles)});
    };
    t.process_buffer_func = [](Context& ctx) {
      const Choices& p = ctx.GetParams<Choices>();
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const float x = ctx.Input(0)[s], y = ctx.Input(1)[s];
        float n = p.a == 1
                      ? std::sqrt((x - 0.5f) * (x - 0.5f) +
                                  (y - 0.5f) * (y - 0.5f)) * 2.0f
                      : x;
        n = n * ctx.Input(2)[s] +
            ctx.Input(3)[s] * std::sin((x + y) * 17.0f) * 0.25f;
        const float frac = n - std::floor(n);
        ctx.Output(0)[s] =
            p.b == 1   ? frac
            : p.b == 2 ? 1.0f - std::fabs(2.0f * frac - 1.0f)
                       : 0.5f - 0.5f * std::cos(2.0f * glm::pi<float>() * n);
      }
    };
  }

  // An image file read at the UV
  {
    static const std::vector<std::string> kWraps = {"Repeat", "Clamp"};
    static const std::vector<std::string> kFilters = {"Linear", "Closest"};
    // Blender's image colour space: a colour image's sRGB decoded, a data
    // image's (normals, masks) values as they are
    static const std::vector<std::string> kSpaces = {"sRGB", "Non-Color"};
    NodeType& t = make(NodeTypeID::ImageSample, "Image Texture");
    t.inputs = {{"x"}, {"y"}};
    t.outputs = {{"colour", kBlack}, {"alpha"}};
    t.params = {{"file", Type::File, std::string()},
                {"wrap", Type::Enum, kWraps[0]},
                {"filter", Type::Enum, kFilters[0]},
                {"colour space", Type::Enum, kSpaces[0]}};
    t.params[3].enum_items = kSpaces;
    t.params[0].extensions = {".png", ".jpg", ".jpeg", ".tga", ".bmp",
                              ".gif", ".hdr", ".texture"};
    t.params[1].enum_items = kWraps;
    t.params[2].enum_items = kFilters;
    t.compile_func = [](CompileContext& ctx) {
      struct P {
        const Content::ImageData* image;
        int repeat, linear, srgb;
      };
      auto* image = new Content::ImageData(Content::ImageLoader::LoadFile(
          std::get<std::string>(ctx.GetParam(0))));
      ctx.AddDeleteCleanup(image);
      // Float images as they are; others as 8-bit
      if (image->format != Content::ImageFormat::RGBA16F &&
          !ToRGBA8(*image)) {
        ctx.MakeError("The image can't be read: " +
                      std::get<std::string>(ctx.GetParam(0)));
        return;
      }
      ctx.SetParams(P{image, EnumIndex(ctx, 1, kWraps) == 0,
                      EnumIndex(ctx, 2, kFilters) == 0,
                      EnumIndex(ctx, 3, kSpaces) == 0});
    };
    t.process_buffer_func = [](Context& ctx) {
      struct P {
        const Content::ImageData* image;
        int repeat, linear, srgb;
      };
      const P& p = ctx.GetParams<P>();
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const glm::vec4 c = SampleImage(*p.image, ctx.Input(0)[s], ctx.Input(1)[s],
                                   p.repeat, p.linear, p.srgb);
        Put(ctx, 0, s, c);
        ctx.Output(4)[s] = c.a;
      }
    };
  }

  // Worldgen's layered procedural texture: per layer an option picked by
  // weight from the seed, recoloured from the palettes, blended in order;
  // its normal and mask maps blended alike (composited in their stored
  // sRGB as the game does, then the colour decoded to linear; the normal
  // and masks as they are). Its layers: a texture list
  // file's (their images beside it), else the node's own (JSON, as such a
  // file; images under the project); its palettes and the rest of the
  // input as JSON (worldgen's TextureInput). The seed pin's bits are the
  // seed
  {
    NodeType& t = make(NodeTypeID::LayeredTexture, "Layered Texture");
    t.inputs = {{"x"}, {"y"}, {"seed"}};
    t.outputs = {{"colour", kBlack}, {"normal", glm::vec4(0.5f, 0.5f, 1, 1)},
                 {"masks", kBlack}};
    t.params = {{"file", Type::File, std::string()},
                {"layers", Type::Text, std::string()},
                {"input", Type::Text, std::string()}};
    t.params[0].extensions = {".json"};
    t.compile_func = [](CompileContext& ctx) {
      auto* layered = new Layered();
      ctx.AddDeleteCleanup(layered);
      const std::string& file = std::get<std::string>(ctx.GetParam(0));
      std::string text = std::get<std::string>(ctx.GetParam(1));
      layered->folder = TextureGraph::Root();
      if (!file.empty()) {
        std::ifstream in(file);
        std::stringstream read;
        read << in.rdbuf();
        text = read.str();
        layered->folder = std::filesystem::path(file).parent_path();
      }
      std::string error;
      if (text.empty() ||
          !Worldgen::Json::LoadTextureContent(text, layered->content, &error)) {
        ctx.MakeError("No layers" + (error.empty() ? "" : ": " + error));
        return;
      }
      const std::string& input = std::get<std::string>(ctx.GetParam(2));
      if (!input.empty() &&
          !Worldgen::Json::LoadTextureInput(input, layered->input, &error)) {
        ctx.MakeError("The input doesn't read: " + error);
        return;
      }
      ctx.SetParams(layered);
    };
    t.process_buffer_func = [](Context& ctx) {
      Layered* layered = ctx.GetParams<Layered*>();
      uint32_t bits = 0;
      const float seed = ctx.Count() ? ctx.Input(2)[0] : 0.0f;
      std::memcpy(&bits, &seed, sizeof(bits));
      const Layered::Images& images = layered->For(bits);
      const Content::ImageData* maps[] = {&images.colour, &images.normal,
                                          &images.masks};
      const glm::vec4 empty[] = {kBlack, glm::vec4(0.5f, 0.5f, 1, 1), kBlack};
      for (uint32_t s = 0; s < ctx.Count(); ++s)
        for (uint32_t m = 0; m < 3; ++m)
          Put(ctx, m * 4, s,
              maps[m]->Valid() ? SampleImage(*maps[m], ctx.Input(0)[s],
                                        ctx.Input(1)[s], true, true, m == 0)
                               : empty[m]);
    };
  }

  // A height's tangent-space normal map (Substance's Normal, Blender's
  // Bump): its slope from the height read `distance` along x and along y,
  // steeper by `strength`, packed 0 to 1 (flat: 0.5, 0.5, 1). Green up is
  // OpenGL's convention, down DirectX's. The compiler reads the height
  // beside each sample by copying what makes it with the position moved
  // (ExpandGraph), so it works on any graph; a shader takes the slope from
  // the screen's derivatives instead
  {
    static const std::vector<std::string> kGreen = {"OpenGL (Y+)",
                                                     "DirectX (Y-)"};
    struct Params {
      float strength;
      float distance;
      float green;  // +1 or -1
    };
    const auto params = [](NodeType& t) {
      t.params = {{"strength", Type::Float, 0.1f, 0.0f, 10.0f, true},
                  {"distance", Type::Float, 0.002f, 0.0001f, 1.0f, true},
                  {"green", Type::Enum, kGreen[0]}};
      t.params.back().enum_items = kGreen;
      t.outputs = {{"normal", glm::vec4(0.5f, 0.5f, 1.0f, 1.0f)}};
      t.compile_func = [](CompileContext& ctx) {
        ctx.SetParams(Params{std::get<float>(ctx.GetParam(0)),
                             std::max(1e-6f, std::get<float>(ctx.GetParam(1))),
                             EnumIndex(ctx, 2, kGreen) == 0 ? 1.0f : -1.0f});
      };
    };
    {
      NodeType& t = make(NodeTypeID::NormalFromHeight, "Normal From Height");
      t.inputs = {{"height"}};
      params(t);
      // Only while its height is unlinked (ExpandGraph swaps it otherwise)
      t.process_buffer_func = [](Context& ctx) {
        for (uint32_t s = 0; s < ctx.Count(); ++s)
          Put(ctx, 0, s, glm::vec4(0.5f, 0.5f, 1.0f, 1.0f));
      };
    }
    {
      NodeType& t = make(NodeTypeID::NormalSamples, "Normal Samples");
      t.internal = true;
      t.inputs = {{"height"}, {"height +x"}, {"height +y"}};
      params(t);
      t.process_buffer_func = [](Context& ctx) {
        const Params& p = ctx.GetParams<Params>();
        for (uint32_t s = 0; s < ctx.Count(); ++s) {
          const float h = ctx.Input(0)[s];
          const float gx = (ctx.Input(1)[s] - h) / p.distance;
          // y runs down the image: up is -y
          const float gy = (ctx.Input(2)[s] - h) / p.distance;
          const glm::vec3 n = glm::normalize(glm::vec3(
              -gx * p.strength, p.green * gy * p.strength, 1.0f));
          Put(ctx, 0, s, glm::vec4(n * 0.5f + 0.5f, 1.0f));
        }
      };
    }
  }
}

}  // namespace PCG

#endif  // PCG_NODES_TEXTURE_H
