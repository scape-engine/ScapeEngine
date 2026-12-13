#include "l_system.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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

// An expression compiled to a tree in a flat list; variables by index
// (a rule's parameters, then the constants)
class Expression {
public:
  // `names`: the variables it may read, by index. Empty `error`: compiled
  bool Compile(const std::string& text, const std::vector<std::string>& names,
               std::string& error) {
    text_ = &text;
    names_ = &names;
    at_ = 0;
    nodes_.clear();
    error_.clear();
    root_ = Or();
    _Skip();
    if (error_.empty() && at_ < text.size())
      error_ = "Unexpected \"" + text.substr(at_, 1) + "\"";
    if (!error_.empty()) {
      error = "\"" + text + "\": " + error_;
      return false;
    }
    return true;
  }

  // `random`: what random() draws from
  float Evaluate(const float* variables, Random& random) const {
    return _Eval(root_, variables, random);
  }

private:
  enum class Op { Number, Variable, Add, Sub, Mul, Div, Mod, Pow, Neg, Less,
                  LessEqual, Greater, GreaterEqual, Equal, NotEqual, And, Or,
                  Call };
  // Functions: name, least and most arguments
  enum class Fn { Sin, Cos, Tan, Asin, Acos, Atan, Atan2, Sqrt, Abs, Floor,
                  Ceil, Round, Exp, Log, Min, Max, Clamp, Pow, Random };
  struct Function {
    const char* name;
    Fn fn;
    int least, most;
  };
  static constexpr Function functions_[] = {
      {"sin", Fn::Sin, 1, 1},     {"cos", Fn::Cos, 1, 1},
      {"tan", Fn::Tan, 1, 1},     {"asin", Fn::Asin, 1, 1},
      {"acos", Fn::Acos, 1, 1},   {"atan", Fn::Atan, 1, 1},
      {"atan2", Fn::Atan2, 2, 2}, {"sqrt", Fn::Sqrt, 1, 1},
      {"abs", Fn::Abs, 1, 1},     {"floor", Fn::Floor, 1, 1},
      {"ceil", Fn::Ceil, 1, 1},   {"round", Fn::Round, 1, 1},
      {"exp", Fn::Exp, 1, 1},     {"log", Fn::Log, 1, 1},
      {"min", Fn::Min, 2, 2},     {"max", Fn::Max, 2, 2},
      {"clamp", Fn::Clamp, 3, 3}, {"pow", Fn::Pow, 2, 2},
      {"random", Fn::Random, 0, 2}};
  struct Node {
    Op op = Op::Number;
    float value = 0.0f;
    int a = -1, b = -1;  // operands; Variable: a is the index
    int c = -1;          // Call: the third argument
    Fn fn = Fn::Sin;     // Call: which
    int arguments = 0;   // Call: how many
  };

  float _Call(const Node& node, const float* v, Random& random) const {
    float x[3] = {0.0f, 0.0f, 0.0f};
    const int at[3] = {node.a, node.b, node.c};
    for (int i = 0; i < node.arguments; ++i)
      x[i] = _Eval(at[i], v, random);
    const float to_radians = glm::pi<float>() / 180.0f;
    switch (node.fn) {
      case Fn::Sin: return std::sin(x[0] * to_radians);
      case Fn::Cos: return std::cos(x[0] * to_radians);
      case Fn::Tan: return std::tan(x[0] * to_radians);
      case Fn::Asin: return std::asin(x[0]) / to_radians;
      case Fn::Acos: return std::acos(x[0]) / to_radians;
      case Fn::Atan: return std::atan(x[0]) / to_radians;
      case Fn::Atan2: return std::atan2(x[0], x[1]) / to_radians;
      case Fn::Sqrt: return std::sqrt(x[0]);
      case Fn::Abs: return std::abs(x[0]);
      case Fn::Floor: return std::floor(x[0]);
      case Fn::Ceil: return std::ceil(x[0]);
      case Fn::Round: return std::round(x[0]);
      case Fn::Exp: return std::exp(x[0]);
      case Fn::Log: return std::log(x[0]);
      case Fn::Min: return std::min(x[0], x[1]);
      case Fn::Max: return std::max(x[0], x[1]);
      case Fn::Clamp: return std::clamp(x[0], x[1], x[2]);
      case Fn::Pow: return std::pow(x[0], x[1]);
      case Fn::Random: {
        const float u = static_cast<float>(random.Uniform());
        if (node.arguments == 0)
          return u;
        if (node.arguments == 1)
          return u * x[0];
        return x[0] + u * (x[1] - x[0]);
      }
    }
    return 0.0f;
  }

