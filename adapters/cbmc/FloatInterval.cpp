#include "FloatInterval.hpp"

#include <llvm/ADT/APFloat.h>
#include <llvm/Support/Error.h>

#include <algorithm>
#include <optional>
#include <string>

namespace pork {
namespace {
using F = llvm::APFloat;
using View = std::string_view;
struct Range { F lo, hi; };
using Result = std::optional<Range>;

Result arithmetic(char op, const Range& a, const Range& b) {
  F zero = F::getZero(a.lo.getSemantics());
  if (op == '/' && b.lo <= zero && b.hi >= zero) return {};
  Result hull;
  for (auto& x : {a.lo, a.hi}) for (auto& y : {b.lo, b.hi}) {
    for (auto mode : {F::rmTowardNegative, F::rmTowardPositive}) {
      F z = x;
      switch (op) {
        case '+': z.add(y, mode); break;
        case '-': z.subtract(y, mode); break;
        case '*': z.multiply(y, mode); break;
        case '/': z.divide(y, mode); break;
        default: return {};
      }
      if (!z.isFinite()) return {};
      if (!hull) hull = Range{z, z};
      if (z < hull->lo) hull->lo = z;
      if (z > hull->hi) hull->hi = z;
    }
  }
  return hull;
}

bool take(View& s, View token) {
  if (!s.starts_with(token)) return false;
  s.remove_prefix(token.size());
  return true;
}

View word(View& s, View alphabet) {
  auto part = s.substr(0, s.find_first_not_of(alphabet));
  s.remove_prefix(part.size());
  return part;
}

// The translator parenthesizes every binary operation. Reject casts,
// implicit promotions, and any unconsumed token. No host FP environment.
struct Expression {
  View s, variable;
  bool single;

  std::optional<F> literal() {
    bool neg = take(s, "(-");
    auto text = word(s, "0123456789.eE+-");
    if (text.empty() || text.size() > 64 || text.find_first_of(".eE") == View::npos ||
        single != take(s, "f") || (neg && !take(s, ")"))) return {};
    F v(single ? F::IEEEsingle() : F::IEEEdouble());
    auto status = v.convertFromString(llvm::StringRef(text), F::rmNearestTiesToEven);
    if (!status) {
      llvm::consumeError(status.takeError());
      return {};
    }
    if (!v.isFinite()) return {};
    if (neg) v.changeSign();
    return v;
  }

