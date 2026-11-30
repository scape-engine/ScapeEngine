#include "../node_types.h"

#include <FastNoise/FastNoise.h>
#include <string>

#include "../../operators/fbm.h"
#include "engine/math/noise/OpenSimplex2S.hpp"

namespace PCG {
// TODO: 3D noise (FN2_Simplex3D, FN2_Perlin3D), once graphs make volumes

// Most noise nodes' params: the seed, and how many cycles per metre
struct SeedFrequency {
  int seed;
  float frequency;
};

inline std::vector<NodeType::Param> _SeedFrequency() {
  return {{"seed", NodeType::Param::Type::Int, 12345},
          {"frequency", NodeType::Param::Type::Float, 0.01f, 0.001f, 1.0f,
           true}};
}

inline void _CompileSeedFrequency(CompileContext& ctx) {
  ctx.SetParams(SeedFrequency{std::get<int>(ctx.GetParam(0)),
                              std::get<float>(ctx.GetParam(1))});
}

// A FastNoise2 generator's 2D noise as a node, its defaults otherwise; one
// generator per thread (the seed goes in with each sample)
template <typename Generator, NodeTypeID kId>
void _RegisterFN2(std::span<NodeType> types, const char* name) {
  NodeType& t = types[static_cast<size_t>(kId)];
  t.name = name;
  t.category = Category::NOISE;
  t.inputs = {{"x", 0.0f}, {"y", 0.0f}};
  t.outputs = {{"value"}};
  t.params = _SeedFrequency();
  t.compile_func = _CompileSeedFrequency;
  t.process_buffer_func = [](GraphRuntime::ProcessContext& ctx) {
    const SeedFrequency& p = ctx.GetParams<SeedFrequency>();
    struct Holder {
      FastNoise::SmartNode<Generator> node = FastNoise::New<Generator>();
    };
    auto* holder = ctx.GetOrCreateResource<Holder>(
        "fn2 " + std::to_string(static_cast<int>(kId)));
    const float* xs = ctx.Input(0);
    const float* ys = ctx.Input(1);
    float* values = ctx.Output(0);
    for (uint32_t s = 0; s < ctx.Count(); ++s)
      values[s] = holder->node->GenSingle2D(xs[s] * p.frequency,
                                            ys[s] * p.frequency, p.seed);
  };
}

inline void RegisterNoiseNodes(std::span<NodeType> types) {

  // OpenSimplex2 with derivatives
  {
    NodeType& t = types[static_cast<size_t>(NodeTypeID::OpenSimplex2_Deriv)];
    t.name = "OpenSimplex2 (Derivatives)";
    t.category = Category::NOISE;
    t.inputs = {{"x", 0.0f}, {"y", 0.0f}};
    t.outputs = {{"value"}, {"dx"}, {"dy"}};
    t.params = {
        {"seed", NodeType::Param::Type::Int, 12345},
        {"frequency", NodeType::Param::Type::Float, 0.01f, 0.001f, 1.0f, true}};

    t.compile_func = [](CompileContext& ctx) {
      struct Params {
        int seed;
        float frequency;
      };
      Params p;
      p.seed = std::get<int>(ctx.GetParam(0));
      p.frequency = std::get<float>(ctx.GetParam(1));
      ctx.SetParams(p);
    };

    t.process_buffer_func = [](GraphRuntime::ProcessContext& ctx) {
      struct Params {
        int seed;
        float frequency;
      };
      const Params& p = ctx.GetParams<Params>();

      // One per seed: nodes and graphs on a thread share the cache
      auto* simplex = ctx.GetOrCreateResource<OpenSimplex2S>(
          "simplex" + std::to_string(p.seed), p.seed);

      const float* xs = ctx.Input(0);
      const float* ys = ctx.Input(1);
      float* values = ctx.Output(0);
      float* dxs = ctx.Output(1);
      float* dys = ctx.Output(2);
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        double value, dx, dy;
        simplex->noise2_deriv(xs[s] * p.frequency, ys[s] * p.frequency, value,
                              dx, dy);
        // Slopes in the noise's own units, as Uber FBM's: the same size
        // whatever the frequency
        values[s] = static_cast<float>(value);
        dxs[s] = static_cast<float>(dx);
        dys[s] = static_cast<float>(dy);
      }
    };
  }