  float _Eval(int n, const float* v, Random& random) const {
    const Node& node = nodes_[n];
    const auto a = [&] { return _Eval(node.a, v, random); };
    const auto b = [&] { return _Eval(node.b, v, random); };
    switch (node.op) {
      case Op::Call: return _Call(node, v, random);
      case Op::Number: return node.value;
      case Op::Variable: return v[node.a];
      case Op::Add: return a() + b();
      case Op::Sub: return a() - b();
      case Op::Mul: return a() * b();
      case Op::Div: return a() / b();
      case Op::Mod: return std::fmod(a(), b());
      case Op::Pow: return std::pow(a(), b());
      case Op::Neg: return -a();
      case Op::Less: return a() < b();
      case Op::LessEqual: return a() <= b();
      case Op::Greater: return a() > b();
      case Op::GreaterEqual: return a() >= b();
      case Op::Equal: return a() == b();
      case Op::NotEqual: return a() != b();
      case Op::And: return a() != 0.0f && b() != 0.0f;
      case Op::Or: return a() != 0.0f || b() != 0.0f;
    }
    return 0.0f;
  }

  int _Add(Op op, int a = -1, int b = -1, float value = 0.0f) {
    nodes_.push_back({op, value, a, b});
    return static_cast<int>(nodes_.size()) - 1;
  }
  void _Skip() {
    while (at_ < text_->size() && std::isspace(
                                      static_cast<unsigned char>((*text_)[at_])))
      ++at_;
  }
  // Takes `token` if it's next
  bool _Take(const char* token) {
    _Skip();
    const size_t n = std::strlen(token);
    if (text_->compare(at_, n, token) != 0)
      return false;
    at_ += n;
    return true;
  }

  int Or() {
    int left = And();
    while (error_.empty() && _Take("||"))
      left = _Add(Op::Or, left, And());
    return left;
  }
  int And() {
    int left = Compare();
    while (error_.empty() && _Take("&&"))
      left = _Add(Op::And, left, Compare());
    return left;
  }
  int Compare() {
    const int left = Sum();
    static const std::pair<const char*, Op> ops[] = {
        {"<=", Op::LessEqual}, {">=", Op::GreaterEqual}, {"==", Op::Equal},
        {"!=", Op::NotEqual},  {"<", Op::Less},          {">", Op::Greater}};
    for (const auto& [token, op] : ops)
      if (error_.empty() && _Take(token))
        return _Add(op, left, Sum());
    return left;
  }
  int Sum() {
    int left = Product();
    while (error_.empty()) {
      if (_Take("+"))
        left = _Add(Op::Add, left, Product());
      else if (_Take("-"))
        left = _Add(Op::Sub, left, Product());
      else
        break;
    }
    return left;
  }
  int Product() {
    int left = Unary();
    while (error_.empty()) {
      if (_Take("*"))
        left = _Add(Op::Mul, left, Unary());
      else if (_Take("/"))
        left = _Add(Op::Div, left, Unary());
      else if (_Take("%"))
        left = _Add(Op::Mod, left, Unary());
      else
        break;
    }
    return left;
  }
  int Unary() {
    if (_Take("-"))
      return _Add(Op::Neg, Unary());
    if (_Take("+"))
      return Unary();
    const int base = Atom();
    if (error_.empty() && _Take("^"))
      return _Add(Op::Pow, base, Unary());
    return base;
  }
  int Atom() {
    _Skip();
    if (!error_.empty())
      return 0;
    if (_Take("(")) {
      const int inner = Or();
      if (error_.empty() && !_Take(")"))
        error_ = "A ( isn't closed";
      return inner;
    }
    const char* begin = text_->c_str() + at_;
    if (at_ < text_->size() &&
        (std::isdigit(static_cast<unsigned char>(*begin)) || *begin == '.')) {
      char* end = nullptr;
      const float value = std::strtof(begin, &end);
      at_ += end - begin;
      return _Add(Op::Number, -1, -1, value);
    }
    size_t end = at_;
    while (end < text_->size() &&
           (std::isalnum(static_cast<unsigned char>((*text_)[end])) ||
            (*text_)[end] == '_'))
      ++end;
    if (end == at_ ||
        std::isdigit(static_cast<unsigned char>((*text_)[at_]))) {
      error_ = at_ < text_->size() ? "Unexpected \"" + text_->substr(at_, 1) +
                                         "\""
                                   : "It ends too soon";
      return 0;
    }
    const std::string name = text_->substr(at_, end - at_);
    at_ = end;
    if (_Take("("))
      return _Call(name);
    for (size_t i = 0; i < names_->size(); ++i)
      if ((*names_)[i] == name)
        return _Add(Op::Variable, static_cast<int>(i));
    error_ = "\"" + name + "\" is neither a parameter nor a constant";
    return 0;
  }

