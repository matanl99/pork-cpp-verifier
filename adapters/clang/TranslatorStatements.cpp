// The translation to C: statements, try, loop trips (induction: TranslatorInduction.cpp).
#include "Translator.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::ctranslate {

// --- Satser ---------------------------------------------------------------
// Meddelanden (SLV-106): källtexten inom '' på en
// rad, förkortad till 40 tecken, och platsen som "fil:rad" (filnamnet utan
// katalog, som bevisarens platser).
std::string Translator::quotedSource(SourceRange range) {
  CharSourceRange r = clang::Lexer::makeFileCharRange(CharSourceRange::getTokenRange(range), sm_, ctx_.getLangOpts());
  std::string text = clang::Lexer::getSourceText(r, sm_, ctx_.getLangOpts()).str();
  std::string flat;
  for (char ch : text) {
    bool space = ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r';
    if (space && (flat.empty() || flat.back() == ' ')) continue;
    flat += space ? ' ' : ch;
  }
  while (!flat.empty() && flat.back() == ' ') flat.pop_back();
  if (flat.size() > 40) flat = flat.substr(0, 37) + "...";
  return "'" + flat + "'";
}

std::string Translator::where(SourceLocation loc) {
  PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(loc));
  if (p.isInvalid()) return "an unknown place";
  return llvm::sys::path::filename(p.getFilename()).str() + ":" + std::to_string(p.getLine());
}

// Uttryckets text i källan (för meddelanden), också inne i ett makroargument.
std::string Translator::sourceText(const Expr& e) {
  CharSourceRange r = clang::Lexer::makeFileCharRange(CharSourceRange::getTokenRange(e.getSourceRange()), sm_,
                                                      ctx_.getLangOpts());
  return clang::Lexer::getSourceText(r, sm_, ctx_.getLangOpts()).str();
}

// SLV-136: each part `a + c <= b` (or <, or b >= a + c) of a PORK_PRE,
// with a + c unsigned: it also holds when a + c wraps around to a small
// value. The form that does not wrap, `a <= b && b - a >= c`, is kept for a
// tip. Not when both a and c are constants (nothing wraps) or one of them
// or b is signed (an addition that overflows is then a finding of its own).
void Translator::wrapBounds(const Expr* cond) {
  const auto* b = dyn_cast<BinaryOperator>(cond->IgnoreParenImpCasts());
  if (b == nullptr) return;
  if (b->getOpcode() == BO_LAnd) {
    wrapBounds(b->getLHS());
    wrapBounds(b->getRHS());
    return;
  }
  BinaryOperatorKind op = b->getOpcode();
  if (op != BO_LE && op != BO_LT && op != BO_GE && op != BO_GT) return;
  bool strict = op == BO_LT || op == BO_GT;
  const Expr* sum = op == BO_LE || op == BO_LT ? b->getLHS() : b->getRHS();
  const Expr* bound = op == BO_LE || op == BO_LT ? b->getRHS() : b->getLHS();
  const auto* add = dyn_cast<BinaryOperator>(sum->IgnoreParenImpCasts());
  if (add == nullptr || add->getOpcode() != BO_Add || !add->getType()->isUnsignedIntegerType()) return;
  const Expr* a = add->getLHS();
  const Expr* c = add->getRHS();
  auto literal = [](const Expr* x) { return isa<IntegerLiteral>(x->IgnoreParenImpCasts()); };
  auto fits = [&](const Expr* x) { return literal(x) || x->IgnoreParenImpCasts()->getType()->isUnsignedIntegerType(); };
  if (literal(a)) std::swap(a, c);
  if (literal(a) || !fits(a) || !fits(c) || !bound->IgnoreParenImpCasts()->getType()->isUnsignedIntegerType()) return;
  auto ca = expr(a);
  auto cb = expr(bound);
  auto cc = expr(c);
  if (!ca || !cb || !cc) return;
  // the source's text, in parentheses where it is not a single term
  auto shown = [&](const Expr* x) {
    std::string t = sourceText(*x->IgnoreParenImpCasts());
    return isa<BinaryOperator, ConditionalOperator>(x->IgnoreParenImpCasts()) ? "(" + t + ")" : t;
  };
  const char* lt = strict ? " < " : " <= ";
  const char* gt = strict ? " > " : " >= ";
  out_.wraps.push_back({"((" + *ca + ")" + lt + "(" + *cb + ") && (" + *cb + ") - (" + *ca + ")" + gt + "(" + *cc + "))",
                        shown(a) + lt + shown(bound) + " && " + shown(bound) + " - " + shown(a) + gt + shown(c),
                        sourceText(*b)});
}

std::string Translator::lineOf(SourceLocation loc) {
  PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(loc));
  if (p.isInvalid()) return "";
  return "#line " + std::to_string(p.getLine()) + " " + quoted(p.getFilename()) + "\n";
}

// Självtestet att varje sats nås inom modellens gränser
// (--vector-bound). En markör före satsen, bara i självtestets program
// (PORK_REACH_<namn>): en markör som inte nås fäller Silver. Inte före
// block, etiketter, assert eller throw (beviset ska visa att de senare
// inte nås).
bool Translator::unreachableCall(const Expr* e) {
  const auto* c = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
  const FunctionDecl* f = c != nullptr ? c->getDirectCallee() : nullptr;
  return f != nullptr && f->getQualifiedNameAsString() == "std::unreachable";
}

std::string Translator::reached(const Stmt* s) {
  s = withoutHints(s);
  if (s == nullptr || isa<CompoundStmt, NullStmt, SwitchCase>(s)) return "";
  // SLV-43, STN-175: like a throw, a handler is what the proof may show is
  // never entered; when it is entered its statements are checked as usual.
  if (handlerDepth_ > 0) return "";
  if (assertMacro(s, sm_, ctx_.getLangOpts())) return "";
  if (const auto* e = dyn_cast<Expr>(s)) {
    const Expr* inner = e;
    if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
    if (isa<CXXThrowExpr>(inner->IgnoreParens()) || unreachableCall(inner)) return "";
  }
  PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(s->getBeginLoc()));
  if (p.isInvalid()) return "";
  auto [it, fresh] = reachIds_.try_emplace(s, static_cast<unsigned>(out_.reach.size()));
  unsigned id = it->second;
  if (fresh) out_.reach.push_back({p.getLine(), p.getColumn(), harmless(s)});
  return "#ifdef " + reachMacro(out_.name) + "\n" + lineOf(s->getBeginLoc()) + "__CPROVER_assert(0, " +
         quoted(std::string(kReachMarker) + " " + out_.name + " " + std::to_string(id)) + ");\n#endif\n";
}

// SLV-70: en sats som inte kan ge ett körtidsfel: `return;` eller `return`
// av en konstant utan sidoeffekter, vars värde ryms i returtypen.
bool Translator::harmless(const Stmt* s) const {
  const auto* r = dyn_cast<ReturnStmt>(s);
  if (r == nullptr) return false;
  const Expr* v = r->getRetValue();
  if (v == nullptr) return true;
  if (v->HasSideEffects(ctx_)) return false;
  Expr::EvalResult outer;
  if (!v->EvaluateAsRValue(outer, ctx_) || outer.HasSideEffects || outer.HasUndefinedBehavior) return false;
  if (!outer.Val.isInt()) return outer.Val.isFloat();
  Expr::EvalResult inner;
  if (!v->IgnoreParenImpCasts()->EvaluateAsRValue(inner, ctx_) || !inner.Val.isInt()) return false;
  return llvm::APSInt::isSameValue(inner.Val.getInt(), outer.Val.getInt());
}

// En gren eller loopkropp: en ensam sats får block, så att markören hör till grenen.
Text Translator::branch(const Stmt* s) {
  if (s == nullptr) return std::string();
  TRY(b, stmt(s));
  std::string mark = reached(s);
  return mark.empty() ? b : "{\n" + mark + b + "}\n";
}

