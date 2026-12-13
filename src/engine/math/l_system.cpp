#include "l_system.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Math {

namespace {

// SplitMix64: small, and the same everywhere
struct Random {
  uint64_t state;
  uint64_t Next() {
    uint64_t z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
  }
  double Uniform() { return static_cast<double>(Next() >> 11) * 0x1.0p-53; }
};

struct Turtle {
  glm::vec3 position{0.0f};
  glm::vec3 heading{0.0f, 1.0f, 0.0f};
  glm::vec3 left{-1.0f, 0.0f, 0.0f};
  glm::vec3 up{0.0f, 0.0f, 1.0f};
  float radius = 0.0f;
  float step = 0.0f;
  int depth = 0;
};

// Turns `a` toward `b` by `angle` radians (both stay unit and square)
void _Turn(glm::vec3& a, glm::vec3& b, float angle) {
  const float c = std::cos(angle), s = std::sin(angle);
  const glm::vec3 turned = a * c + b * s;
  b = b * c - a * s;
  a = turned;
}

}  // namespace

bool GrowLSystem(const LSystem& system, uint64_t seed, LSystemShape& shape,
                 std::string& error) {
  Random random{seed};
  shape = {};
  std::string symbols = system.axiom;
  std::vector<const LSystemRule*> matches;
  for (int i = 0; i < system.iterations; ++i) {
    std::string next;
    next.reserve(symbols.size() * 2);
    for (const char symbol : symbols) {
      matches.clear();
      float total = 0.0f;
      for (const LSystemRule& rule : system.rules)
        if (rule.symbol == symbol && rule.weight > 0.0f) {
          matches.push_back(&rule);
          total += rule.weight;
        }
      if (matches.empty()) {
        next += symbol;
      } else {
        const LSystemRule* chosen = matches.back();
        if (matches.size() > 1) {
          float pick = static_cast<float>(random.Uniform()) * total;
          for (const LSystemRule* rule : matches)
            if ((pick -= rule->weight) < 0.0f) {
              chosen = rule;
              break;
            }
        }
        next += chosen->successor;
      }
      if (static_cast<int>(next.size()) > system.max_symbols) {
        error = "The string passes " + std::to_string(system.max_symbols) +
                " symbols at iteration " + std::to_string(i + 1) +
                "; fewer iterations or shorter rules";
        return false;
      }
    }
    symbols = std::move(next);
  }

  const float angle = glm::radians(system.angle);
  const float jitter = glm::radians(system.angle_jitter);
  const auto turn = [&] {
    return angle + (jitter > 0.0f
                        ? jitter * static_cast<float>(random.Uniform() * 2 - 1)
                        : 0.0f);
  };
  Turtle turtle;
  turtle.radius = system.radius;
  turtle.step = system.step;
  std::vector<Turtle> stack;
  for (const char symbol : symbols) {
    switch (symbol) {
      case 'F':
      case 'f': {
        const glm::vec3 end = turtle.position + turtle.heading * turtle.step;
        if (symbol == 'F') {
          const float end_radius = turtle.radius * system.taper;
          shape.segments.push_back(
              {turtle.position, end, turtle.radius, turtle.depth, end_radius});
          turtle.radius = end_radius;
        }
        turtle.position = end;
        // Bent toward the tropism, more the further from it it heads
        if (system.tropism_strength != 0.0f) {
          const glm::vec3 axis = glm::cross(turtle.heading, system.tropism);
          const float sine = glm::length(axis);
          if (sine > 1e-6f) {
            const glm::quat bend = glm::angleAxis(
                system.tropism_strength * sine, axis / sine);
            turtle.heading = glm::normalize(bend * turtle.heading);
            turtle.left = glm::normalize(bend * turtle.left);
            turtle.up = glm::normalize(bend * turtle.up);
          }
        }
        break;
      }
      case '+': _Turn(turtle.heading, turtle.left, turn()); break;
      case '-': _Turn(turtle.heading, turtle.left, -turn()); break;
      case '&': _Turn(turtle.heading, turtle.up, -turn()); break;
      case '^': _Turn(turtle.heading, turtle.up, turn()); break;
      case '\\': _Turn(turtle.left, turtle.up, turn()); break;
      case '/': _Turn(turtle.left, turtle.up, -turn()); break;
      case '|': _Turn(turtle.heading, turtle.left, glm::pi<float>()); break;
      case '!': turtle.radius *= system.radius_scale; break;
      case '\'': turtle.step *= system.step_scale; break;
      case '[':
        stack.push_back(turtle);
        ++turtle.depth;
        break;
      case ']':
        if (stack.empty()) {
          error = "A ] closes no [";
          return false;
        }
        turtle = stack.back();
        stack.pop_back();
        break;
      default:
        if (system.marks.find(symbol) != std::string::npos) {
          TurtleMark& mark = shape.marks.emplace_back();
          mark.symbol = symbol;
          mark.radius = turtle.radius;
          mark.transform = glm::mat4(glm::vec4(-turtle.left, 0.0f),
                                     glm::vec4(turtle.heading, 0.0f),
                                     glm::vec4(turtle.up, 0.0f),
                                     glm::vec4(turtle.position, 1.0f));
        }
    }
  }
  shape.symbols = std::move(symbols);
  return true;
}

}  // namespace Math