  // A function's arguments, its ( taken
  int _Call(const std::string& name) {
    const Function* function = nullptr;
    for (const Function& f : functions_)
      if (name == f.name)
        function = &f;
    if (!function) {
      error_ = "\"" + name + "\" is no function";
      return 0;
    }
    int arguments[3] = {-1, -1, -1};
    int count = 0;
    if (!_Take(")")) {
      do {
        if (count == 3) {
          error_ = "Too many values for " + name;
          return 0;
        }
        arguments[count++] = Or();
      } while (error_.empty() && _Take(","));
      if (error_.empty() && !_Take(")"))
        error_ = name + "'s ( isn't closed";
    }
    if (!error_.empty())
      return 0;
    if (count < function->least || count > function->most) {
      error_ = name + " takes " + std::to_string(function->least) +
               (function->most > function->least
                    ? " to " + std::to_string(function->most)
                    : std::string()) +
               " values";
      return 0;
    }
    nodes_.push_back({Op::Call, 0.0f, arguments[0], arguments[1],
                      arguments[2], function->fn, count});
    return static_cast<int>(nodes_.size()) - 1;
  }

  const std::string* text_ = nullptr;
  const std::vector<std::string>* names_ = nullptr;
  size_t at_ = 0;
  std::string error_;
  std::vector<Node> nodes_;
  int root_ = 0;
};

// A module string compiled: each module's symbol and its value expressions
struct ModuleTemplate {
  char symbol = 0;
  std::vector<Expression> values;
};

// Splits "A(x, y) B [C(1)]" into modules; their values compiled over `names`
bool _CompileModules(const std::string& text,
                     const std::vector<std::string>& names,
                     std::vector<ModuleTemplate>& modules,
                     std::string& error) {
  modules.clear();
  for (size_t i = 0; i < text.size();) {
    if (std::isspace(static_cast<unsigned char>(text[i]))) {
      ++i;
      continue;
    }
    ModuleTemplate& module = modules.emplace_back();
    module.symbol = text[i++];
    if (i >= text.size() || text[i] != '(')
      continue;
    // Its values, split at commas outside brackets
    size_t depth = 1, from = ++i;
    for (; i < text.size() && depth > 0; ++i) {
      const char c = text[i];
      if (c == '(')
        ++depth;
      else if ((c == ')' && --depth == 0) || (c == ',' && depth == 1)) {
        if (!module.values.emplace_back().Compile(text.substr(from, i - from),
                                                  names, error))
          return false;
        from = i + 1;
      }
    }
    if (depth > 0) {
      error = "\"" + text + "\": a ( isn't closed";
      return false;
    }
  }
  return true;
}

// Rewritten modules in flat lists: module i is symbols[i] with values
// [first[i], first[i + 1])
struct Modules {
  std::string symbols;
  std::vector<uint32_t> first{0};
  std::vector<float> values;

  size_t Count(size_t i) const { return first[i + 1] - first[i]; }
  void Add(char symbol) {
    symbols += symbol;
    first.push_back(static_cast<uint32_t>(values.size()));
  }
};

std::vector<std::string> _Names(const std::string& list);

// A context module: its symbol and how many values it names (0: any)
struct ContextModule {
  char symbol = 0;
  size_t values = 0;
};

// Splits "A B(x, y)" into modules, their value names added to `names`
bool _ContextModules(const std::string& text, std::vector<ContextModule>& out,
                     std::vector<std::string>& names, std::string& error) {
  out.clear();
  for (size_t i = 0; i < text.size();) {
    const char c = text[i];
    if (std::isspace(static_cast<unsigned char>(c))) {
      ++i;
      continue;
    }
    if (c == '[' || c == ']' || c == '(' || c == ')' || c == ',') {
      error = "\"" + text + "\": a context is modules alone, no " +
              std::string(1, c);
      return false;
    }
    ContextModule& module = out.emplace_back();
    module.symbol = c;
    if (++i >= text.size() || text[i] != '(')
      continue;
    const size_t close = text.find(')', i);
    if (close == std::string::npos) {
      error = "\"" + text + "\": a ( isn't closed";
      return false;
    }
    std::string list = text.substr(i + 1, close - i - 1);
    for (const std::string& name : _Names(list)) {
      names.push_back(name);
      ++module.values;
    }
    i = close + 1;
  }
  return true;
}