// STN-170 (Silver): en utskriftssats har inget eget körtidsfel. Det som
// skrivs är ingenting i programmets data; argumenten utvärderas och bevisas
// som andra uttryck (SLV-108: `({ int d = (w * h); ... })`). Att skrivningen lyckas och inte
// kastar (std::println: std::system_error) ingår i antagandet `output ...`
// och i betron på std::println. Inte en std::ostream&-parameter eller en
// egen inserterare än. nullopt: ingen utskriftssats.
bool Translator::isOutputStreamRecord(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_ostream" ||
      spec->getTemplateArgs().size() == 0)
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && (ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S) ||
                                                    ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_U));
}

// SLV-138: the stream type, and one object of it for std::cout, std::cerr
// and std::clog. Nothing reads it: what is written leaves the program.
Text Translator::streamStruct() {
  std::string name = "struct pork_ostream";
  if (types_.insert(name).second) {
    out_.decls.emplace_back(name, name + " {\n  char pork_unused;\n};\n");
    out_.decls.emplace_back("pork_std_stream", name + " pork_std_stream;\n");
  }
  return name;
}

// SLV-152: std::basic_istream<char>, as std::basic_ostream<char> in SLV-138.
bool Translator::isInputStreamRecord(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_istream" ||
      spec->getTemplateArgs().size() == 0)
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && (ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S) ||
                                                    ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_U));
}

// SLV-152: the input stream type, and one object of it for std::cin. It
// holds nothing the model reads: what a read gives is unknown, and its
// state flags are unknown when asked.
Text Translator::inputStreamStruct() {
  std::string name = "struct pork_istream";
  if (types_.insert(name).second) {
    out_.decls.emplace_back(name, name + " {\n  char pork_unused;\n};\n");
    out_.decls.emplace_back("pork_std_istream", name + " pork_std_istream;\n");
  }
  return name;
}

// SLV-152: std::cin is pork_std_istream, a std::istream& parameter its
// pointer. SLV-155: a local std::ifstream or std::istringstream is a
// variable of the struct.
Text Translator::inputStreamPointer(const Expr* e) {
  std::string s = inputStream(e);
  if (s == "std::cin") {
    TRY(t, inputStreamStruct());
    return std::string("(&pork_std_istream)");
  }
  if (s == "std::istream&") return address(e);
  if (s == "std::ifstream" || s == "std::istringstream") {
    TRY(t, inputStreamStruct());
    return address(e);
  }
  return fail("input from " + (s.empty() ? quotedSource(e->getSourceRange()) : "a " + s) +
              " is not translated yet (SLV-152)");
}

// SLV-152: a chain `in >> a >> b` or std::getline(in, s[, c]) (STN-171),
// as an expression whose value is whether the whole read succeeded, `!`
// around it negated. The characters are not modelled: when the read
// succeeds every target gets an unknown valid value; when it fails, each
// target may have got one ([istream.formatted.arithmetic]: 0, or the
// largest or smallest value when out of range; [string.io]: an empty
// string) or be as it was (a sentry that fails, [istream.formatted.reqmts];
// Stone has required that it holds a value). Each target's place is
// evaluated after the step before it has read ([expr.shift]/4: `in >> i >>
// v[i]` reads i first). nullopt: no read.
std::optional<Text> Translator::inputExpression(const Expr* e) {
  std::optional<InputExpr> in = inputExpr(e);
  if (!in) return std::nullopt;
  const Expr* top = e->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(top)) top = w->getSubExpr()->IgnoreParenImpCasts();
  bool negated = false;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(top); oc != nullptr && oc->getOperator() == OO_Exclaim)
    negated = true;
  if (const auto* dr = dyn_cast<DeclRefExpr>(in->streamExpr->IgnoreParenImpCasts()))  // SLV-176
    if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && knownStream(*vd))
      return knownStreamRead(*vd, *in, negated);
  TRY(sp, inputStreamPointer(in->streamExpr));
  std::string k = std::to_string(++loops_);
  std::string r = "pork_in" + k;
  std::string out = "({ (void)" + sp + "; _Bool " + r + " = " + nondet("_Bool") + ";\n";
  unsigned n = 0;
  for (const Expr* t : in->targets) {
    const Expr* x = t->IgnoreParenImpCasts();
    // a manipulator (std::hex, std::ws, ...): nothing to read into.
    if (const auto* dr = dyn_cast<DeclRefExpr>(x); dr != nullptr && isa<FunctionDecl>(dr->getDecl())) continue;
    QualType tt = t->getType().getNonReferenceType().getUnqualifiedType();
    TRY(ct, cType(tt));
    TRY(p, address(t));
    std::string pn = "pork_it" + k + "_" + std::to_string(++n);
    TRY(h, havocInto(tt, "(*" + pn + ")", true));
    out += "  " + ct + " *" + pn + " = " + p + ";\n  if (" + r + " || " + nondet("_Bool") + ") " + h;
  }
  if (in->delimiter != nullptr) {
    TRY(d, expr(in->delimiter));
    out += "  " + discarded(in->delimiter, d) + ";\n";
  }
  // one line: a line break would shift the line marks of what follows.
  out += "  " + std::string(negated ? "!" : "") + r + "; })";
  std::replace(out.begin(), out.end(), '\n', ' ');
  return Text(out);
}

// SLV-152: good(), fail(), bad(), eof(), `!in` and `in` as a condition on
// an input stream: unknown (nothing in the model follows the state flags;
// every target holds a valid value either way).
std::optional<Text> Translator::streamStateQuery(const Expr* e) {
  if (std::optional<Text> k = knownStreamMember(e)) return k;  // SLV-176
  const Expr* x = e->IgnoreParenImpCasts();
  const Expr* object = nullptr;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x); mc != nullptr && mc->getMethodDecl() != nullptr &&
                                                       sm_.isInSystemHeader(mc->getMethodDecl()->getLocation())) {
    std::string m = mc->getMethodDecl()->getNameAsString();
    if (isa<CXXConversionDecl>(mc->getMethodDecl()) || m == "good" || m == "fail" || m == "bad" || m == "eof" ||
        m == "is_open")
      object = mc->getImplicitObjectArgument();
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(x); oc != nullptr && oc->getOperator() == OO_Exclaim &&
                                                                oc->getNumArgs() == 1 && oc->getDirectCallee() != nullptr &&
                                                                sm_.isInSystemHeader(oc->getDirectCallee()->getLocation())) {
    object = oc->getArg(0);
  }
  if (object == nullptr) return std::nullopt;
  object = object->IgnoreParenImpCasts();
  if (!inputStream(object).empty()) {
    TRY(sp, inputStreamPointer(object));
    return Text("({ (void)" + sp + "; " + nondet("_Bool") + "; })");
  }
  // SLV-155: the same queries, and is_open(), on an output stream.
  if (standardStream(object).empty() && streamParameter(object).empty() && localStream(object).empty())
    return std::nullopt;
  TRY(sp, streamPointer(object));
  return Text("({ (void)" + sp + "; " + nondet("_Bool") + "; })");
}

