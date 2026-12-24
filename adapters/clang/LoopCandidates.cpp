#include "LoopCandidates.hpp"
#include "ProverProcess.hpp"

#include <charconv>
#include <fstream>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>
#include <map>
#include <sstream>

namespace pork::ctranslate {
namespace {
// An overapproximation: any eligible position can improve the running best.
// Asking for the safety condition on every prefix avoids unwinding to the exit.
std::string clauses(unsigned trips) {
  const auto n = std::to_string(trips);
  return "(set-logic HORN)\n"
         "(declare-fun Reach (Int Int Int) Bool)\n"
         "(assert (forall ((k Int)) (Reach 0 (- 1) k)))\n"
         "(assert (forall ((s Int)(b Int)(k Int)) (=> (and (Reach s b k) (< s " +
         n +
         ")) (Reach (+ s 1) b k))))\n"
         "(assert (forall ((s Int)(b Int)(k Int)) (=> (and (Reach s b k) (< s " +
         n +
         ") (distinct s k)) (Reach (+ s 1) s k))))\n"
         "(assert (forall ((s Int)(b Int)(k Int)) (=> (Reach s b k) "
         "(or (= b (- 1)) (and (>= b 0) (< b " +
         n + ") (distinct b k))))))\n(check-sat)\n";
}

// Decode a small typed SMT-LIB fragment. No solver-supplied identifier or
// literal is emitted verbatim. Bound both expansion of let and arithmetic.
struct Unsupported {};
struct Term {
  std::string code;
  bool boolean;
  uint64_t magnitude;
};

class Model {
  std::istringstream input;
  std::map<std::string, Term> names;

  std::string token() {
    std::string t;
    if (!(input >> t)) throw Unsupported{};
    return t;
  }
  void need(const std::string& expected) {
    if (token() != expected) throw Unsupported{};
  }
  bool close() {
    input >> std::ws;
    return input.peek() == ')';
  }
  Term read(unsigned depth = 0) {
    if (depth > 48) throw Unsupported{};
    auto t = token();
    if (t != "(") {
      if (auto it = names.find(t); it != names.end()) return it->second;
      uint32_t v;
      auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), v);
      if (ec != std::errc{} || end != t.data() + t.size()) throw Unsupported{};
      return {std::to_string(v) + "LL", false, v};
    }
    auto op = token();
    if (op == "let") {
      need("(");
      need("(");
      auto key = token();
      auto value = read(depth + 1);
      need(")");
      need(")");
      auto previous = names.extract(key);
      names.emplace(key, std::move(value));
      auto body = read(depth + 1);
      names.erase(key);
      if (previous) names.insert(std::move(previous));
      need(")");
      return body;
    }
    Term a = read(depth + 1);
    if (op == "not" || op == "-") {
      if (a.boolean != (op == "not")) throw Unsupported{};
      need(")");
      return {(a.boolean ? "(!" : "(-") + a.code + ")", a.boolean, a.magnitude};
    }
    static const std::map<std::string, std::string> ops{{"and", "&&"}, {"or", "||"}, {"=", "=="}, {"distinct", "!="},
                                                        {"<", "<"},    {"<=", "<="}, {">", ">"},  {">=", ">="},
                                                        {"+", "+"},    {"*", "*"}};
    auto it = ops.find(op);
    if (it == ops.end()) throw Unsupported{};
    bool logical = op == "and" || op == "or";
    do {
      auto b = read(depth + 1);
      if (a.boolean != logical || b.boolean != logical || a.code.size() + b.code.size() > 16384) throw Unsupported{};
      constexpr uint64_t max = 1ULL << 60;
      uint64_t mag = 0;
      if (op == "+") mag = a.magnitude + b.magnitude;
      if (op == "*") {
        if (b.magnitude && a.magnitude > max / b.magnitude) throw Unsupported{};
        mag = a.magnitude * b.magnitude;
      }
      if (mag > max) throw Unsupported{};
      a = {"(" + a.code + " " + it->second + " " + b.code + ")", op != "+" && op != "*", mag};
    } while (logical && !close());
    need(")");
    return a;
  }

public:
  std::string decode(const std::string& text, const std::string& i, const std::string& b, const std::string& k) {
    std::string spaced;
    for (char c : text) {
      if (c == '(' || c == ')')
        spaced += std::string(" ") + c + " ";
      else
        spaced += c;
    }
    input.str(spaced);
    need("sat");
    need("(");
    need("(");
    need("define-fun");
    need("Reach");
    need("(");
    for (auto* variable : {&i, &b, &k}) {
      need("(");
      auto key = token();
      if (!names.emplace(key, Term{"((long long)(" + *variable + "))", false, 1ULL << 31}).second) throw Unsupported{};
      need("Int");
      need(")");
    }
    need(")");
    need("Bool");
    auto result = read();
    need(")");
    need(")");
    input >> std::ws;
    if (!input.eof() || !result.boolean) throw Unsupported{};
    return result.code;
  }
};
} // namespace

std::optional<std::string> searchCandidate(const std::string& generator, unsigned trips, const std::string& index,
                                           const std::string& best, const std::string& skip) {
  if (generator == "builtin")
    return "(" + best + " == -1 || (" + best + " >= 0 && " + best + " < " + index + " && " + best + " != " + skip +
           "))";
  auto fallback = [&]() -> std::optional<std::string> {
    llvm::errs() << "pork: " << generator << " supplied no usable invariant, using ordinary loop\n";
    return {};
  };
  auto bin = llvm::sys::findProgramByName(generator == "eldarica" ? "eld" : generator == "spacer" ? "z3" : "golem");
  if (!bin) return fallback();
  process::TempFile src, out, err;
  if (!process::makeTemp(src, "smt2") || !process::makeTemp(out, "out") || !process::makeTemp(err, "err"))
    return fallback();
  std::ofstream file(src.path.c_str());
  file << clauses(trips);
  if (generator == "spacer") file << "(get-model)\n";
  file.close();
  if (!file) return fallback();
  std::vector<llvm::StringRef> args{*bin};
  if (generator == "eldarica")
    args.insert(args.end(), {"-horn", "-ssol"});
  else if (generator == "spacer")
    args.push_back("fp.engine=spacer");
  else
    args.insert(args.end(), {"--print-witness", "-l", "QF_LIA"});
  args.push_back(src.path);
  std::optional<llvm::StringRef> redirects[] = {llvm::StringRef(""), llvm::StringRef(out.path),
                                                llvm::StringRef(err.path)};
  auto code = process::run(generator, *bin, args, redirects, {2, 1024, "search invariant"});
  if (!code || *code != 0) return fallback();
  std::ifstream result(out.path.c_str());
  std::string text(32768, ' ');
  result.read(text.data(), text.size());
  if (!result.eof()) return fallback();
  text.resize(result.gcount());
  try {
    return Model{}.decode(text, index, best, skip);
  } catch (const Unsupported&) {
    return fallback();
  }
}
} // namespace pork::ctranslate
