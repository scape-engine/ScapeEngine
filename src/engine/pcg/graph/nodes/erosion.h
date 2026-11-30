#ifndef PCG_NODES_EROSION_H
#define PCG_NODES_EROSION_H

#include <algorithm>
#include <cmath>
#include <span>

#include "../node_types.h"

namespace PCG {

// Uber FBM's three erosion terms (operators/fbm.cpp) on their own, applied
// once to a value instead of octave by octave, so any noise can take them.
// Slope and ridge read the value's slope: the dx, dy outputs of the noises
// with derivatives (OpenSimplex2 (Derivatives), Uber FBM)
inline void RegisterErosionNodes(std::span<NodeType> types) {
  using Context = GraphRuntime::ProcessContext;
  using Type = NodeType::Param::Type;
  const auto add = [&](NodeTypeID id, const char* name,
                       std::vector<NodeType::Port> inputs,
                       GraphRuntime::ProcessBufferFunc func) -> NodeType& {
    NodeType& t = types[static_cast<size_t>(id)];
    t.name = name;
    t.category = Category::EROSION;
    t.inputs = std::move(inputs);
    t.outputs = {{"out"}};
    t.params = {{"strength", Type::Float, 1.0f, 0.0f, 10.0f, true}};
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(std::get<float>(ctx.GetParam(0)));
    };
    t.process_buffer_func = func;
    return t;
  };

  // Steep places flattened: the value over 1 + slope * strength
  add(NodeTypeID::SlopeErosion, "Slope Erosion", {{"x"}, {"dx"}, {"dy"}},
      [](Context& ctx) {
        const float strength = ctx.GetParams<float>();
        ctx.Map<3>([strength](float x, float dx, float dy) {
          return x / (1.0f + std::sqrt(dx * dx + dy * dy) * strength);
        });
      });

  // Steep places folded into ridges: towards 1 - |x| as slope * strength
  // nears 1
  add(NodeTypeID::RidgeErosion, "Ridge Erosion", {{"x"}, {"dx"}, {"dy"}},
      [](Context& ctx) {
        const float strength = ctx.GetParams<float>();
        ctx.Map<3>([strength](float x, float dx, float dy) {
          const float t = std::min(
              std::sqrt(dx * dx + dy * dy) * strength, 1.0f);
          return x + ((1.0f - std::abs(x)) - x) * t;
        });
      });

  // Detail added to a height, less of it low down: the height's place in
  // [min, max] eased, the detail scaled from 1 - strength there to 1 at max
  {
    struct Params {
      float strength;
      float min;
      float max;
    };
    NodeType& t = add(
        NodeTypeID::AltitudeErosion, "Altitude Erosion",
        {{"height"}, {"detail"}}, [](Context& ctx) {
          const Params p = ctx.GetParams<Params>();
          ctx.Map<2>([p](float height, float detail) {
            float s = std::clamp((height - p.min) / (p.max - p.min), 0.0f,
                                 1.0f);
            s = s * s * (3.0f - 2.0f * s);
            return height + detail * ((1.0f - p.strength) + s * p.strength);
          });
        });
    t.params = {{"strength", Type::Float, 0.5f, 0.0f, 1.0f, true},
                {"min", Type::Float, 0.0f},
                {"max", Type::Float, 100.0f}};
    t.compile_func = [](CompileContext& ctx) {
      const Params p{std::get<float>(ctx.GetParam(0)),
                     std::get<float>(ctx.GetParam(1)),
                     std::get<float>(ctx.GetParam(2))};
      if (p.min == p.max)
        ctx.MakeError("min and max can't be equal");
      else
        ctx.SetParams(p);
    };
  }
}

}  // namespace PCG

#endif  // PCG_NODES_EROSION_H
