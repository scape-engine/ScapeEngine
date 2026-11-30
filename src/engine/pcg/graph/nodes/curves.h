#ifndef PCG_NODES_CURVES_H
#define PCG_NODES_CURVES_H

#include <span>

#include "../node_types.h"
#include "engine/math/curve.h"

namespace PCG {

// godot_voxel's Curve: x through a curve drawn in the node's details, the
// usual way to shape a height; made ready to sample once per compile
inline void RegisterCurveNodes(std::span<NodeType> types) {
  NodeType& t = types[static_cast<size_t>(NodeTypeID::Curve)];
  t.name = "Curve";
  t.category = Category::CONVERT;
  t.inputs = {{"x"}};
  t.outputs = {{"out"}};
  t.params = {{"curve", NodeType::Param::Type::Curve,
               Math::Curve{{{0.0f, 0.0f}, {1.0f, 1.0f}}}}};
  t.compile_func = [](CompileContext& ctx) {
    const auto* curve = std::get_if<Math::Curve>(&ctx.GetParam(0));
    if (!curve || curve->points.empty()) {
      ctx.MakeError("The curve has no points");
      return;
    }
    auto* sampler = new Math::CurveSampler(*curve);
    ctx.AddDeleteCleanup(sampler);
    ctx.SetParams(static_cast<const Math::CurveSampler*>(sampler));
  };
  t.process_buffer_func = [](GraphRuntime::ProcessContext& ctx) {
    const Math::CurveSampler* sampler =
        ctx.GetParams<const Math::CurveSampler*>();
    ctx.Map<1>([sampler](float x) { return sampler->Sample(x); });
  };
}

}  // namespace PCG

#endif  // PCG_NODES_CURVES_H