// SLV-155: close(), flush() and put(c) on a stream that SLV-138, SLV-152 or
// SLV-155 translates, and str() of a local std::ostringstream. Nothing in
// the model follows what a stream holds: close and flush give the stream,
// put evaluates its character, and str() is an unknown valid string.
std::optional<Text> Translator::streamMemberCall(const Expr* e) {
  const Expr* x = e->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(x)) x = w->getSubExpr()->IgnoreParenImpCasts();
  const auto* mc = dyn_cast<CXXMemberCallExpr>(x);
  if (mc == nullptr || mc->getMethodDecl() == nullptr || !sm_.isInSystemHeader(mc->getMethodDecl()->getLocation()))
    return std::nullopt;
  std::string m = mc->getMethodDecl()->getNameAsString();
  if (m != "close" && m != "flush" && m != "put" && m != "str" && m != "clear") return std::nullopt;
  const Expr* object = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
  // STN-231: clear(state) on a stream whose flags the model does not
  // follow evaluates its argument and changes nothing the model reads.
  if (m == "clear" && (!localInStream(object).empty() || !localStream(object).empty())) {
    std::string args;
    for (const Expr* a : mc->arguments()) {
      if (isa<CXXDefaultArgExpr>(a)) continue;
      TRY(x, expr(a));
      args += discarded(a, x) + ", ";
    }
    if (!localInStream(object).empty()) {
      TRY(sp, inputStreamPointer(object));
      return Text("(" + args + "(void)" + sp + ")");
    }
    TRY(sp, streamPointer(object));
    return Text("(" + args + "(void)" + sp + ")");
  }
  if (m == "clear") return std::nullopt;
  if (m == "close" && !localInStream(object).empty()) {
    TRY(sp, inputStreamPointer(object));
    return Text(sp);
  }
  if (standardStream(object).empty() && streamParameter(object).empty() && localStream(object).empty())
    return std::nullopt;
  TRY(sp, streamPointer(object));
  if (m == "put") {
    if (mc->getNumArgs() != 1) return std::nullopt;
    TRY(c, expr(mc->getArg(0)));
    std::string k = "pork_os" + std::to_string(++loops_);
    return Text("({ struct pork_ostream *" + k + " = " + sp + "; " + discarded(mc->getArg(0), c) + "; " + k + "; })");
  }
  if (m != "str") return Text(sp);
  if (mc->getNumArgs() != 0 || localStream(object) != "std::ostringstream") return std::nullopt;
  QualType t = mc->getType().getNonReferenceType().getUnqualifiedType();
  TRY(ct, cType(t));
  std::string h = "pork_str" + std::to_string(++loops_);
  std::string out = "({ (void)" + sp + "; " + ct + " " + h + " = " + nondet(ct) + "; " + assumeValid(t, h) + " " + h + "; })";
  // one line: a line break would shift the line marks of what follows.
  std::replace(out.begin(), out.end(), '\n', ' ');
  return Text(out);
}

// SLV-25: std::nullptr_t and std::monostate have one value; in C a struct
// with a byte that is never read.
Text Translator::unitStruct() {
  std::string name = "struct pork_unit";
  if (types_.insert(name).second) out_.decls.emplace_back(name, name + " {\n  char pork_empty;\n};\n");
  return name;
}

// One inserted value of a chain, as statements: what is read is evaluated
// (and proved), a literal or a manipulator gives nothing.
Text Translator::insertedValue(const Expr* v) {
  const Expr* x = v->IgnoreParenImpCasts();
  if (const auto* dr = dyn_cast<DeclRefExpr>(x); dr != nullptr && isa<FunctionDecl>(dr->getDecl()))
    return std::string();
  if (isa<StringLiteral, CharacterLiteral>(x)) return std::string();
  // SLV-155: `out << in.rdbuf()` copies what is left of a local input
  // stream; nothing in the model follows it.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x); mc != nullptr && mc->getMethodDecl() != nullptr &&
                                                       mc->getMethodDecl()->getNameAsString() == "rdbuf" &&
                                                       sm_.isInSystemHeader(mc->getMethodDecl()->getLocation())) {
    TRY(sp, inputStreamPointer(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()));
    return "(void)" + sp + "; ";
  }
  if (const auto* m = dyn_cast<CallExpr>(v->IgnoreImplicit()); m != nullptr && m->getNumArgs() == 1)
    if (const FunctionDecl* fd = m->getDirectCallee(); fd != nullptr && sm_.isInSystemHeader(fd->getLocation())) {
      std::string mn = fd->getQualifiedNameAsString();
      if (mn == "std::setw" || mn == "std::setfill" || mn == "std::setprecision") x = m->getArg(0);
    }
  TRY(t, expr(x));
  return discarded(x, t) + "; ";  // SLV-108
}

// SLV-138: the stream an expression names, as a `struct pork_ostream *`:
// a standard stream is pork_std_stream, a std::ostream& parameter its
// pointer. A step of std's operator<< evaluates its value and gives its
// left operand ([ostream.formatted.reqmts]); a user inserter is a call of
// its translation, which returns its stream parameter (STN-170 allows no
// other return).
Text Translator::streamPointer(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  if (const CXXOperatorCallExpr* oc = insertionStep(e)) {
    if (userInserter(*oc->getDirectCallee())) return call(*oc);
    TRY(s, streamPointer(oc->getArg(0)));
    TRY(v, insertedValue(oc->getArg(1)));
    if (v.empty()) return s;
    std::string k = "pork_os" + std::to_string(++loops_);
    return "({ struct pork_ostream *" + k + " = " + s + "; " + v + k + "; })";
  }
  if (std::string st = standardStream(e); !st.empty()) {
    if (st != "std::cout" && st != "std::cerr" && st != "std::clog")
      return fail("output to " + st + " is not translated yet (STN-170)");
    TRY(t, streamStruct());
    return std::string("(&pork_std_stream)");
  }
  if (streamParameter(e) == "std::ostream&") return address(e);
  if (std::string l = localStream(e); !l.empty()) {
    if (l != "std::ofstream" && l != "std::ostringstream")
      return fail("output to a local " + l + " is not translated yet (SLV-155)");
    TRY(t, streamStruct());
    return address(e);  // SLV-155
  }
  return fail("stream " + quotedSource(e->getSourceRange()) + " at " + where(e->getBeginLoc()) +
              " is not translated yet (STN-170)");
}

std::optional<Text> Translator::outputStatement(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  std::vector<const Expr*> values;
  if (insertionStep(e) != nullptr) {
    std::string stream = insertionStream(e);
    if (stream.empty()) return std::nullopt;
    if (const auto* dr = dyn_cast<DeclRefExpr>(streamChainRoot(e)->IgnoreParenImpCasts()))  // SLV-176
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && knownStream(*vd))
        return knownStreamWrite(*vd, e);
    if (stream == "std::iostream&")
      return Text(fail("output to a std::iostream& parameter is not translated yet (STN-171)"));
    TRY(p, streamPointer(e));
    return Text("(void)" + p + ";\n");
  }
  if (const auto* call = dyn_cast<CallExpr>(e)) {
    const FunctionDecl* fd = call->getDirectCallee();
    if (fd == nullptr || !sm_.isInSystemHeader(fd->getLocation())) return std::nullopt;
    std::string n = fd->getQualifiedNameAsString();
    if (n != "std::print" && n != "std::println" && n != "fmt::print" && n != "fmt::println") return std::nullopt;
    if (call->getNumArgs() > 0 && streamParameter(call->getArg(0)) == "std::iostream&")
      return Text(fail("output to a std::iostream& parameter is not translated yet (STN-171)"));
    for (const Expr* a : call->arguments()) {
      // std::println(std::cout, ...), std::println(out, ...): the stream is
      // nothing in the program's data (SLV-138).
      if (standardFile(a) || !standardStream(a).empty() || !streamParameter(a).empty() ||
          formatStringFromLiteral(withoutConversions(a)))
        continue;
      values.push_back(a);
    }
  } else {
    return std::nullopt;
  }
  std::string out;
  for (const Expr* v : values) {
    TRY(t, insertedValue(v));
    if (!t.empty()) out += t + "\n";
  }
  return Text(out.empty() ? std::string(";\n") : out);
}