  // FastNoise2's 2D kinds, each in its own node
  _RegisterFN2<FastNoise::Simplex, NodeTypeID::FN2_Simplex2D>(
      types, "FN2 Simplex 2D");
  _RegisterFN2<FastNoise::Perlin, NodeTypeID::FN2_Perlin2D>(types,
                                                           "FN2 Perlin 2D");
  _RegisterFN2<FastNoise::Value, NodeTypeID::FN2_Value2D>(types,
                                                         "FN2 Value 2D");
  // Distance to the nearest cell point
  // TODO: the distance function, return type and jitter as params
  _RegisterFN2<FastNoise::CellularDistance, NodeTypeID::FN2_Cellular2D>(
      types, "FN2 Cellular 2D");

  // OpenSimplex2S, the value alone
  {
    NodeType& t = types[static_cast<size_t>(NodeTypeID::OpenSimplex2)];
    t.name = "OpenSimplex2";
    t.category = Category::NOISE;
    t.inputs = {{"x", 0.0f}, {"y", 0.0f}};
    t.outputs = {{"value"}};
    t.params = _SeedFrequency();
    t.compile_func = _CompileSeedFrequency;
    t.process_buffer_func = [](GraphRuntime::ProcessContext& ctx) {
      const SeedFrequency& p = ctx.GetParams<SeedFrequency>();
      auto* simplex = ctx.GetOrCreateResource<OpenSimplex2S>(
          "simplex" + std::to_string(p.seed), p.seed);
      const float* xs = ctx.Input(0);
      const float* ys = ctx.Input(1);
      float* values = ctx.Output(0);
      for (uint32_t s = 0; s < ctx.Count(); ++s)
        values[s] = static_cast<float>(
            simplex->noise2(xs[s] * p.frequency, ys[s] * p.frequency));
    };
  }

