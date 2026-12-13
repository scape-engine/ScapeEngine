#ifndef MATH_L_SYSTEM_H
#define MATH_L_SYSTEM_H

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace Math {

// A rewriting rule: `symbol` becomes `successor`; several for one symbol
// are picked by weight (a stochastic L-system). Parametric (Prusinkiewicz
// and Lindenmayer, chapter 1.10): `parameters` names the module's values
// ("l, w"; it then applies only to modules with that many), `condition`
// must hold for it to apply ("l > 1 && w < 2"; empty: always), and the
// successor's modules take expressions of them ("F(l) [+(30) A(l*0.7)]").
// Context-sensitive: `left` and `right` are the modules that must come
// before and after it ("A B(x)": names bind their values too, for the
// condition and successor), as the turtle reaches them: side branches are
// skipped, a module in a branch sees the one before the branch, and
// LSystem::ignore's symbols don't count. Where a rule with context applies,
// rules without it don't
struct LSystemRule {
  char symbol = 'F';
  std::string successor;
  float weight = 1.0f;
  std::string parameters;
  std::string condition;
  std::string left;
  std::string right;
};

// A named value every expression may use
struct LSystemConstant {
  std::string name;
  float value = 0.0f;
};

// A Lindenmayer system read by a 3D turtle (Prusinkiewicz and
// Lindenmayer's symbols): F moves `step` drawing a segment, f moves
// without; + - turn about the turtle's up, & ^ pitch, \ / roll, all by
// `angle` degrees (give or take `angle_jitter`), | turns round; [ ] save
// and restore the turtle; ! scales its radius by `radius_scale` and ' its
// step by `step_scale`. Each F also tapers the radius by `taper` along its
// length, and each move bends the heading toward `tropism` by
// `tropism_strength` times the sine between them (gravity, light, wind).
// Symbols in `marks` leave a mark where the turtle is (leaves, flowers,
// fruit); any other symbol only rewrites. The turtle starts at the origin
// heading up +y.
// A module may carry values in brackets, A(1, 2.5): with one, F(x) and f(x)
// move x, the turns turn x degrees, !(x) sets the radius and '(x) the step,
// and a mark's is its size. Expressions (in the axiom, successors and
// conditions) take numbers, parameters, constants, + - * / ^ (power), %
// comparisons (< <= > >= == !=), && ||, brackets and functions: sin cos
// tan (degrees), asin acos atan atan2 (to degrees), sqrt abs floor ceil
// round exp log min max clamp pow, random() (0 to 1), random(b) and
// random(a, b); spaces are skipped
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
  float taper = 1.0f;
  glm::vec3 tropism{0.0f, -1.0f, 0.0f};
  float tropism_strength = 0.0f;
  std::string marks;
  std::vector<LSystemConstant> constants;
  std::string ignore;  // symbols contexts pass over, as "+-&^\\/"
  int max_symbols = 200000;
};

// A drawn segment: from `start` to `end`, `radius` thick there and
// `end_radius` at its end, `depth` brackets deep
struct TurtleSegment {
  glm::vec3 start{0.0f};
  glm::vec3 end{0.0f};
  float radius = 0.0f;
  int depth = 0;
  float end_radius = -1.0f;  // below 0: radius

  float EndRadius() const { return end_radius < 0.0f ? radius : end_radius; }
};

// Where a mark symbol left the turtle: its frame (x right, y heading, z up
// of the turtle; at the start x, y and z), and its radius then
struct TurtleMark {
  char symbol = 0;
  glm::mat4 transform{1.0f};
  float radius = 0.0f;
  float size = 1.0f;  // its module's value; 1 without one
};

struct LSystemShape {
  std::string symbols;  // the rewritten string, values written back
  std::vector<TurtleSegment> segments;
  std::vector<TurtleMark> marks;
};

// Rewrites the axiom `iterations` times, then walks the turtle. The same
// inputs give the same shape. False, with `error`, when the string would
// pass max_symbols, a ] has no [, or an expression or name is wrong
bool GrowLSystem(const LSystem& system, uint64_t seed, LSystemShape& shape,
                 std::string& error);

}  // namespace Math

#endif  // MATH_L_SYSTEM_H
