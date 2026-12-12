#ifndef MATH_L_SYSTEM_H
#define MATH_L_SYSTEM_H

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace Math {

// A rewriting rule: `symbol` becomes `successor`; several for one symbol
// are picked by weight (a stochastic L-system)
struct LSystemRule {
  char symbol = 'F';
  std::string successor;
  float weight = 1.0f;
};

// A Lindenmayer system read by a 3D turtle (Prusinkiewicz and
// Lindenmayer's symbols): F moves `step` drawing a segment, f moves
// without; + - turn about the turtle's up, & ^ pitch, \ / roll, all by
// `angle` degrees (give or take `angle_jitter`), | turns round; [ ] save
// and restore the turtle; ! scales its radius by `radius_scale` and ' its
// step by `step_scale`. Symbols in `marks` leave a mark where the turtle
// is (leaves, flowers, fruit); any other symbol only rewrites. The turtle
// starts at the origin heading up +y
struct LSystem {
  std::string axiom = "F";
  std::vector<LSystemRule> rules;
  int iterations = 3;
  float angle = 25.0f;
  float angle_jitter = 0.0f;
  float step = 1.0f;
  float step_scale = 0.9f;
  float radius = 0.1f;
  float radius_scale = 0.7f;
  std::string marks;
  int max_symbols = 200000;
};

// A drawn segment: from `start` to `end`, `radius` thick, `depth` brackets
// deep
struct TurtleSegment {
  glm::vec3 start{0.0f};
  glm::vec3 end{0.0f};
  float radius = 0.0f;
  int depth = 0;
};

// Where a mark symbol left the turtle: its frame (x right, y heading, z up
// of the turtle; at the start x, y and z), and its radius then
struct TurtleMark {
  char symbol = 0;
  glm::mat4 transform{1.0f};
  float radius = 0.0f;
};

struct LSystemShape {
  std::string symbols;  // the rewritten string
  std::vector<TurtleSegment> segments;
  std::vector<TurtleMark> marks;
};

// Rewrites the axiom `iterations` times, then walks the turtle. The same
// inputs give the same shape. False, with `error`, when the string would
// pass max_symbols or a ] has no [
bool GrowLSystem(const LSystem& system, uint64_t seed, LSystemShape& shape,
                 std::string& error);

}  // namespace Math

#endif  // MATH_L_SYSTEM_H