namespace {
// A precondition supplies a candidate for the existing checked loop counter.
// Never constrain the program with it: the bound may have changed since entry.
bool sameLimit(const Expr* a, const Expr* b) {
  a = a->IgnoreParenImpCasts();
  b = b->IgnoreParenImpCasts();
  if (const auto* x = dyn_cast<DeclRefExpr>(a)) {
    const auto* y = dyn_cast<DeclRefExpr>(b);
    return y && isa<ParmVarDecl>(x->getDecl()) && x->getDecl() == y->getDecl();
  }
  if (isa<CXXThisExpr>(a)) return isa<CXXThisExpr>(b);
  const auto* x = dyn_cast<MemberExpr>(a);
  const auto* y = dyn_cast<MemberExpr>(b);
  return x && y && x->getMemberDecl() == y->getMemberDecl() && sameLimit(x->getBase(), y->getBase());
}

// For -n look for a lower bound on n. Visit only conjunctions: either
// alternative of a disjunction could allow arbitrarily many iterations.
std::optional<std::uint64_t> entryLimit(const FunctionDecl& fn, const Expr* target) {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
  if (!body || !target->getType()->isIntegerType()) return std::nullopt;
  const auto* neg = dyn_cast<UnaryOperator>(target->IgnoreParenImpCasts());
  if (neg && (neg->getOpcode() != UO_Minus || !neg->getType()->isSignedIntegerType())) return std::nullopt;
  if (neg) target = neg->getSubExpr();
  std::optional<std::uint64_t> best;
  std::vector<const Expr*> work;
  for (const Stmt* s : body->body()) {
    const Expr* pre = preCondition(s);
    if (!pre) break;
    work.push_back(pre);
  }
  while (!work.empty()) {
    const auto* op = dyn_cast<BinaryOperator>(work.back()->IgnoreParenImpCasts());
    work.pop_back();
    if (!op) continue;
    if (op->getOpcode() == BO_LAnd) {
      work.push_back(op->getLHS());
      work.push_back(op->getRHS());
      continue;
    }
    if (!op->isRelationalOp()) continue;
    const Expr* low = op->getLHS();
    const Expr* high = op->getRHS();
    if (op->getOpcode() == BO_GT || op->getOpcode() == BO_GE) std::swap(low, high);
    if (!sameLimit(target, neg ? high : low)) continue;
    const Expr* constant = neg ? low : high;
    if (!constant->getType()->isIntegerType()) continue;
    auto c = constant->getIntegerConstantExpr(fn.getASTContext());
    if (!c || c->getBitWidth() > 64 || c->isNegative() != (neg != nullptr)) continue;
    // The absolute value, including the most negative signed integer.
    std::uint64_t k = neg ? (-*c).getZExtValue() : c->getZExtValue();
    if (k == 0 || k > 1'000'000'000) continue;
    if (op->getOpcode() == BO_LT || op->getOpcode() == BO_GT) --k;
    if (!best || k < *best) best = k;
  }
  return best;
}

// while (remaining > 0 && ...) { --remaining; }
std::optional<std::uint64_t> countdownLimit(const FunctionDecl& fn, const WhileStmt& w) {
  const Expr* test = w.getCond();
  const auto* op = dyn_cast<BinaryOperator>(test->IgnoreParenImpCasts());
  while (op && op->getOpcode() == BO_LAnd)
    op = dyn_cast<BinaryOperator>(op->getLHS()->IgnoreParenImpCasts());
  if (!op || op->getOpcode() != BO_GT) return std::nullopt;
  const auto* zero = dyn_cast<IntegerLiteral>(op->getRHS()->IgnoreParenImpCasts());
  if (!zero || !zero->getValue().isZero()) return std::nullopt;
  const Stmt* body = w.getBody();
  if (const auto* block = dyn_cast<CompoundStmt>(body); block && block->size() == 1) body = block->body_front();
  const auto* dec = dyn_cast<UnaryOperator>(body);
  if (!dec || !dec->isDecrementOp() || !sameLimit(op->getLHS(), dec->getSubExpr())) return std::nullopt;
  return entryLimit(fn, op->getLHS());
}
}  // namespace

Text Translator::stmt(const Stmt* s) {
  s = withoutHints(s);
  if (s == nullptr) return std::string();
  // SLV-74: break och continue lämnar omfången innanför loopen/switchen.
  bool loop = isa<WhileStmt, DoStmt, ForStmt, CXXForRangeStmt>(s), sw = isa<SwitchStmt>(s);
  struct Depths {
    std::vector<std::size_t>* b = nullptr;
    std::vector<std::size_t>* c = nullptr;
    ~Depths() {
      if (b != nullptr) b->pop_back();
      if (c != nullptr) c->pop_back();
    }
  } depths;
  if (loop || sw) {
    breakDepth_.push_back(scopes_.size());
    depths.b = &breakDepth_;
  }
  if (loop) {
    continueDepth_.push_back(scopes_.size());
    depths.c = &continueDepth_;
  }
  std::string at = lineOf(s->getBeginLoc());
  if (auto a = assertMacro(s, sm_, ctx_.getLangOpts())) {  // som SPARK:s pragma Assert
    TRY(c, expr(a->condition));
    return at + "__CPROVER_assert(" + c + ", " + quoted("assertion '" + a->text + "'") + ");\n";
  }
  // SLV-33, STN-221: an assumption that does not hold is undefined
  // ([dcl.attr.assume]/2): proved like an assert, never assumed.
  if (std::vector<const Expr*> as = assumptions(s); !as.empty()) {
    std::string out;
    for (const Expr* a : as) {
      TRY(c, expr(a));
      out += at + "__CPROVER_assert(" + c + ", " + quoted("assumption " + quotedSource(a->getSourceRange())) +
             ");\n";
    }
    return out;
  }
  if (const auto* e = dyn_cast<Expr>(s)) {
    // SLV-43: ett kast (STN-83) är ett körtidsfel i Silver: beviset ska visa
    // att satsen inte nås under förvillkoren (som raise i SPARK). Vägen
    // slutar där.
    const Expr* inner = e;
    if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
    if (const auto* te = dyn_cast<CXXThrowExpr>(inner->IgnoreParens())) {
      std::string type = "an exception";
      if (const Expr* op = te->getSubExpr())
        if (const CXXRecordDecl* rd = op->getType()->getAsCXXRecordDecl()) type = rd->getQualifiedNameAsString();
      // STN-175: in a try block with a handler for it, a jump to the
      // handler. The exception object is not translated: its arguments
      // shall be literals (nothing in them can fail).
      const CXXRecordDecl* thrownClass = te->getSubExpr() ? te->getSubExpr()->getType()->getAsCXXRecordDecl() : nullptr;
      if (te->getSubExpr() != nullptr && thrownClass != nullptr && literalArguments(te->getSubExpr()) &&
          quietConstruction(te->getSubExpr()))
        if (std::optional<std::string> jump = catchJump(thrownClass->getQualifiedNameAsString(), thrownClass))
          return "{\n" + at + *jump + "\n}\n";
      // Ett block: som ensam gren i en if gäller antagandet bara där.
      return "{\n" + at + "__CPROVER_assert(0, " + quoted("throw " + type + " is reachable") + ");\n__CPROVER_assume(0);\n}\n";
    }
    // [utility.unreachable]: reaching std::unreachable() is
    // undefined; the proof shows it is not reached, as for a throw.
    if (unreachableCall(inner))
      return "{\n" + at + "__CPROVER_assert(0, " + quoted("std::unreachable may be reached") + ");\n__CPROVER_assume(0);\n}\n";
    if (auto out = outputStatement(inner)) {
      if (!*out) return *out;
      return at + **out;
    }
    TRY(x, expr(e));
    return at + (keepsItself(e) ? x : discarded(e, x)) + ";\n";  // SLV-108
  }
  if (const auto* cs = dyn_cast<CompoundStmt>(s)) {
    std::string out = "{\n";
    scopes_.emplace_back();
    // A block inside a statement (a lambda's body in a declaration) leaves
    // that statement the direct child of its own block.
    struct Leave {
      std::vector<std::vector<std::string>>& s;
      const Stmt*& child;
      const Stmt* outer;
      ~Leave() {
        s.pop_back();
        child = outer;
      }
    } leave{scopes_, directChild_, directChild_};
    for (const Stmt* child : cs->body()) {
      directChild_ = withoutHints(child);
      TRY(c, stmt(child));
      out += reached(child) + c;
    }
    return out + destroyFrom(scopes_.size() - 1) + "}\n";  // SLV-74: blockets slut
  }
  if (isa<NullStmt>(s)) return at + ";\n";
  if (isa<BreakStmt>(s)) {
    std::string d = breakDepth_.empty() ? "" : destroyFrom(breakDepth_.back());
    return d.empty() ? at + "break;\n" : "{\n" + d + at + "break;\n}\n";
  }
  if (isa<ContinueStmt>(s)) {
    std::string d = continueDepth_.empty() ? "" : destroyFrom(continueDepth_.back());
    return d.empty() ? at + "continue;\n" : "{\n" + d + at + "continue;\n}\n";
  }
  // SLV-76: med NRVO kan kompilatorn hoppa över flyttkonstruktorn eller köra den.
  if (const auto* r = dyn_cast<ReturnStmt>(s);
      r != nullptr && r->getNRVOCandidate() != nullptr && userMove(r->getNRVOCandidate()->getType()))
    return fail("return of a local whose type has a user-provided copy or move constructor (elision is optional)");
  if (const auto* r = dyn_cast<ReturnStmt>(s); r != nullptr && !destroyFrom(0).empty()) {
    // SLV-74: värdet räknas ut, sedan förstörs lokalerna, sedan eftervillkoret.
    // En lokal med egen destruktor som returneras kan vara elided (NRVO) eller
    // kopierad och förstörd: översätts inte.
    if (const Expr* v = r->getRetValue()) {
      const Expr* e = v->IgnoreImplicit();
      if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1)
        e = ce->getArg(0)->IgnoreImplicit();  // kopia eller flytt av en lokal
      const auto* dr = dyn_cast<DeclRefExpr>(e);
      const VarDecl* nrvo = r->getNRVOCandidate();
      if ((nrvo != nullptr && destroys(nrvo->getType())) ||
          (dr != nullptr && isa<VarDecl>(dr->getDecl()) && destroys(dr->getType())))
        return fail("return of a local whose destruction runs a user-provided destructor (not translated yet)");
    }
    std::string d = destroyFrom(0);
    if (r->getRetValue() == nullptr) return "{\n" + d + at + postCheck_ + "\nreturn;\n}\n";
    TRY(rt, returnCType());
    TRY(x, returnValue(r->getRetValue()));
    return "{\n" + at + rt + " pork_result = " + x + ";\n" + d + at + postCheck_ + "\nreturn pork_result;\n}\n";
  }
  if (const auto* r = dyn_cast<ReturnStmt>(s)) {
    if (postCheck_.empty()) {
      if (r->getRetValue() == nullptr) return at + "return;\n";
      TRY(x, returnValue(r->getRetValue()));
      return at + "return " + x + ";\n";
    }
    if (r->getRetValue() == nullptr) return "{\n" + at + postCheck_ + "\nreturn;\n}\n";
    TRY(rt, returnCType());
    TRY(x, returnValue(r->getRetValue()));
    return "{\n" + at + rt + " pork_result = " + x + ";\n" + at + postCheck_ + "\nreturn pork_result;\n}\n";
  }
  if (const auto* d = dyn_cast<DeclStmt>(s)) {
    std::string out;
    for (const Decl* decl : d->decls()) {
      if (isa<StaticAssertDecl>(decl)) continue;  // STN-64
      if (isa<UsingDecl, UsingDirectiveDecl>(decl)) continue;  // STN-81: bara namnuppslagning
      if (localDataStruct(*decl)) continue;  // STN-14: typen skrivs av cType som andra structar
      // SLV-161: a local enumeration, namespace alias or using-enum is only
      // names; a local class is an ordinary class, written by cType where
      // used, its member functions translated as other callees.
      if (isa<EnumDecl, NamespaceAliasDecl, UsingEnumDecl>(decl)) continue;
      if (const auto* rd = dyn_cast<CXXRecordDecl>(decl);
          rd != nullptr && rd->isThisDeclarationADefinition() && !rd->isUnion() && !rd->isLambda())
        continue;
      // SLV-102: `using T = ...;`, `typedef ... T;`: ingen C-kod, cType ser
      // igenom aliaset där det används. (En variabel längd har Stone avböjt.)
      if (isa<TypedefNameDecl>(decl)) continue;
      const auto* vd = dyn_cast<VarDecl>(decl);
      if (vd != nullptr && vd == argvCopy_) continue;  // STN-187: a parameter in C (run)
      if (vd == nullptr)
        return fail("local declaration of " + std::string(decl->getDeclKindName()) + " " +
                    (isa<NamedDecl>(decl) ? "'" + cast<NamedDecl>(decl)->getNameAsString() + "' " : "") + "at " +
                    where(decl->getLocation()) + " is not supported; move it out of the function");
      TRY(v, local(*vd));
      out += at + v;
      // SLV-159: a deferred task that writes ran only if it was fetched
      // before its future's end ([futures.async]/3).
      if (auto it = tasks_.find(vd); it != tasks_.end() && it->second.mayNotRun() && it->second.deferred &&
                                     !scopes_.empty() && s == directChild_) {
        const std::string n = varName(*vd);
        scopes_.back().push_back("__CPROVER_assume(" + n + "__fetched || !" + n + "__ran);\n");
      }
      // SLV-74: en lokal med egen destruktor förstörs vid blockets slut.
      if (!vd->getType()->isReferenceType() && destroys(vd->getType())) {
        std::string n = varName(*vd);
        const CXXDestructorDecl* dd = directDestructor(vd->getType());
        const auto* uspec = uniqueSpec(vd->getType());
        std::optional<std::string> members;
        // SLV-74: std::optional<T> over an owner T runs T's destructor when
        // it holds a value.
        if (const auto* ospec = optionalSpec(vd->getType()); ospec != nullptr && calleeDestroys(optionalValue(*ospec)))
          members = "if (" + n + ".has) " + destructorCall(*directDestructor(optionalValue(*ospec)), "&" + n + ".v");
        // SLV-74: a std::vector over an owner destroys each element.
        if (const auto* vspec = sequenceSpec(vd->getType());
            vspec != nullptr && vectorOwner(optionalValue(*vspec))) {
          std::string i = "pork_d" + std::to_string(++loops_);
          std::string call = destructorCall(*directDestructor(optionalValue(*vspec)), "&" + n + ".data[" + i + "]");
          members = "for (unsigned long " + i + " = 0; " + i + " < " + n + ".size; ++" + i + ") " + call;
        }
        if (dd == nullptr && uspec == nullptr && !members && !(members = memberDestruction(vd->getType(), n)))
          return fail("local '" + n + "' whose destruction runs a user-provided destructor of a member or base (not translated yet)");
        if (vd->isStaticLocal() || scopes_.empty() || s != directChild_)
          return fail("local '" + n + "' with a user-provided destructor outside a block (not translated yet)");
        if (members) {
          scopes_.back().push_back(*members);
        } else if (dd != nullptr) {
          scopes_.back().push_back(destructorCall(*dd, "&" + n));
        } else {  // SLV-77: en unique_ptr förstör det den äger
          TRY(destroy, ownedDestruction(uspec->getTemplateArgs()[0].getAsType(), n));
          scopes_.back().push_back(destroy + ";\n");
        }
      }
    }
    return out;
  }
  if (const auto* i = dyn_cast<IfStmt>(s)) {
    // SLV-61: vid körning tas else-grenen i `if consteval` och then-grenen i
    // `if !consteval` ([stmt.if]); bara den översätts och bevisas.
    if (i->isConsteval()) {
      const Stmt* run = i->isNegatedConsteval() ? i->getThen() : i->getElse();
      if (run == nullptr) return std::string();
      TRY(b, branch(run));
      return at + "{\n" + b + "}\n";
    }
    // SLV-63: i `if constexpr` finns bara den valda grenen ([stmt.if]); den
    // bortvalda är ingen kod vid körning och räknas inte som död (SLV-52).
    // Init-satsen och villkorsvariabeln körs ändå.
    if (std::optional<const Stmt*> kept = i->getNondiscardedCase(ctx_);
        kept && i->getConditionVariableDeclStmt() == nullptr) {
      std::string out;
      if (i->getInit() != nullptr) {
        TRY(x, stmt(i->getInit()));
        out += x;
      }
      if (*kept != nullptr) {
        TRY(b, branch(*kept));
        out += b;
      }
      return at + "{\n" + out + "}\n";
    }
    std::string init;
    if (i->getInit() != nullptr) {
      TRY(x, stmt(i->getInit()));
      init = x;
    }
    if (i->getConditionVariableDeclStmt() != nullptr) {
      TRY(x, stmt(i->getConditionVariableDeclStmt()));
      init += x;
    }
    TRY(c, expr(i->getCond()));
    TRY(t, branch(i->getThen()));
    TRY(e, branch(i->getElse()));
    std::string out = at + "if (" + c + ")\n" + t + (i->getElse() ? "else\n" + e : "");
    return init.empty() ? out : "{\n" + init + out + "}\n";
  }
  if (const auto* w = dyn_cast<WhileStmt>(s)) {
    if (w->getConditionVariable() != nullptr) return fail("while with a condition variable");
    if (!unrolling_) {
      if (std::optional<Induction> ind = induction(*w)) {  // SLV-125
        TRY(proof, inductionLoop(*ind, at));
        return orUnrolled(proof, *w);
      }
      if (std::optional<RoundsInduction> r = roundsInduction(*w)) {  // SLV-156
        TRY(proof, inductionRounds(*r, at));
        return orUnrolled(proof, *w);
      }
    }
    TRY(c, loopCondition(w->getCond()));
    TRY(b, branch(w->getBody()));
    LoopCounter n = loopCounter(at, false, countdownLimit(fd_, *w), w->getBeginLoc(), iteratorCondition(w->getCond()), true);
    return "{\n" + n.decl + at + "while (" + c + ")\n" + loopBody(n.check + b) + "}\n";
  }
  if (const auto* d = dyn_cast<DoStmt>(s)) {
    TRY(b, branch(d->getBody()));
    TRY(c, expr(d->getCond()));
    std::string condAt = lineOf(d->getCond()->getBeginLoc());  // villkoret står efter kroppen
    LoopCounter n = loopCounter(condAt, true);
    return "{\n" + n.decl + at + "do\n" + loopBody(n.check + b) + condAt + "while (" + c + ");\n}\n";
  }
  if (const auto* f = dyn_cast<ForStmt>(s)) {
    if (f->getConditionVariable() != nullptr) return fail("for with a condition variable");
    // SLV-125: a loop down by induction before the unrolled positions
    if (!unrolling_ && f->getInc() == nullptr)
      if (std::optional<Induction> ind = induction(*f)) {
        TRY(proof, inductionLoop(*ind, at));
        return orUnrolled(proof, *f);
      }
    if (auto loop = array_positions::permittedLoop(*f, ctx_)) return positionLoop(*f, *loop, at);  // STN-191
    if (positionIntervals && array_positions::intervalLoop(*f, ctx_))
      return fail("interval position loop (not translated yet)");
    if (!unrolling_) {
      if (std::optional<Induction> ind = induction(*f); ind && !ind->generic) {  // SLV-125
        TRY(proof, inductionLoop(*ind, at));
        return orUnrolled(proof, *f);
      } else if (ind) {
        // a round of statements: what cannot be translated so is unrolled
        CFunction saved = out_;
        std::set<const VarDecl*> savedPointers = pointers_;
        if (Text proof = inductionLoop(*ind, at)) return orUnrolled(*proof, *f);
        out_ = std::move(saved);
        pointers_ = std::move(savedPointers);
      }
      if (std::optional<SearchFor> sf = searchFor(*f)) {  // SLV-127
        TRY(proof, searchLoop(*f, *sf, at));
        return orUnrolled(proof, *f, true);
      }
      wholeSpanNote(*f);
      keptSizeNote(*f);
    }
    TRY(init, stmt(f->getInit()));
    std::string c, inc;
    if (f->getCond()) {
      TRY(x, loopCondition(f->getCond()));
      c = x;
    }
    if (f->getInc()) {
      TRY(x, expr(f->getInc()));
      inc = x;
    }
    TRY(b, branch(f->getBody()));
    bool atMost = false;
    std::optional<std::uint64_t> trips = fixedTrips(*f, &atMost);
    LoopCounter n = loopCounter(at, false, trips, f->getBeginLoc(),
                                f->getCond() != nullptr && iteratorCondition(f->getCond()), atMost);
    std::string hint = constantTrips(*f) ? unrollHint(*constantTrips(*f)) : std::string();
    return "{\n" + init + n.decl + hint + at + "for (; " + c + "; " + inc + ")\n" + loopBody(n.check + b) + "}\n";
  }
  if (const auto* sw = dyn_cast<SwitchStmt>(s)) {
    if (sw->getConditionVariable() != nullptr) return fail("switch with a condition variable");
    TRY(init, stmt(sw->getInit()));
    TRY(c, expr(sw->getCond()));
    TRY(b, stmt(sw->getBody()));
    std::string out = at + "switch (" + c + ")\n" + b;
    return init.empty() ? out : "{\n" + init + out + "}\n";
  }
  if (const auto* c = dyn_cast<CaseStmt>(s)) {
    if (c->caseStmtIsGNURange()) return fail("case range");
    Expr::EvalResult r;
    if (!c->getLHS()->EvaluateAsInt(r, ctx_)) return fail("non-constant case label");
    TRY(k, intLiteral(r.Val.getInt(), c->getLHS()->getType()));
    TRY(b, stmt(c->getSubStmt()));
    return at + "case " + k + ":\n" + reached(c->getSubStmt()) + b;
  }
  if (const auto* d = dyn_cast<DefaultStmt>(s)) {
    TRY(b, stmt(d->getSubStmt()));
    return at + "default:\n" + reached(d->getSubStmt()) + b;
  }
  if (const auto* rf = dyn_cast<CXXForRangeStmt>(s)) {
    // [stmt.ranged]/1: the init-statement runs once, in a block around the
    // loop, as for a for statement and a switch.
    if (rf->getInit() == nullptr) return rangeFor(*rf, at);
    TRY(init, stmt(rf->getInit()));
    TRY(loop, rangeFor(*rf, at));
    return "{\n" + init + loop + "}\n";
  }
  // SLV-43, STN-175: a try block (tryStmt).
  if (const auto* ts = dyn_cast<CXXTryStmt>(s)) return tryStmt(*ts, at);
  return fail("statement " + quotedSource(s->getSourceRange()) + " at " + where(s->getBeginLoc()) +
              " is not supported (" + s->getStmtClassName() + ")");
}