  Result parse(const Range& x, unsigned depth = 0) {
    if (depth > 64) return {};
    if (take(s, variable)) return x;
    if (s.starts_with("(-") || !take(s, "(")) {
      if (auto v = literal()) return Range{*v, *v};
      return {};
    }
    View saved = s;
    bool extra = take(s, "((");
    if ((extra || take(s, "(")) && take(s, variable) && take(s, " >")) {
      bool inclusive = take(s, "=");
      if (!take(s, " ")) return {};
      auto k = literal();
      if (!k || !take(s, extra ? ")) ? " : ") ? ")) return {};
      F lower = *k, upper = *k;
      if (inclusive) upper.next(true);
      else lower.next(false);
      // Decline an empty arm. Reachability is checked separately.
      if (lower > x.hi || upper < x.lo) return {};
      auto left = parse({std::max(x.lo, lower), x.hi}, depth + 1);
      if (!left || !take(s, " : ")) return {};
      auto right = parse({x.lo, std::min(x.hi, upper)}, depth + 1);
      if (!right || !take(s, ")")) return {};
      return Range{std::min(left->lo, right->lo), std::max(left->hi, right->hi)};
    }
    s = saved;
    auto a = parse(x, depth + 1);
    if (!a || take(s, ")")) return a;
    if (s.size() < 3 || s[0] != ' ' || s[2] != ' ') return {};
    char op = s[1];
    s.remove_prefix(3);
    auto b = parse(x, depth + 1);
    if (!b || !take(s, ")")) return {};
    return arithmetic(op, *a, *b);
  }
};

bool location(View& s) {
  if (!take(s, "#line ") || word(s, "0123456789").empty() || !take(s, " \"")) return false;
  auto end = s.find_first_of("\"\n\\");
  if (end == s.npos) return false;
  s.remove_prefix(end);
  return take(s, "\"\n");
}
}  // namespace

bool intervalProof(View p) {
  // Match the whole generated program, including the inactive copy of
  // the function. Never ignore extra directives, checks, or wrappers.
  if (!take(p, "#ifndef PORK_BOUND\n#define PORK_BOUND ") || word(p, "0123456789").empty() ||
      !take(p, "ul\n#endif\n#ifndef PORK_CAP\n#define PORK_CAP ") || word(p, "0123456789").empty() ||
      !take(p, R"(ul
#endif
#ifndef PORK_LIM
#ifdef PORK_VECTOR_B
#define PORK_LIM 9223372036854775807ul
#else
#define PORK_LIM PORK_CAP
#endif
#endif
#define restrict restrict_pork
#define typeof typeof_pork
#define typeof_unqual typeof_unqual_pork
#ifndef PORK_LIMIT
#define PORK_LIMIT(c, m) (__CPROVER_assert((c), (m)), __CPROVER_assume(c))
#endif
#ifndef PORK_ASSUMED
#define PORK_ASSUMED(c, m) __CPROVER_assume(c)
#endif
)")) return false;
  bool single = p.starts_with("float ");
  std::string type = single ? "float" : "double", suffix = single ? "f" : "d";
  if (!take(p, type + " __VERIFIER_nondet_pork_" + type + "(void);\n"
      "int memcmp(const void *, const void *, unsigned long);\n" + type + " ")) return false;
  constexpr View letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789";
  std::string name(word(p, letters));
  if (!name.starts_with("f_") || !take(p, "(" + type + " ")) return false;
  std::string x(word(p, letters));
  if (x.empty() || !take(p, ");\n") || !location(p)) return false;
  std::string args = "(" + type + " " + x + ")\n{\n";
  if (!take(p, type + " " + name + args) || !location(p) || !take(p, "__CPROVER_assert(")) return false;
  auto pre = p.substr(0, p.find(", \""));
  if (!take(p, pre) || !take(p, ", \"precondition of '") || word(p, letters).empty() ||
      !take(p, "'\");\n")) return false;
  auto body = [&]() -> View {
    if (!take(p, "#ifdef PORK_REACH_" + name + "\n") || !location(p) ||
        !take(p, "__CPROVER_assert(0, \"pork: reached " + name + " 0\");\n#endif\n") ||
        !location(p) || !take(p, "return ")) return {};
    auto expr = p.substr(0, p.find(';'));
    if (!take(p, expr) || !take(p, ";\n}\n")) return {};
    return expr;
  };
  auto expr = body();
  if (expr.empty() || !location(p) || !take(p, type + " " + name + "__entry" + args) ||
      !location(p) || !take(p, "__CPROVER_assume(") || !take(p, pre) ||
      !take(p, ");\n#ifdef PORK_TRY_PRE\n__CPROVER_assume(PORK_TRY_PRE);\n#endif\n") ||
      body() != expr) return false;
  if (p != "void pork_harness(void)\n{\n  " + type + " pork_a0 = __VERIFIER_nondet_pork_" + type + "();\n"
      "  __CPROVER_assume(!__CPROVER_isnan" + suffix + "(pork_a0) && !__CPROVER_isinf" + suffix +
      "(pork_a0));\n  " + name + "__entry(pork_a0);\n}\n") return false;

  Expression domain{pre, x, single};
  if (!take(domain.s, "((" + x + " >= ")) return false;
  auto lo = domain.literal();
  if (!lo || !take(domain.s, ") && (" + x + " <= ")) return false;
  auto hi = domain.literal();
  if (!hi || domain.s != "))" || *lo > *hi) return false;
  Expression result{expr, x, single};
  return result.parse({*lo, *hi}).has_value() && result.s.empty();
}
}  // namespace pork