  // The position moved by noise, up to `amplitude` each way: x and y read
  // the same noise at two far apart places, so they move independently
  // TODO: the fractal warp (DomainWarpFractal)
  {
    struct Params {
      int seed;
      float frequency;
      float amplitude;
    };
    NodeType& t = types[static_cast<size_t>(NodeTypeID::DomainWarp)];
    t.name = "Domain Warp";
    t.category = Category::NOISE;
    t.inputs = {{"x", 0.0f}, {"y", 0.0f}};
    t.outputs = {{"x"}, {"y"}};
    t.params = _SeedFrequency();
    t.params.push_back({"amplitude", NodeType::Param::Type::Float, 10.0f});
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(Params{std::get<int>(ctx.GetParam(0)),
                           std::get<float>(ctx.GetParam(1)),
                           std::get<float>(ctx.GetParam(2))});
    };
    t.process_buffer_func = [](GraphRuntime::ProcessContext& ctx) {
      const Params& p = ctx.GetParams<Params>();
      auto* simplex = ctx.GetOrCreateResource<OpenSimplex2S>(
          "simplex" + std::to_string(p.seed), p.seed);
      const float* xs = ctx.Input(0);
      const float* ys = ctx.Input(1);
      float* out_x = ctx.Output(0);
      float* out_y = ctx.Output(1);
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const double x = xs[s] * p.frequency, y = ys[s] * p.frequency;
        out_x[s] = xs[s] + p.amplitude * float(simplex->noise2(x, y));
        out_y[s] = ys[s] + p.amplitude * float(simplex->noise2(x + 5.2,
                                                               y + 1.3));
      }
    };
  }

  // UberFBM - full erosion pipeline
  {
    NodeType& t = types[static_cast<size_t>(NodeTypeID::UberFBM)];
    t.name = "Uber FBM";
    t.category = Category::NOISE;
    t.inputs = {{"x", 0.0f}, {"y", 0.0f}};
    t.outputs = {{"value"}, {"dx"}, {"dy"}};
    t.params = {
        {"seed", NodeType::Param::Type::Int, 12345},
        {"octaves", NodeType::Param::Type::Int, 6, 1, 12, true},
        {"frequency", NodeType::Param::Type::Float, 0.01f, 0.001f, 1.0f, true},
        {"lacunarity", NodeType::Param::Type::Float, 2.0f, 1.0f, 4.0f, true},
        {"gain", NodeType::Param::Type::Float, 0.5f, 0.0f, 1.0f, true},
        {"sharpness", NodeType::Param::Type::Float, 0.0f, -1.0f, 1.0f, true},
        {"slope_erosion", NodeType::Param::Type::Float, 0.0f, 0.0f, 1.0f, true},
        {"ridge_erosion", NodeType::Param::Type::Float, 0.0f, 0.0f, 1.0f, true},
        {"altitude_erosion", NodeType::Param::Type::Float, 0.0f, 0.0f, 1.0f,
         true},
        {"perturb", NodeType::Param::Type::Float, 0.0f, 0.0f, 2.0f, true}};

    t.compile_func = [](CompileContext& ctx) {
      struct Params {
        int seed;
        int octaves;
        float frequency;
        float lacunarity;
        float gain;
        float sharpness;
        float slope_erosion;
        float ridge_erosion;
        float altitude_erosion;
        float perturb;
      };
      Params p;
      p.seed = std::get<int>(ctx.GetParam(0));
      p.octaves = std::get<int>(ctx.GetParam(1));
      p.frequency = std::get<float>(ctx.GetParam(2));
      p.lacunarity = std::get<float>(ctx.GetParam(3));
      p.gain = std::get<float>(ctx.GetParam(4));
      p.sharpness = std::get<float>(ctx.GetParam(5));
      p.slope_erosion = std::get<float>(ctx.GetParam(6));
      p.ridge_erosion = std::get<float>(ctx.GetParam(7));
      p.altitude_erosion = std::get<float>(ctx.GetParam(8));
      p.perturb = std::get<float>(ctx.GetParam(9));
      ctx.SetParams(p);
    };

    t.process_buffer_func = [](GraphRuntime::ProcessContext& ctx) {
      struct Params {
        int seed;
        int octaves;
        float frequency;
        float lacunarity;
        float gain;
        float sharpness;
        float slope_erosion;
        float ridge_erosion;
        float altitude_erosion;
        float perturb;
      };
      const Params& p = ctx.GetParams<Params>();

      auto* uber = ctx.GetOrCreateResource<UberFBM>(
          "uber_fbm" + std::to_string(p.seed), p.seed);

      UberFBMParams params;
      params.octaves = p.octaves;
      params.lacunarity = p.lacunarity;
      params.gain = p.gain;
      params.sharpness = p.sharpness;
      params.slope_erosion = p.slope_erosion;
      params.ridge_erosion = p.ridge_erosion;
      params.altitude_erosion = p.altitude_erosion;
      params.perturb = p.perturb;

      const float* xs = ctx.Input(0);
      const float* ys = ctx.Input(1);
      float* values = ctx.Output(0);
      float* dxs = ctx.Output(1);
      float* dys = ctx.Output(2);
      for (uint32_t s = 0; s < ctx.Count(); ++s) {
        const auto result = uber->Eval(xs[s] * p.frequency,
                                       ys[s] * p.frequency, p.seed, params);
        values[s] = result.value;
        dxs[s] = result.derivative.x;
        dys[s] = result.derivative.y;
      }
    };
  }
}

}  // namespace PCG