// SLV-43, STN-175: the exception object of a handler (`e`), which Stone
// lets a handler use only as `e.what()`. Its text is the implementation's
// ([exception]/what: an implementation-defined NTBS), so it is a valid,
// non-null pointer to a char with an unknown value, made when the handler
// is entered; nothing in Stone reaches past that char (no pointer
// arithmetic, STN-39). Any other use is not translated.
const VarDecl* Translator::caughtWhat(const Expr* e) const {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParens());
  if (mc == nullptr || mc->getNumArgs() != 0) return nullptr;
  const CXXMethodDecl* md = mc->getMethodDecl();
  const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* vd = dr == nullptr ? nullptr : dyn_cast<VarDecl>(dr->getDecl());
  if (vd == nullptr || !caught_.contains(vd) || md == nullptr || md->getNameAsString() != "what") return nullptr;
  return vd;
}

std::optional<Text> Translator::caughtObject(const Expr* e) {
  const Expr* x = e->IgnoreParens();
  if (const VarDecl* vd = caughtWhat(x)) return Text("((const char*)&" + caught_.at(vd) + ")");
  if (const auto* dr = dyn_cast<DeclRefExpr>(x))
    if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && caught_.contains(vd))
      return Text(fail("the exception object '" + vd->getNameAsString() +
                       "' of a handler is translated only in e.what()"));
  return std::nullopt;
}