// Splits "l, w" into names
std::vector<std::string> _Names(const std::string& list) {
  std::vector<std::string> names;
  std::string name;
  for (const char c : list + ",") {
    if (c == ',') {
      if (!name.empty())
        names.push_back(name);
      name.clear();
    } else if (!std::isspace(static_cast<unsigned char>(c))) {
      name += c;
    }
  }
  return names;
}

std::string _Written(const Modules& modules) {
  std::string text;
  char number[32];
  for (size_t i = 0; i < modules.symbols.size(); ++i) {
    text += modules.symbols[i];
    for (size_t k = 0; k < modules.Count(i); ++k) {
      std::snprintf(number, sizeof(number), "%g",
                    modules.values[modules.first[i] + k]);
      text += (k == 0 ? "(" : ",") + std::string(number);
    }
    if (modules.Count(i) > 0)
      text += ')';
  }
  return text;
}

}  // namespace

bool GrowLSystem(const LSystem& system, uint64_t seed, LSystemShape& shape,
                 std::string& error) {
  Random random{seed};
  shape = {};
  // Compiled: names are a rule's parameters then the constants
  std::vector<std::string> constant_names;
  std::vector<float> variables;
  for (const LSystemConstant& constant : system.constants) {
    constant_names.push_back(constant.name);
    variables.push_back(constant.value);
  }
  struct Compiled {
    const LSystemRule* rule;
    size_t parameters;  // 0: any module of its symbol
    std::vector<ContextModule> left, right;
    bool conditional;
    Expression condition;
    std::vector<ModuleTemplate> successor;
  };
  bool contexts = false;
  std::vector<Compiled> rules;
  for (const LSystemRule& rule : system.rules) {
    if (rule.weight <= 0.0f)
      continue;
    std::vector<std::string> names = _Names(rule.parameters);
    Compiled& compiled = rules.emplace_back();
    compiled.rule = &rule;
    compiled.parameters = names.size();
    compiled.conditional = !rule.condition.empty();
    std::string why;
    if (!_ContextModules(rule.left, compiled.left, names, why) ||
        !_ContextModules(rule.right, compiled.right, names, why)) {
      error = std::string("The rule for ") + rule.symbol + ": " + why;
      return false;
    }
    contexts |= !compiled.left.empty() || !compiled.right.empty();
    names.insert(names.end(), constant_names.begin(), constant_names.end());
    if ((compiled.conditional &&
         !compiled.condition.Compile(rule.condition, names, why)) ||
        !_CompileModules(rule.successor, names, compiled.successor, why)) {
      error = std::string("The rule for ") + rule.symbol + ": " + why;
      return false;
    }
  }
  Modules modules;
  {
    std::vector<ModuleTemplate> axiom;
    if (!_CompileModules(system.axiom, constant_names, axiom, error)) {
      error = "The axiom: " + error;
      return false;
    }
    for (const ModuleTemplate& module : axiom) {
      for (const Expression& value : module.values)
        modules.values.push_back(value.Evaluate(variables.data(), random));
      modules.Add(module.symbol);
    }
  }

  std::vector<const Compiled*> matches;
  // A module's values, its contexts', then the constants
  std::vector<float> scope;
  // Each bracket's partner in the string being rewritten (-1: none)
  std::vector<int> partner;
  std::vector<std::pair<size_t, size_t>> found;  // module, values it names
  // Whether `rule` applies to module `m` by its contexts; `scope` filled
  const auto bind = [&](const Compiled& rule, size_t m) {
    const float* values = modules.values.data() + modules.first[m];
    scope.assign(values, values + rule.parameters);
    const auto take = [&](const ContextModule& want, size_t at) {
      if (modules.symbols[at] != want.symbol ||
          (want.values > 0 && modules.Count(at) != want.values))
        return false;
      found.emplace_back(at, want.values);
      return true;
    };
    const auto ignored = [&](char c) {
      return system.ignore.find(c) != std::string::npos;
    };
    found.clear();
    // Left: back to the branch's start, then on into its parent
    long at = static_cast<long>(m) - 1;
    for (size_t k = rule.left.size(); k-- > 0;) {
      for (; at >= 0; --at) {
        const char c = modules.symbols[at];
        if (c == ']') {
          if (partner[at] < 0)
            return false;
          at = partner[at];
        } else if (c != '[' && !ignored(c)) {
          break;
        }
      }
      if (at < 0 || !take(rule.left[k], static_cast<size_t>(at)))
        return false;
      --at;
    }
    std::reverse(found.begin(), found.end());
    // Right: past side branches, not out of its own
    const size_t n = modules.symbols.size();
    size_t ahead = m + 1;
    for (const ContextModule& want : rule.right) {
      for (; ahead < n; ++ahead) {
        const char c = modules.symbols[ahead];
        if (c == '[') {
          if (partner[ahead] < 0)
            return false;
          ahead = static_cast<size_t>(partner[ahead]);
        } else if (c == ']') {
          return false;
        } else if (!ignored(c)) {
          break;
        }
      }
      if (ahead >= n || !take(want, ahead))
        return false;
      ++ahead;
    }
    for (const auto& [f, named] : found) {
      const float* v = modules.values.data() + modules.first[f];
      scope.insert(scope.end(), v, v + named);
    }
    scope.insert(scope.end(), variables.begin(), variables.end());
    return true;
  };
  for (int i = 0; i < system.iterations; ++i) {
    if (contexts) {
      partner.assign(modules.symbols.size(), -1);
      std::vector<int> open;
      for (size_t m = 0; m < modules.symbols.size(); ++m)
        if (modules.symbols[m] == '[') {
          open.push_back(static_cast<int>(m));
        } else if (modules.symbols[m] == ']' && !open.empty()) {
          partner[m] = open.back();
          partner[open.back()] = static_cast<int>(m);
          open.pop_back();
        }
    }
    Modules next;
    next.symbols.reserve(modules.symbols.size() * 2);
    for (size_t m = 0; m < modules.symbols.size(); ++m) {
      const char symbol = modules.symbols[m];
      const size_t count = modules.Count(m);
      const float* values = modules.values.data() + modules.first[m];
      matches.clear();
      float total = 0.0f;
      bool in_context = false;
      for (const Compiled& rule : rules) {
        if (rule.rule->symbol != symbol ||
            (rule.parameters > 0 && rule.parameters != count))
          continue;
        const bool contextual = !rule.left.empty() || !rule.right.empty();
        if ((in_context && !contextual) || !bind(rule, m))
          continue;
        if (rule.conditional &&
            rule.condition.Evaluate(scope.data(), random) == 0.0f)
          continue;
        // A rule with context outweighs those without
        if (contextual && !in_context) {
          in_context = true;
          matches.clear();
          total = 0.0f;
        }
        matches.push_back(&rule);
        total += rule.rule->weight;
      }
      if (matches.empty()) {
        next.values.insert(next.values.end(), values, values + count);
        next.Add(symbol);
      } else {
        const Compiled* chosen = matches.back();
        if (matches.size() > 1) {
          float pick = static_cast<float>(random.Uniform()) * total;
          for (const Compiled* rule : matches)
            if ((pick -= rule->rule->weight) < 0.0f) {
              chosen = rule;
              break;
            }
        }
        bind(*chosen, m);
        for (const ModuleTemplate& module : chosen->successor) {
          for (const Expression& value : module.values)
            next.values.push_back(value.Evaluate(scope.data(), random));
          next.Add(module.symbol);
        }
      }
      if (static_cast<int>(next.symbols.size()) > system.max_symbols) {
        error = "The string passes " + std::to_string(system.max_symbols) +
                " symbols at iteration " + std::to_string(i + 1) +
                "; fewer iterations or shorter rules";
        return false;
      }
    }
    modules = std::move(next);
  }

  const float angle = glm::radians(system.angle);
  const float jitter = glm::radians(system.angle_jitter);
  Turtle turtle;
  turtle.radius = system.radius;
  turtle.step = system.step;
  std::vector<Turtle> stack;
  for (size_t m = 0; m < modules.symbols.size(); ++m) {
    const char symbol = modules.symbols[m];
    // Its value, if it has one
    const bool valued = modules.Count(m) > 0;
    const float value = valued ? modules.values[modules.first[m]] : 0.0f;
    const auto turn = [&] {
      const float by = valued ? glm::radians(value) : angle;
      return by + (jitter > 0.0f
                       ? jitter * static_cast<float>(random.Uniform() * 2 - 1)
                       : 0.0f);
    };
    switch (symbol) {
      case 'F':
      case 'f': {
        const glm::vec3 end =
            turtle.position + turtle.heading * (valued ? value : turtle.step);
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
      case '!':
        turtle.radius = valued ? value : turtle.radius * system.radius_scale;
        break;
      case '\'':
        turtle.step = valued ? value : turtle.step * system.step_scale;
        break;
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
          mark.size = valued ? value : 1.0f;
          mark.transform = glm::mat4(glm::vec4(-turtle.left, 0.0f),
                                     glm::vec4(turtle.heading, 0.0f),
                                     glm::vec4(turtle.up, 0.0f),
                                     glm::vec4(turtle.position, 1.0f));
        }
    }
  }
  shape.symbols = _Written(modules);
  return true;
}

}  // namespace Math
