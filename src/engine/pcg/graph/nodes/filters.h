#ifndef PCG_NODES_FILTERS_H
#define PCG_NODES_FILTERS_H

#include <algorithm>
#include <cmath>
#include <span>

#include "../../operators/ridge.h"
#include "../node_types.h"

namespace PCG {

// Shapes for a height: ridges, terraces and plateaus
inline void RegisterFilterNodes(std::span<NodeType> types) {
  using Context = GraphRuntime::ProcessContext;
  using Type = NodeType::Param::Type;
  const auto add = [&](NodeTypeID id, const char* name,
                       GraphRuntime::ProcessBufferFunc func) -> NodeType& {
    NodeType& t = types[static_cast<size_t>(id)];
    t.name = name;
    t.category = Category::FILTER;
    t.inputs = {{"x"}};
    t.outputs = {{"out"}};
    t.process_buffer_func = func;
    return t;
  };
  {
    // Noise in [-1, 1] folded: sharpness -1 sharp ridges (1 - |x|), 0 as
    // is, 1 soft billows (|x|)
    NodeType& t = add(NodeTypeID::Ridge, "Ridge", [](Context& ctx) {
      const float sharpness = ctx.GetParams<float>();
      ctx.Map<1>(
          [sharpness](float x) { return Ridge::Blend(x, sharpness); });
    });
    t.params = {{"sharpness", Type::Float, -1.0f, -1.0f, 1.0f, true}};
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(std::get<float>(ctx.GetParam(0)));
    };
  }
  {
    // Steps `step` high; smoothness 0 flat steps, 1 eased slopes between
    struct Steps {
      float step;
      float smoothness;
    };
    NodeType& t = add(NodeTypeID::Terrace, "Terrace", [](Context& ctx) {
      const Steps p = ctx.GetParams<Steps>();
      ctx.Map<1>([p](float x) {
        const float floor = std::floor(x / p.step) * p.step;
        const float t = (x - floor) / p.step;
        return floor + p.step * p.smoothness * t * t * (3.0f - 2.0f * t);
      });
    });
    t.params = {{"step", Type::Float, 10.0f},
                {"smoothness", Type::Float, 0.0f, 0.0f, 1.0f, true}};
    t.compile_func = [](CompileContext& ctx) {
      const Steps p{std::get<float>(ctx.GetParam(0)),
                    std::get<float>(ctx.GetParam(1))};
      if (p.step <= 0.0f)
        ctx.MakeError("step must be above 0");
      else
        ctx.SetParams(p);
    };
  }
  {
    // Cut flat at `height`, eased over `smoothness` either side of it
    struct Cut {
      float height;
      float smoothness;
    };
    NodeType& t = add(NodeTypeID::Plateau, "Plateau", [](Context& ctx) {
      const Cut p = ctx.GetParams<Cut>();
      ctx.Map<1>([p](float x) {
        if (x <= p.height - p.smoothness)
          return x;
        if (x >= p.height + p.smoothness)
          return p.height;
        float t = (x - (p.height - p.smoothness)) / (2.0f * p.smoothness);
        t = t * t * (3.0f - 2.0f * t);
        return x + (p.height - x) * t;
      });
    });
    t.params = {{"height", Type::Float, 50.0f},
                {"smoothness", Type::Float, 5.0f, 0.0f, 100.0f, true}};
    t.compile_func = [](CompileContext& ctx) {
      const Cut p{std::get<float>(ctx.GetParam(0)),
                  std::get<float>(ctx.GetParam(1))};
      if (p.smoothness < 0.0f)
        ctx.MakeError("smoothness can't be negative");
      else
        ctx.SetParams(p);
    };
  }
}

}  // namespace PCG

#endif  // PCG_NODES_FILTERS_H