// Does a class of the program override std::exception::what on the way
// from `c` up to std? Then the handler would run its code.
bool Translator::ownWhat(const CXXRecordDecl* c) const {
  if (c == nullptr || !c->hasDefinition()) return false;
  c = c->getDefinition();
  if (sm_.isInSystemHeader(c->getLocation())) return false;
  for (const CXXMethodDecl* m : c->methods())
    if (m->getNameAsString() == "what" && m->getNumParams() == 0 && !m->isImplicit()) return true;
  for (const CXXBaseSpecifier& b : c->bases())
    if (ownWhat(b.getType()->getAsCXXRecordDecl())) return true;
  return false;
}

// SLV-43, STN-175: a try block is its body, and each handler that a check
// in the body can jump to (check(), catchJump()) is a block behind a
// label after it. A throw statement in the body, a std call that throws
// (cyl_bessel_j, at) and nothing else jumps; a throw in a called function
// stays an assertion. A handler that nothing jumps to is not translated:
// it is never entered. The exception object is translated only in
// e.what() (caughtObject), and not when a class that overrides what() may
// reach the handler; a temporary with a destructor of the program in the
// body is not supported (the jump would skip it).
Text Translator::tryStmt(const CXXTryStmt& ts, const std::string& at) {
  // The operand of a throw is not translated (a check, or a jump), so its
  // temporaries do not count.
  std::function<bool(const Stmt*)> userTemporary = [&](const Stmt* x) {
    if (x == nullptr || isa<CXXThrowExpr, LambdaExpr>(x)) return false;
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x); b != nullptr && destroys(b->getType())) return true;
    for (const Stmt* c : x->children())
      if (userTemporary(c)) return true;
    return false;
  };
  if (userTemporary(ts.getTryBlock())) return fail("a temporary with a destructor of the program in a try block");
  unsigned id = ++tryCount_;
  tries_.push_back({id, &ts, scopes_.size(), std::vector<bool>(ts.getNumHandlers(), false),
                    std::vector<bool>(ts.getNumHandlers(), false)});
  Text body = stmt(ts.getTryBlock());
  std::vector<bool> used = tries_.back().used;
  std::vector<bool> ownWhatAt = tries_.back().ownWhat;
  tries_.pop_back();
  if (!body) return body;
  std::string out = "{\n" + at + *body;
  std::string end = "pork_try_end_" + std::to_string(id);
  bool any = std::ranges::find(used, true) != used.end();
  if (!any) return out + "}\n";
  out += "goto " + end + ";\n";
  for (unsigned k = 0; k < ts.getNumHandlers(); ++k) {
    if (!used[k]) continue;
    const CXXCatchStmt* h = ts.getHandler(k);
    std::string enter;
    const VarDecl* e = h->getExceptionDecl();
    bool named = e != nullptr && e->isUsed();
    if (named) {
      if (ownWhatAt[k])
        return fail("the exception object '" + e->getNameAsString() +
                    "' of a handler may be of a class that overrides what() (not translated yet)");
      std::string w = "pork_what_" + std::to_string(id) + "_" + std::to_string(k);
      enter = "char " + w + " = " + nondet("char") + ";\n";
      caught_[e] = w;
    }
    ++handlerDepth_;
    Text hb = stmt(h->getHandlerBlock());
    --handlerDepth_;
    if (named) caught_.erase(e);
    if (!hb) return hb;
    out += "pork_catch_" + std::to_string(id) + "_" + std::to_string(k) + ":;\n{\n" + enter + *hb + "}\n" +
           "goto " + end + ";\n";
  }
  return out + end + ":;\n}\n";
}

