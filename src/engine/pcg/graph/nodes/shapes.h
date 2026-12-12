#ifndef PCG_NODES_SHAPES_H
#define PCG_NODES_SHAPES_H

#include <algorithm>
#include <cmath>
#include <span>

#include <glm/gtc/constants.hpp>

#include "../node_types.h"
#include "engine/math/super_formula.h"

namespace PCG {

// A superformula's six params from `first` on (Math::SuperFormula), named
// with `prefix`; a circle by default
inline void _AddSuperFormulaParams(std::vector<NodeType::Param>& params,
                                   const std::string& prefix) {
  using Type = NodeType::Param::Type;
  params.push_back({prefix + "symmetry (m)", Type::Float, 0.0f, 0.0f, 24.0f,
                    true});
  params.push_back({prefix + "n1", Type::Float, 2.0f, 0.05f, 20.0f, true});
  params.push_back({prefix + "n2", Type::Float, 2.0f, 0.05f, 20.0f, true});
  params.push_back({prefix + "n3", Type::Float, 2.0f, 0.05f, 20.0f, true});
  params.push_back({prefix + "a", Type::Float, 1.0f, 0.05f, 4.0f, true});
  params.push_back({prefix + "b", Type::Float, 1.0f, 0.05f, 4.0f, true});
}

// A superformula as compiled params keep it (trivial: no initialisers)
struct SuperCurve {
  float m, n1, n2, n3, a, b;
  Math::SuperFormula Formula() const { return {m, n1, n2, n3, a, b}; }
};

inline SuperCurve _SuperFormulaParams(CompileContext& ctx, uint32_t first) {
  const auto f = [&](uint32_t i) { return std::get<float>(ctx.GetParam(i)); };
  return {f(first), f(first + 1), f(first + 2),
          f(first + 3), f(first + 4), f(first + 5)};
}

// Shapes as distance fields: negative inside, 0 on the edge
inline void RegisterShapeNodes(std::span<NodeType> types) {
  using Context = GraphRuntime::ProcessContext;
  using Type = NodeType::Param::Type;

  // A superformula's curve round (cx, cy): its distance, and a mask 1
  // inside, eased over `softness` either side of the edge. Stars, flowers,
  // gears, rounded polygons; footprints of craters, islands, clearings
  {
    struct Params {
      SuperCurve curve;
      float turn;  // radians
    };
    NodeType& t = types[static_cast<size_t>(NodeTypeID::SuperShape)];
    t.name = "Super Shape";
    t.category = Category::SHAPE;
    t.inputs = {{"x"}, {"y"}, {"cx", 0.5f}, {"cy", 0.5f}, {"radius", 0.4f},
                {"softness", 0.01f}};
    t.outputs = {{"distance"}, {"mask"}};
    _AddSuperFormulaParams(t.params, "");
    t.params.push_back({"rotation (turns)", Type::Float, 0.0f, 0.0f, 1.0f,
                        true});
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(Params{_SuperFormulaParams(ctx, 0),
                           std::get<float>(ctx.GetParam(6)) * 2.0f *
                               glm::pi<float>()});
    };
    t.process_buffer_func = [](Context& ctx) {
      const Params& p = ctx.GetParams<Params>();
      const Math::SuperFormula formula = p.curve.Formula();
      const float c = std::cos(p.turn), s = std::sin(p.turn);
      for (uint32_t i = 0; i < ctx.Count(); ++i) {
        const glm::vec2 d(ctx.Input(0)[i] - ctx.Input(2)[i],
                          ctx.Input(1)[i] - ctx.Input(3)[i]);
        // Turned back by the rotation, so the shape turns forward
        const float distance = Math::SuperDistance(
            formula, ctx.Input(4)[i],
            glm::vec2(c * d.x + s * d.y, -s * d.x + c * d.y));
        const float soft = ctx.Input(5)[i];
        float mask = distance <= 0.0f ? 1.0f : 0.0f;
        if (soft > 0.0f) {
          const float k =
              std::clamp((distance + soft) / (2.0f * soft), 0.0f, 1.0f);
          mask = 1.0f - k * k * (3.0f - 2.0f * k);
        }
        ctx.Output(0)[i] = distance;
        ctx.Output(1)[i] = mask;
      }
    };
  }

  // The supershape: a longitude curve round y times a latitude curve pole
  // to pole (Math::SuperDistance), a sphere by default. Rocks, arches,
  // coral, plants, shells; a 2D graph reads a slice of it at z
  {
    struct Params {
      SuperCurve longitude;
      SuperCurve latitude;
    };
    NodeType& t = types[static_cast<size_t>(NodeTypeID::SuperShape3D)];
    t.name = "Super Shape 3D";
    t.category = Category::SHAPE;
    t.inputs = {{"x"}, {"y"}, {"z"}, {"radius", 1.0f}};
    t.outputs = {{"distance"}};
    _AddSuperFormulaParams(t.params, "longitude ");
    _AddSuperFormulaParams(t.params, "latitude ");
    t.compile_func = [](CompileContext& ctx) {
      ctx.SetParams(
          Params{_SuperFormulaParams(ctx, 0), _SuperFormulaParams(ctx, 6)});
    };
    t.process_buffer_func = [](Context& ctx) {
      const Params& p = ctx.GetParams<Params>();
      const Math::SuperFormula lon = p.longitude.Formula(),
                               lat = p.latitude.Formula();
      ctx.Map<4>([&](float x, float y, float z, float radius) {
        return Math::SuperDistance(lon, lat, radius, glm::vec3(x, y, z));
      });
    };
  }
}

}  // namespace PCG

#endif  // PCG_NODES_SHAPES_H