// The operand of a throw whose construction cannot fail: a construction
// (through conversions and temporaries) whose arguments are literals.
// STN-83: the construction of a thrown object that is not
// translated cannot fail: a std exception class, or a class of the
// program whose constructor inherits a std constructor, or has an empty
// body and only passes its parameters (or literals) unchanged to a std
// base and to fields of the same type.
bool Translator::quietConstruction(const Expr* e) const {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
    else break;
  }
  const auto* ce = dyn_cast<CXXConstructExpr>(e);
  if (ce == nullptr) return false;
  const CXXConstructorDecl* ctor = ce->getConstructor();
  if (sm_.isInSystemHeader(sm_.getExpansionLoc(ctor->getLocation()))) return true;
  if (ctor->isInheritingConstructor()) {
    const CXXConstructorDecl* from = ctor->getInheritedConstructor().getConstructor();
    return from != nullptr && sm_.isInSystemHeader(sm_.getExpansionLoc(from->getLocation()));
  }
  const auto* body = dyn_cast_or_null<CompoundStmt>(ctor->getBody());
  if (body == nullptr || !body->body_empty()) return false;
  auto plain = [&](const Expr* x, QualType to) {
    x = x->IgnoreParens();
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(x)) {
      if (ic->getCastKind() != CK_LValueToRValue && ic->getCastKind() != CK_NoOp) return false;
      x = ic->getSubExpr()->IgnoreParens();
    }
    if (!ctx_.hasSameUnqualifiedType(x->getType().getNonReferenceType(), to.getNonReferenceType())) return false;
    if (isa<IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr, CharacterLiteral>(x)) return true;
    const auto* dr = dyn_cast<DeclRefExpr>(x);
    return dr != nullptr && isa<ParmVarDecl>(dr->getDecl());
  };
  for (const CXXCtorInitializer* init : ctor->inits()) {
    const Expr* x = init->getInit();
    if (const auto* ew = dyn_cast<ExprWithCleanups>(x)) x = ew->getSubExpr();
    if (init->isBaseInitializer()) {
      const auto* bc = dyn_cast<CXXConstructExpr>(x->IgnoreImplicit());
      if (bc == nullptr || !sm_.isInSystemHeader(sm_.getExpansionLoc(bc->getConstructor()->getLocation())))
        return false;
      for (unsigned i = 0; i < bc->getNumArgs(); ++i)
        if (!isa<CXXDefaultArgExpr>(bc->getArg(i)) && !plain(bc->getArg(i), bc->getConstructor()->getParamDecl(i)->getType()))
          return false;
    } else if (const FieldDecl* fd = init->getMember()) {
      if (!fd->getType()->isScalarType() || !plain(x, fd->getType())) return false;
    } else {
      return false;
    }
  }
  return true;
}

bool Translator::literalArguments(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
    else break;
  }
  const auto* ce = dyn_cast<CXXConstructExpr>(e);
  if (ce == nullptr) return false;
  for (const Expr* a : ce->arguments()) {
    const Expr* x = a->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* inner = dyn_cast<CXXConstructExpr>(x); inner != nullptr && inner->getNumArgs() >= 1 &&
        std::all_of(inner->arg_begin() + 1, inner->arg_end(), [](const Expr* d) { return isa<CXXDefaultArgExpr>(d); }))
      x = inner->getArg(0)->IgnoreParenImpCasts();
    if (!quietArgument(x)) return false;
  }
  return true;
}

// an argument of a thrown object's constructor whose evaluation
// cannot fail (only std::bad_alloc, assumed as everywhere): a literal, a
// variable, std::to_string of one, or + of std::strings and literals.
bool Translator::quietArgument(const Expr* x) {
  x = x->IgnoreParenImpCasts();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* inner = dyn_cast<CXXConstructExpr>(x); inner != nullptr && inner->getNumArgs() >= 1 &&
      std::all_of(inner->arg_begin() + 1, inner->arg_end(), [](const Expr* d) { return isa<CXXDefaultArgExpr>(d); }))
    x = inner->getArg(0)->IgnoreParenImpCasts();
  if (isa<StringLiteral, IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr, CharacterLiteral, CXXDefaultArgExpr>(x))
    return true;
  if (const auto* dr = dyn_cast<DeclRefExpr>(x)) {
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    return vd != nullptr && !vd->getType()->isPointerType();
  }
  const auto* call = dyn_cast<CallExpr>(x);
  const FunctionDecl* fn = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fn == nullptr || !fn->isInStdNamespace()) return false;
  std::string name = fn->getNameAsString();
  bool plus = fn->getOverloadedOperator() == OO_Plus;
  if (name != "to_string" && !plus) return false;
  if (plus && !call->getType()->isRecordType()) return false;
  for (const Expr* a : call->arguments())
    if (!quietArgument(a)) return false;
  return true;
}

// SLV-81: varvräknare i while, do, for och range-for: kroppen får köras lika
// många gånger som cbmc tillåter med --unwinding-assertions (K - 1 varv för
// while/for, K för do). Kontrollen står först
// i kroppen, på loopens rad (#line; för do villkorets rad, där bevisarnas
// unwinding assertion står), med cbmc:s text för samma fynd. Bevisarens egen
// unwinding assertion kan ge samma fynd en gång till; reasonFor räknar dem
// som ett. Mätt på korpus 163 med ESBMC: kontrollen i villkoret
// (`c && ({...})`) gjorde räknaren symbolisk vid varje sammanslagning
// (2,4 gånger minnet), och ett assume efter kontrollen kostade 1,7 gånger
// (ESBMC lägger det i vakten för allt som följer); utan assume samma som före.
// Räknaren gör gränsen till en vanlig kontroll som varje bevisare ser: en
// analysator som inte visar terminering (Frama-C Eva) får därmed med SLV-16.
// Porks egna loopar (testramen, jämförelser, fill) har ingen räknare:
// gränsen står i villkoret och indexet rörs inte. När antalet varv är känt
// får Frama-C en anvisning att rulla ut loopen (`loop unroll`). Den påverkar
// bara Evas precision och tid, inte vad som kontrolleras (räknaren gör
// det), och syns inte för cbmc/ESBMC. Bara under --unwind: annars är
// loopen ett fynd ändå.
std::string Translator::unrollHint(std::uint64_t trips) const {
  if (trips == 0 || trips >= options_.unwind) return std::string();
  return "#ifdef __FRAMAC__\n/*@ loop unroll " + std::to_string(trips) + "; */\n#endif\n";
}

// for (v = C1; v < C2 / v <= C2; ++v / v++) med heltalskonstanter: antalet
// varv om kroppen inte skriver v. Används bara för unrollHint, så en kropp
// som skriver v gör bara anvisningen fel, inte beviset.
std::optional<std::uint64_t> Translator::constantTrips(const ForStmt& f) const {
  const VarDecl* v = nullptr;
  llvm::APSInt from;
  if (const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit()); ds != nullptr && ds->isSingleDecl()) {
    v = dyn_cast<VarDecl>(ds->getSingleDecl());
    if (v == nullptr || v->getInit() == nullptr) return std::nullopt;
    auto c = v->getInit()->getIntegerConstantExpr(ctx_);
    if (!c) return std::nullopt;
    from = *c;
  } else {
    return std::nullopt;
  }
  const auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond() != nullptr ? f.getCond()->IgnoreParenImpCasts() : nullptr);
  if (cond == nullptr || (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE)) return std::nullopt;
  const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
  if (lhs == nullptr || lhs->getDecl() != v) return std::nullopt;
  auto to = cond->getRHS()->getIntegerConstantExpr(ctx_);
  if (!to) return std::nullopt;
  const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc());
  if (inc == nullptr || !inc->isIncrementOp()) return std::nullopt;
  const auto* iv = dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParenImpCasts());
  if (iv == nullptr || iv->getDecl() != v) return std::nullopt;
  if (from.getBitWidth() > 64 || to->getBitWidth() > 64) return std::nullopt;
  Int128 a = from.isSigned() ? Int128(from.getExtValue()) : Int128(from.getZExtValue());
  Int128 b = to->isSigned() ? Int128(to->getExtValue()) : Int128(to->getZExtValue());
  Int128 n = b - a + (cond->getOpcode() == BO_LE ? 1 : 0);
  if (n <= 0 || n > 1'000'000) return std::nullopt;
  return static_cast<std::uint64_t>(n);
}

// SLV-81: `for (I i = c0; i < c1; ++i)` (also i++, <=, !=) with integer
// constants, c1 also `a.size()` of a std::array (translated exactly, N from
// the type), where the body only reads i (no write, no address, no
// reference). The count is K = c1 - c0 (+ 1 for <=). When `i < c1` is one
// conjunct of an && chain (`i < 10000 && i < stop`), K is an upper bound
// (*atMost becomes true) and the other conjuncts may only read i. A wrong K
// gives a needless finding, never a proof: the counter stays.
std::optional<std::uint64_t> Translator::fixedTrips(const ForStmt& f, bool* atMost) const {
  if (atMost != nullptr) *atMost = false;
  const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
  if (ds == nullptr || !ds->isSingleDecl()) return std::nullopt;
  const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl());
  if (v == nullptr || v->getInit() == nullptr || !v->getType()->isIntegerType() || v->getType().isVolatileQualified())
    return std::nullopt;
  auto from = v->getInit()->getIntegerConstantExpr(ctx_);
  if (!from) return std::nullopt;
  const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc());
  if (inc == nullptr || !inc->isIncrementOp()) return std::nullopt;
  const auto* iv = dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParenImpCasts());
  if (iv == nullptr || iv->getDecl() != v) return std::nullopt;
  if (!onlyRead(*v, f.getBody())) return std::nullopt;
  // Keep entry hints separate. A constant conjunct still bounds the loop
  // even when a value has changed since its precondition was checked.
  std::optional<std::uint64_t> hint;
  // The count that one comparison `v < c1` (or <=, !=) gives.
  auto count = [&](const Expr* e) -> std::optional<std::uint64_t> {
    const auto* cond = dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts());
    if (cond == nullptr || (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE && cond->getOpcode() != BO_NE))
      return std::nullopt;
    const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
    if (lhs == nullptr || lhs->getDecl() != v) return std::nullopt;
    std::optional<llvm::APSInt> to = constantBound(cond->getRHS()->IgnoreParenImpCasts());
    if (!to) {
      if (!from->isZero() || cond->getOpcode() == BO_NE) return std::nullopt;
      auto limit = entryLimit(fd_, cond->getRHS());
      if (!limit) return std::nullopt;
      const auto n = *limit + (cond->getOpcode() == BO_LE ? 1 : 0);
      if (!hint || n < *hint) hint = n;
      return std::nullopt;
    }
    if (from->getBitWidth() > 64 || to->getBitWidth() > 64) return std::nullopt;
    Int128 a = from->isSigned() ? Int128(from->getExtValue()) : Int128(from->getZExtValue());
    Int128 b = to->isSigned() ? Int128(to->getExtValue()) : Int128(to->getZExtValue());
    Int128 n = b - a + (cond->getOpcode() == BO_LE ? 1 : 0);
    if (n <= 0 || n > 1'000'000'000) return std::nullopt;
    return static_cast<std::uint64_t>(n);
  };
  if (f.getCond() == nullptr) return std::nullopt;
  // `a && b && ...`: the smallest count among the conjuncts that have one;
  // every conjunct only reads v.
  std::vector<const Expr*> parts{f.getCond()};
  std::optional<std::uint64_t> best;
  while (!parts.empty()) {
    const Expr* e = parts.back()->IgnoreParenImpCasts();
    parts.pop_back();
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_LAnd) {
      parts.push_back(b->getLHS());
      parts.push_back(b->getRHS());
      continue;
    }
    if (!onlyRead(*v, e)) return std::nullopt;
    if (std::optional<std::uint64_t> n = count(e); n && (!best || *n < *best)) best = n;
  }
  if (atMost && (best || hint)) {
    const auto* op = dyn_cast<BinaryOperator>(f.getCond()->IgnoreParenImpCasts());
    *atMost = !best || (op && op->getOpcode() == BO_LAnd);
  }
  return best ? best : hint;
}

// Without implicit nodes, temporaries, copies and conversions between spans.
const Expr* Translator::stripped(const Expr* e) const {
  for (;;) {
    e = e->IgnoreImplicit()->IgnoreParens();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) {
      e = m->getSubExpr();
    } else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) {
      e = b->getSubExpr();
    } else if (const auto* c = dyn_cast<CXXConstructExpr>(e);
               c != nullptr && c->getNumArgs() == 1 && !isa<CXXTemporaryObjectExpr>(c) &&
               ((c->getConstructor()->isCopyOrMoveConstructor() && !c->getConstructor()->isUserProvided()) ||
                (silverSpanSpec(c->getType()) != nullptr && silverSpanSpec(c->getArg(0)->getType()) != nullptr))) {
      e = c->getArg(0);
    } else {
      return e;
    }
  }
}

const DeclRefExpr* Translator::refTo(const Expr* e, const ValueDecl* v) const {
  const auto* d = dyn_cast<DeclRefExpr>(stripped(e));
  return d != nullptr && d->getDecl() == v ? d : nullptr;
}

// PORK_POST among the leading statements of the body.
bool Translator::hasPost(const FunctionDecl& fn) const {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
  if (body == nullptr) return false;
  for (const Stmt* s : body->body()) {
    if (postCondition(s) != nullptr) return true;
    if (preCondition(s) == nullptr && !assertMacro(s, sm_, ctx_.getLangOpts()) &&
        !disabledAssert(s, sm_, ctx_.getLangOpts()) && unchangedValue(s) == nullptr && flowRequirement(s) == nullptr)
      return false;
  }
  return false;
}

}  // namespace pork::ctranslate
