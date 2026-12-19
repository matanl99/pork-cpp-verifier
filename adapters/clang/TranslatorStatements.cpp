// The translation to C: statements, try, loop trips, induction.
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
  return ch.getKind() == TemplateArgument::Type && ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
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
  return ch.getKind() == TemplateArgument::Type && ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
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
  if (m != "close" && m != "flush" && m != "put" && m != "str") return std::nullopt;
  const Expr* object = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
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
    struct Leave {
      std::vector<std::vector<std::string>>& s;
      ~Leave() { s.pop_back(); }
    } leave{scopes_};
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
    return fail("return of a local whose type has a user-provided move constructor (elision is optional)");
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
      // SLV-74: en lokal med egen destruktor förstörs vid blockets slut.
      if (!vd->getType()->isReferenceType() && destroys(vd->getType())) {
        std::string n = varName(*vd);
        const CXXDestructorDecl* dd = directDestructor(vd->getType());
        const auto* uspec = uniqueSpec(vd->getType());
        if (dd == nullptr && uspec == nullptr)
          return fail("local '" + n + "' whose destruction runs a user-provided destructor of a member or base (not translated yet)");
        if (vd->isStaticLocal() || scopes_.empty() || s != directChild_)
          return fail("local '" + n + "' with a user-provided destructor outside a block (not translated yet)");
        if (dd != nullptr) {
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
    if (!unrolling_)
      if (std::optional<Induction> ind = induction(*w)) {  // SLV-125
        TRY(proof, inductionLoop(*ind, at));
        return orUnrolled(proof, *w);
      }
    TRY(c, loopCondition(w->getCond()));
    TRY(b, branch(w->getBody()));
    LoopCounter n = loopCounter(at, false, std::nullopt, {}, iteratorCondition(w->getCond()));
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
    if (!unrolling_) {
      if (std::optional<Induction> ind = induction(*f)) {  // SLV-125
        TRY(proof, inductionLoop(*ind, at));
        return orUnrolled(proof, *f);
      }
      if (std::optional<SearchFor> sf = searchFor(*f)) {  // SLV-127
        TRY(proof, searchLoop(*f, *sf, at));
        return orUnrolled(proof, *f, true);
      }
      wholeSpanNote(*f);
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
    std::optional<std::uint64_t> trips = fixedTrips(*f);
    LoopCounter n = loopCounter(at, false, trips, f->getBeginLoc(), f->getCond() != nullptr && iteratorCondition(f->getCond()));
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
  if (const auto* rf = dyn_cast<CXXForRangeStmt>(s)) return rangeFor(*rf, at);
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
  Int128 a = from.isSigned() ? Int128(from.getExtValue()) : Int128(from.getZExtValue());
  Int128 b = to->isSigned() ? Int128(to->getExtValue()) : Int128(to->getZExtValue());
  Int128 n = b - a + (cond->getOpcode() == BO_LE ? 1 : 0);
  if (n <= 0 || n > 1'000'000) return std::nullopt;
  return static_cast<std::uint64_t>(n);
}

// SLV-81: `for (I i = c0; i < c1; ++i)` (också i++, <=, !=) med
// heltalskonstanter, där c1 också får vara `a.size()` av en std::array
// (översatt exakt, N ur typen), och kroppen bara läser i (ingen
// skrivning, ingen adress, ingen referens). Antalet varv K = c1 - c0
// (+ 1 för <=). Ett fel här ger ett onödigt fynd, aldrig ett bevis:
// räknaren står kvar.
std::optional<std::uint64_t> Translator::fixedTrips(const ForStmt& f) const {
  const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
  if (ds == nullptr || !ds->isSingleDecl()) return std::nullopt;
  const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl());
  if (v == nullptr || v->getInit() == nullptr || !v->getType()->isIntegerType() || v->getType().isVolatileQualified())
    return std::nullopt;
  auto from = v->getInit()->getIntegerConstantExpr(ctx_);
  if (!from) return std::nullopt;
  const auto* cond =
      dyn_cast_or_null<BinaryOperator>(f.getCond() != nullptr ? f.getCond()->IgnoreParenImpCasts() : nullptr);
  if (cond == nullptr || (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE && cond->getOpcode() != BO_NE))
    return std::nullopt;
  const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
  if (lhs == nullptr || lhs->getDecl() != v) return std::nullopt;
  std::optional<llvm::APSInt> to = constantBound(cond->getRHS()->IgnoreParenImpCasts());
  if (!to) return std::nullopt;
  const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc());
  if (inc == nullptr || !inc->isIncrementOp()) return std::nullopt;
  const auto* iv = dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParenImpCasts());
  if (iv == nullptr || iv->getDecl() != v) return std::nullopt;
  Int128 a = from->isSigned() ? Int128(from->getExtValue()) : Int128(from->getZExtValue());
  Int128 b = to->isSigned() ? Int128(to->getExtValue()) : Int128(to->getZExtValue());
  Int128 n = b - a + (cond->getOpcode() == BO_LE ? 1 : 0);
  if (n <= 0 || n > 1'000'000'000) return std::nullopt;
  if (!onlyRead(*v, f.getBody())) return std::nullopt;
  return static_cast<std::uint64_t>(n);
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
               (c->getConstructor()->isCopyOrMoveConstructor() ||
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

// The part `data.subspan(k).first<M>()` or `data.subspan(k, M)`: data in it.
const DeclRefExpr* Translator::inductionPart(const Expr* e, const VarDecl& k, uint64_t m) const {
  auto args = [](const CXXMemberCallExpr& c) {
    std::vector<const Expr*> out;
    for (const Expr* a : c.arguments())
      if (!isa<CXXDefaultArgExpr>(a)) out.push_back(a);
    return out;
  };
  auto named = [](const CXXMemberCallExpr* c, llvm::StringRef n) {
    return c != nullptr && c->getMethodDecl() != nullptr && c->getMethodDecl()->getDeclName().isIdentifier() &&
           c->getMethodDecl()->getName() == n && silverSpanSpec(c->getObjectType()) != nullptr;
  };
  auto isM = [&](const Expr* a) {
    auto v = a->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    return v && !v->isNegative() && v->getZExtValue() == m;
  };
  const auto* call = dyn_cast<CXXMemberCallExpr>(stripped(e));
  const CXXMemberCallExpr* sub = nullptr;
  if (named(call, "first") && args(*call).empty()) {
    const TemplateArgumentList* ta = call->getMethodDecl()->getTemplateSpecializationArgs();
    if (ta == nullptr || ta->size() != 1 || ta->get(0).getKind() != TemplateArgument::Integral ||
        ta->get(0).getAsIntegral().getZExtValue() != m)
      return nullptr;
    sub = dyn_cast<CXXMemberCallExpr>(stripped(call->getImplicitObjectArgument()));
    if (!named(sub, "subspan") || args(*sub).size() != 1) return nullptr;
  } else if (named(call, "subspan") && args(*call).size() == 2 && isM(args(*call)[1])) {
    sub = call;
  } else {
    return nullptr;
  }
  if (sub->getMethodDecl()->getTemplateSpecializationArgs() != nullptr || refTo(args(*sub)[0], &k) == nullptr)
    return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(sub->getImplicitObjectArgument()->IgnoreParenImpCasts());
  return d != nullptr && silverSpanParam(d) != nullptr ? d : nullptr;
}

// SLV-125: a part `s.subspan(e).first<M>()` or `s.subspan(e, M)` of a
// std::span parameter s of dynamic extent, at a position e without side
// effects (`w.pos`): s in it. The subspan and first check e and M against
// s's size in the round.
const DeclRefExpr* Translator::positionPart(const Expr* e, const Expr** offset, uint64_t* count) const {
  auto args = [](const CXXMemberCallExpr& c) {
    std::vector<const Expr*> out;
    for (const Expr* a : c.arguments())
      if (!isa<CXXDefaultArgExpr>(a)) out.push_back(a);
    return out;
  };
  auto named = [](const CXXMemberCallExpr* c, llvm::StringRef n) {
    return c != nullptr && c->getMethodDecl() != nullptr && c->getMethodDecl()->getDeclName().isIdentifier() &&
           c->getMethodDecl()->getName() == n && silverSpanSpec(c->getObjectType()) != nullptr;
  };
  const auto* call = dyn_cast<CXXMemberCallExpr>(stripped(e));
  const CXXMemberCallExpr* sub = nullptr;
  uint64_t m = 0;
  if (named(call, "first") && args(*call).empty() && call->getMethodDecl()->getTemplateSpecializationArgs() != nullptr) {
    const TemplateArgumentList* ta = call->getMethodDecl()->getTemplateSpecializationArgs();
    if (ta->size() != 1 || ta->get(0).getKind() != TemplateArgument::Integral) return nullptr;
    m = ta->get(0).getAsIntegral().getZExtValue();
    sub = dyn_cast<CXXMemberCallExpr>(stripped(call->getImplicitObjectArgument()));
    if (!named(sub, "subspan") || args(*sub).size() != 1) return nullptr;
  } else if (named(call, "subspan") && args(*call).size() == 2) {
    auto v = args(*call)[1]->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    if (!v || v->isNegative()) return nullptr;
    m = v->getZExtValue();
    sub = call;
  } else {
    return nullptr;
  }
  if (sub->getMethodDecl()->getTemplateSpecializationArgs() != nullptr || args(*sub)[0]->HasSideEffects(ctx_))
    return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(sub->getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* p = d != nullptr ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
  const auto* spec = p != nullptr ? silverSpanSpec(p->getType().getNonReferenceType()) : nullptr;
  if (p == nullptr || p->getDeclContext() != &fd_ || p->getType()->isReferenceType() || spec == nullptr ||
      spanExtent(*spec))
    return nullptr;
  if (offset != nullptr) *offset = args(*sub)[0];
  if (count != nullptr) *count = m;
  return d;
}

// SLV-125: at a jump, the part of the other span is within it: the round
// before checked it (the invariant's check evaluates the next round's
// arguments), the first round checks it at the call.
Text Translator::otherPartFits(const Induction& ind) {
  if (ind.otherPart == nullptr) return std::string();
  TRY(s, expr(ind.otherPart));
  TRY(off, expr(ind.otherOffset));
  std::string m = std::to_string(ind.otherCount) + "ul";
  return "  __CPROVER_assume((" + off + ") <= (" + s + ").size && " + m + " <= (" + s + ").size - (" + off + "));\n";
}

// A container whose size() a loop may run up to.
bool Translator::sizedContainer(QualType t) const {
  t = t.getNonReferenceType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd != nullptr && (silverSpanSpec(t) != nullptr || viewSpec(t) != nullptr || stdArraySpec(t) != nullptr ||
                           vectorSpec(rd) != nullptr || stringSpec(rd) != nullptr || dequeSpec(rd) != nullptr);
}

// The counter declared with a constant: `std::size_t k = K0;`.
const VarDecl* Translator::counterDecl(const Stmt* s) const {
  const auto* ds = dyn_cast_or_null<DeclStmt>(s);
  if (ds == nullptr || !ds->isSingleDecl()) return nullptr;
  const auto* k = dyn_cast<VarDecl>(ds->getSingleDecl());
  if (k == nullptr || k->getInit() == nullptr || k->getType().isVolatileQualified() ||
      k->getType()->isReferenceType() || !k->getInit()->getIntegerConstantExpr(ctx_))
    return nullptr;
  return k;
}

// The step of the counter: `k += M`, `k = k + M`, `++k` or `k++` (M = 1).
std::optional<std::uint64_t> Translator::counterStep(const Expr* inc, const VarDecl& k) const {
  if (inc == nullptr) return std::nullopt;
  inc = inc->IgnoreParens();
  if (const auto* u = dyn_cast<UnaryOperator>(inc))
    return u->isIncrementOp() && refTo(u->getSubExpr(), &k) != nullptr ? std::optional<std::uint64_t>(1)
                                                                        : std::nullopt;
  const Expr* m = nullptr;
  if (const auto* ca = dyn_cast<CompoundAssignOperator>(inc); ca != nullptr && ca->getOpcode() == BO_AddAssign &&
                                                              refTo(ca->getLHS(), &k) != nullptr) {
    m = ca->getRHS();
  } else if (const auto* a = dyn_cast<BinaryOperator>(inc); a != nullptr && a->getOpcode() == BO_Assign &&
                                                            refTo(a->getLHS(), &k) != nullptr) {
    const auto* sum = dyn_cast<BinaryOperator>(a->getRHS()->IgnoreParenImpCasts());
    if (sum == nullptr || sum->getOpcode() != BO_Add || refTo(sum->getLHS(), &k) == nullptr) return std::nullopt;
    m = sum->getRHS();
  }
  if (m == nullptr) return std::nullopt;
  auto v = m->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
  if (!v || v->isNegative() || v->isZero()) return std::nullopt;
  return v->getZExtValue();
}

std::optional<Translator::Induction> Translator::induction(const ForStmt& f) const {
  const VarDecl* k = counterDecl(f.getInit());
  if (f.getInc() == nullptr) {
    // SLV-125: `for (std::size_t k = E; k-- > 0;)`
    const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
    const auto* d = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (d == nullptr) return std::nullopt;
    Induction ind;
    ind.init = f.getInit();
    ind.round = f.getBody();
    if (!countedDown(ind, *d, f.getCond())) return std::nullopt;
    return ind;
  }
  if (k == nullptr) return std::nullopt;
  Induction ind;
  ind.init = f.getInit();
  ind.round = f.getBody();
  if (!counted(ind, *k, f.getCond(), f.getInc())) return std::nullopt;
  return ind;
}

// SLV-125: `std::size_t k = K0; while (<condition>) { <round> <step of k> }`,
// the declaration right before the loop, the condition and the step as in a
// for loop. k lives on after the loop, with the value it ends with.
// SLV-154: `while (in >> x) <round>` (or std::getline, a chain of
// several targets), the read as SLV-152 translates it, with the round of
// SLV-125. Every target is a local that the round passes to the step by
// value or const&, and the step's precondition reads none of those
// parameters: the invariant, the precondition, then holds whatever the
// next read gives.
std::optional<Translator::Induction> Translator::inputInduction(const WhileStmt& w) const {
  std::optional<InputExpr> in = inputExpr(w.getCond());
  if (!in) return std::nullopt;
  const Expr* top = w.getCond()->IgnoreParenImpCasts();
  if (const auto* ew = dyn_cast<ExprWithCleanups>(top)) top = ew->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(top); oc != nullptr && oc->getOperator() == OO_Exclaim)
    return std::nullopt;
  if (in->stream != "std::cin" && in->stream != "std::istream&" && in->stream != "std::ifstream" &&
      in->stream != "std::istringstream")
    return std::nullopt;
  Induction ind;
  ind.round = w.getBody();
  ind.input = w.getCond();
  if (!inductionRound(ind.round, ind)) return std::nullopt;
  for (const Expr* t : in->targets) {
    const Expr* x = t->IgnoreParenImpCasts();
    const auto* d = dyn_cast<DeclRefExpr>(x);
    if (d != nullptr && isa<FunctionDecl>(d->getDecl())) continue;  // a manipulator
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v == nullptr || !v->hasLocalStorage() || v->getType()->isReferenceType() || v == ind.state) return std::nullopt;
    for (const Expr* wr : ind.written)
      if (refTo(wr, v) != nullptr) return std::nullopt;
    for (unsigned i = 0; i < ind.call->getNumArgs(); ++i)
      if (refTo(ind.call->getArg(i), v) != nullptr && ind.contract->preconditionReads.contains(i)) return std::nullopt;
    ind.inputTargets.push_back(v);
  }
  if (ind.inputTargets.empty()) return std::nullopt;
  return ind;
}

std::optional<Translator::Induction> Translator::induction(const WhileStmt& w) const {
  if (w.getConditionVariable() != nullptr) return std::nullopt;
  if (std::optional<Induction> ind = inputInduction(w)) return ind;
  // SLV-125: `std::size_t k = E; while (k-- > 0) <round>`
  if (const auto* c = dyn_cast_or_null<BinaryOperator>(w.getCond()->IgnoreParenImpCasts());
      c != nullptr && isa<UnaryOperator>(c->getLHS()->IgnoreParenImpCasts()) &&
      cast<UnaryOperator>(c->getLHS()->IgnoreParenImpCasts())->getOpcode() == UO_PostDec) {
    DynTypedNodeList ps = ctx_.getParentMapContext().getParents(w);
    const auto* outer = ps.size() == 1 ? ps[0].get<CompoundStmt>() : nullptr;
    if (outer == nullptr) return std::nullopt;
    const Stmt* before = nullptr;
    for (const Stmt* s : outer->body()) {
      if (s == &w) break;
      before = s;
    }
    const auto* ds = dyn_cast_or_null<DeclStmt>(before);
    const auto* d = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (d == nullptr) return std::nullopt;
    Induction ind;
    ind.round = w.getBody();
    if (const auto* body = dyn_cast<CompoundStmt>(ind.round); body != nullptr && body->size() == 1)
      ind.round = body->body_front();
    if (!countedDown(ind, *d, w.getCond())) return std::nullopt;
    return ind;
  }
  const auto* body = dyn_cast<CompoundStmt>(w.getBody());
  if (body == nullptr || body->size() != 2) return std::nullopt;
  DynTypedNodeList ps = ctx_.getParentMapContext().getParents(w);
  const auto* outer = ps.size() == 1 ? ps[0].get<CompoundStmt>() : nullptr;
  if (outer == nullptr) return std::nullopt;
  const Stmt* before = nullptr;
  for (const Stmt* c : outer->body()) {
    if (c == &w) break;
    before = c;
  }
  const VarDecl* k = counterDecl(before);
  if (k == nullptr) return std::nullopt;
  const auto* inc = dyn_cast<Expr>(body->body_back());
  Induction ind;
  ind.round = body->body_front();
  ind.incStmt = body->body_back();
  if (inc == nullptr || !counted(ind, *k, w.getCond(), inc)) return std::nullopt;
  return ind;
}

// SLV-125: a loop down, `k-- > 0` (or `k-- != 0`) with k a std::size_t
// declared with E: the rounds run with k = E - 1, ..., 0. E is read once,
// before the first round, so the round may change what it was read from;
// the invariant (step's precondition) carries what a round needs.
bool Translator::countedDown(Induction& ind, const VarDecl& k, const Expr* condition) const {
  if (k.getInit() == nullptr || k.getType().isVolatileQualified() || k.getType()->isReferenceType() ||
      !ctx_.hasSameUnqualifiedType(k.getType(), ctx_.getSizeType()) || !k.hasLocalStorage())
    return false;
  const auto* cond = dyn_cast_or_null<BinaryOperator>(condition ? condition->IgnoreParenImpCasts() : nullptr);
  if (cond == nullptr || (cond->getOpcode() != BO_GT && cond->getOpcode() != BO_NE)) return false;
  const auto* dec = dyn_cast<UnaryOperator>(cond->getLHS()->IgnoreParenImpCasts());
  auto zero = cond->getRHS()->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
  if (dec == nullptr || dec->getOpcode() != UO_PostDec || refTo(dec->getSubExpr(), &k) == nullptr || !zero ||
      !zero->isZero())
    return false;
  // E: a bound of the forms of a fixed bound (no call with effects); that
  // the round writes its variables does not matter, it is read once.
  Induction probe;
  if (!fixedBound(k.getInit(), k, probe)) return false;
  ind.counter = &k;
  ind.cond = condition;
  ind.inc = nullptr;
  ind.bound = k.getInit();
  ind.width = 1;
  ind.backward = true;
  return inductionRound(ind.round, ind) && ind.partData == nullptr;
}

// The condition, the step of k and the round of a counted loop.
bool Translator::counted(Induction& ind, const VarDecl& kd, const Expr* condition, const Expr* increment) const {
  const VarDecl* k = &kd;
  ind.counter = k;
  ind.cond = condition;
  ind.inc = increment;
  // k + C <= E or k < E: E data.size() with k of the type of size(), or
  // a fixed bound with k a std::size_t.
  const auto* cond = dyn_cast_or_null<BinaryOperator>(condition ? condition->IgnoreParenImpCasts() : nullptr);
  if (cond == nullptr) return false;
  if (cond->getOpcode() == BO_LE) {
    const auto* sum = dyn_cast<BinaryOperator>(cond->getLHS()->IgnoreParenImpCasts());
    if (sum == nullptr || sum->getOpcode() != BO_Add || refTo(sum->getLHS(), k) == nullptr) return false;
    auto m = sum->getRHS()->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    if (!m || m->isNegative() || m->isZero()) return false;
    ind.margin = m->getZExtValue();
    ind.fits = true;
  } else if (cond->getOpcode() != BO_LT || refTo(cond->getLHS(), k) == nullptr) {
    return false;
  }
  ind.size = dyn_cast<CXXMemberCallExpr>(cond->getRHS()->IgnoreParenImpCasts());
  const auto* dataRef = ind.size != nullptr && ind.size->getNumArgs() == 0 && ind.size->getMethodDecl() != nullptr &&
                                memberName(*ind.size->getMethodDecl()) == "size" &&
                                sizedContainer(ind.size->getObjectType())
                            ? dyn_cast<DeclRefExpr>(ind.size->getImplicitObjectArgument()->IgnoreParenImpCasts())
                            : nullptr;
  ind.data = dataRef != nullptr ? dyn_cast<VarDecl>(dataRef->getDecl()) : nullptr;
  if (ind.data != nullptr && ind.data->hasLocalStorage() && ctx_.hasSameUnqualifiedType(k->getType(), ind.size->getType())) {
    ind.bound = ind.size;
  } else {
    // A fixed bound: the round cannot change it (checked with the round).
    ind.size = nullptr;
    ind.data = nullptr;
    if (!ctx_.hasSameUnqualifiedType(k->getType(), ctx_.getSizeType()) ||
        !ctx_.hasSameUnqualifiedType(cond->getRHS()->getType(), ctx_.getSizeType()) ||
        !fixedBound(cond->getRHS(), *k, ind))
      return false;
    ind.bound = cond->getRHS();
  }
  std::optional<std::uint64_t> step = counterStep(increment, *k);
  if (!step) return false;
  ind.width = *step;
  if (!inductionRound(ind.round, ind)) return false;
  // a part of data follows k + M <= size() with M the step
  if (ind.partData != nullptr && ind.margin != ind.width) return false;
  for (const Expr* w : ind.written) {
    std::optional<PathKey> wk = fieldPath(w);
    if (!wk) return false;
    for (const VarDecl* v : ind.boundVars)
      if (wk->overlaps(PathKey{v, {}})) return false;
    for (const PathKey& b : ind.boundPaths)
      if (wk->overlaps(b)) return false;
  }
  for (const VarDecl* v : ind.boundVars)
    if (v == ind.state) return false;
  // a non-const method step writes all of *this, a bound in it too
  for (const PathKey& b : ind.boundPaths)
    if (ind.selfWritten && b.root == nullptr) return false;
  for (const PathKey& b : ind.boundPaths)
    if (ind.state != nullptr && b.overlaps(PathKey{ind.state, {}})) return false;
  return true;
}

bool Translator::PathKey::overlaps(const PathKey& o) const {
  if (root != o.root) return false;
  std::size_t n = std::min(fields.size(), o.fields.size());
  return std::equal(fields.begin(), fields.begin() + static_cast<std::ptrdiff_t>(n), o.fields.begin());
}

// A variable of the function (a local or a parameter), or a chain of fields
// of one (`h.data`) or of *this (`pixels_`, `this->pixels_`). Not through a
// reference field, a pointer or a mutable field.
std::optional<Translator::PathKey> Translator::fieldPath(const Expr* e) const {
  PathKey key;
  e = e->IgnoreParenImpCasts();
  while (const auto* m = dyn_cast<MemberExpr>(e)) {
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (f == nullptr || f->getType()->isReferenceType() || f->isMutable()) return std::nullopt;
    key.fields.insert(key.fields.begin(), f);
    const Expr* base = m->getBase()->IgnoreParenImpCasts();
    if (m->isArrow()) {
      if (!isa<CXXThisExpr>(base)) return std::nullopt;
      return key;
    }
    e = base;
  }
  const auto* d = dyn_cast<DeclRefExpr>(e);
  const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (v == nullptr || !v->hasLocalStorage()) return std::nullopt;
  key.root = v;
  return key;
}

// SLV-125: a bound the round leaves alone: an integer constant, a variable
// of integer type (a local or a parameter, not a reference), x.size() of a
// sized container that is such a variable, and + - * / of these. Not
// std::size(a): its contract gives a new value at every call, so the bound
// would not stay the same from one round to the next.
// The variables go to vars; the caller checks that the round writes none.
bool Translator::fixedBound(const Expr* e, const VarDecl& k, Induction& ind) const {
  std::set<const VarDecl*>& vars = ind.boundVars;
  e = e->IgnoreParenImpCasts();
  if (e->isIntegerConstantExpr(ctx_)) return true;
  auto local = [&](const Expr* x) -> const VarDecl* {
    const auto* d = dyn_cast<DeclRefExpr>(x->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v == nullptr || v == &k || !v->hasLocalStorage() || v->getType().isVolatileQualified()) return nullptr;
    return v;
  };
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    BinaryOperatorKind op = b->getOpcode();
    return (op == BO_Add || op == BO_Sub || op == BO_Mul || op == BO_Div) && fixedBound(b->getLHS(), k, ind) &&
           fixedBound(b->getRHS(), k, ind);
  }
  if (const auto* m = dyn_cast<CXXMemberCallExpr>(e)) {
    if (m->getNumArgs() != 0 || m->getMethodDecl() == nullptr || memberName(*m->getMethodDecl()) != "size" ||
        !sizedContainer(m->getObjectType()))
      return false;
    // a field path (`pixels_.size()`, `h.data.size()`): a std::array's size
    // is its type's; another container's may change when the round writes it
    if (const auto* me = dyn_cast<MemberExpr>(m->getImplicitObjectArgument()->IgnoreParenImpCasts())) {
      std::optional<PathKey> p = fieldPath(me);
      if (!p) return false;
      if (stdArraySpec(m->getObjectType()) == nullptr) ind.boundPaths.push_back(*p);
      return true;
    }
    const VarDecl* v = local(m->getImplicitObjectArgument());
    if (v == nullptr) return false;
    vars.insert(v);
    return true;
  }
  const VarDecl* v = local(e);
  if (v == nullptr || v->getType()->isReferenceType() || !v->getType()->isIntegerType()) return false;
  vars.insert(v);
  return true;
}

// SLV-125: `for (T x : data) <round>` or `for (const T& x : data) <round>`
// over a local variable or parameter: a sequence, span, view or owned
// array. The round passes x to step as a value; there is no counter, so
// step's precondition shall leave the state alone.
std::optional<Translator::Induction> Translator::induction(const CXXForRangeStmt& rf) const {
  Induction ind;
  const VarDecl* x = rf.getLoopVariable();
  if (x == nullptr || x->getType().isVolatileQualified() ||
      (x->getType()->isReferenceType() && !x->getType().getNonReferenceType().isConstQualified()))
    return std::nullopt;
  ind.element = x;
  const Expr* range = rf.getRangeInit()->IgnoreParenImpCasts();
  const auto* dataRef = dyn_cast<DeclRefExpr>(range);
  ind.data = dataRef != nullptr ? dyn_cast<VarDecl>(dataRef->getDecl()) : nullptr;
  // or a field path (`bytes_`, `h.data`): the round may not write it
  std::optional<PathKey> path = isa<MemberExpr>(range) ? fieldPath(range) : std::nullopt;
  if (path) ind.boundPaths.push_back(*path);
  else if (ind.data == nullptr || !ind.data->hasLocalStorage()) return std::nullopt;
  QualType t = range->getType().getNonReferenceType();
  if (ownedArray(t) == nullptr && sequenceSpec(t) == nullptr && silverSpanSpec(t) == nullptr && viewSpec(t) == nullptr)
    return std::nullopt;
  if (!inductionRound(rf.getBody(), ind)) return std::nullopt;
  for (const Expr* w : ind.written) {
    std::optional<PathKey> wk = fieldPath(w);
    if (!wk) return std::nullopt;
    for (const PathKey& b : ind.boundPaths)
      if (wk->overlaps(b)) return std::nullopt;
  }
  for (const PathKey& b : ind.boundPaths)
    if ((ind.selfWritten && b.root == nullptr) || (ind.state != nullptr && b.overlaps(PathKey{ind.state, {}})))
      return std::nullopt;
  return ind;
}

// The round of an induction loop: one call of step, its result assigned to
// the state or tested to leave the loop.
bool Translator::inductionRound(const Stmt* body, Induction& ind) const {
  const VarDecl* k = ind.counter;
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(body)) body = cs->size() == 1 ? cs->body_front() : nullptr;
  if (body == nullptr) return false;
  const Expr* round = nullptr;
  if (const auto* is = dyn_cast<IfStmt>(body)) {
    // if (!step(...)) return e;  or break
    if (is->getElse() != nullptr || is->getInit() != nullptr || is->getConditionVariable() != nullptr ||
        is->isConstexpr() || is->isConsteval())
      return false;
    const Stmt* then = is->getThen();
    if (const auto* cs = dyn_cast<CompoundStmt>(then)) then = cs->size() == 1 ? cs->body_front() : nullptr;
    if (!isa_and_nonnull<ReturnStmt, BreakStmt>(then)) return false;
    const Expr* c = is->getCond()->IgnoreParenImpCasts();
    if (const auto* u = dyn_cast<UnaryOperator>(c); u != nullptr && u->getOpcode() == UO_LNot)
      c = u->getSubExpr()->IgnoreParenImpCasts();
    round = c;
  } else if (const auto* e = dyn_cast<Expr>(body)) {
    round = e->IgnoreImplicit()->IgnoreParens();
  } else {
    return false;
  }
  const Expr *lhs = nullptr, *rhs = round;
  if (const auto* bo = dyn_cast<BinaryOperator>(round); bo != nullptr && bo->getOpcode() == BO_Assign) {
    lhs = bo->getLHS();
    rhs = bo->getRHS();
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(round);
             oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
    lhs = oc->getArg(0);
    rhs = oc->getArg(1);
  }
  if (lhs != nullptr) {
    if (isa<IfStmt>(body)) return false;
    const auto* sd = dyn_cast<DeclRefExpr>(lhs->IgnoreParenImpCasts());
    ind.state = sd != nullptr ? dyn_cast<VarDecl>(sd->getDecl()) : nullptr;
    if (ind.state == nullptr || !ind.state->hasLocalStorage() || ind.state->getType()->isReferenceType() ||
        ind.state == k || ind.state == ind.data || ind.state == ind.element)
      return false;
    ind.stateRef = sd;
  }
  ind.call = dyn_cast<CallExpr>(stripped(rhs));
  if (ind.call == nullptr || isa<CXXOperatorCallExpr>(ind.call)) return false;
  // A method of this class called on *this (`halve_at(k)`), from a method:
  // the round reads *this, and writes it unless the step is const.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(ind.call)) {
    const auto* self = dyn_cast<CXXMethodDecl>(&fd_);
    const CXXMethodDecl* m = mc->getMethodDecl();
    if (self == nullptr || !objectMember(self) || m == nullptr || !objectMember(m) || m->isVirtual() ||
        isa<CXXConstructorDecl, CXXDestructorDecl, CXXConversionDecl>(m) || m->getParent() != self->getParent() ||
        !isa<CXXThisExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
      return false;
    ind.selfStep = true;
    ind.selfWritten = !m->isConst();
  }
  ind.step = ind.call->getDirectCallee();
  if (ind.step == nullptr || (isa<CXXMethodDecl>(ind.step) && !ind.selfStep) || ind.step->isVariadic() ||
      isTrustedCallee(*ind.step, sm_) || ind.call->getNumArgs() != ind.step->getNumParams() ||
      (ind.contract = stepContract(*ind.step)) == nullptr ||
      (ind.state != nullptr && !ctx_.hasSameUnqualifiedType(ind.step->getReturnType(), ind.state->getType())))
    return false;
  if (isa<IfStmt>(body) && !ind.step->getReturnType()->isBooleanType()) return false;
  // The arguments. Variables read by value or const& are not written by
  // the round, so none of them may also be passed to a T& parameter.
  unsigned states = 0, counters = 0, parts = 0;
  std::vector<const ParmVarDecl*> stateParams;
  std::set<const ValueDecl*> read, written;
  std::vector<PathKey> writtenPaths, readPaths;
  if (ind.selfWritten) writtenPaths.push_back(PathKey{nullptr, {}});
  else if (ind.selfStep) readPaths.push_back(PathKey{nullptr, {}});
  for (unsigned i = 0; i < ind.call->getNumArgs(); ++i) {
    const ParmVarDecl* param = ind.step->getParamDecl(i);
    QualType pt = param->getType();
    const Expr* a = ind.call->getArg(i);
    if (pt->isPointerType() || pt->isRValueReferenceType()) return false;
    // a std::span<T> argument only as the part of data: the round
    // writes the elements of the part.
    const auto* writablePart = silverSpanSpec(pt.getNonReferenceType());
    if (writablePart != nullptr && !writableSpan(*writablePart)) writablePart = nullptr;
    // a part of another span at a position the round computes
    const Expr* offset = nullptr;
    uint64_t count = 0;
    if (const DeclRefExpr* o = positionPart(a, &offset, &count);
        o != nullptr && k != nullptr && inductionPart(a, *k, ind.width) == nullptr && o->getDecl() != ind.data &&
        silverSpanSpec(pt.getNonReferenceType()) != nullptr) {
      if (ind.otherPart != nullptr) return false;
      ind.otherPart = o;
      ind.otherOffset = offset;
      ind.otherCount = count;
      ind.otherWritten = writablePart != nullptr;
      if (ind.otherWritten) writtenPaths.push_back(PathKey{cast<VarDecl>(o->getDecl()), {}});
      else readPaths.push_back(PathKey{cast<VarDecl>(o->getDecl()), {}});
      continue;
    }
    if (writablePart != nullptr && (k == nullptr || inductionPart(a, *k, ind.width) == nullptr)) {
      // data itself, a std::span<T> passed by value: the round writes its
      // elements; the copy keeps the caller's span, and with it the size
      // the condition reads.
      const auto* d = dyn_cast<DeclRefExpr>(stripped(a));
      if (k == nullptr || pt->isReferenceType() || d == nullptr || d->getDecl() != ind.data ||
          silverSpanSpec(ind.data->getType().getNonReferenceType()) == nullptr || !written.insert(ind.data).second)
        return false;
      ind.dataWritten = true;
      ind.spanWritten = d;
      continue;
    }
    if (pt->isLValueReferenceType() && !pt->getPointeeType().isConstQualified()) {
      // a field path of a variable or of *this (not a whole variable)
      if (const auto* me = dyn_cast<MemberExpr>(a->IgnoreParenImpCasts())) {
        std::optional<PathKey> p = fieldPath(me);
        if (!p || (p->root != nullptr && (p->root == k || p->root == ind.state || p->root == ind.element ||
                                          p->root == ind.data)))
          return false;
        for (const PathKey& w : writtenPaths)
          if (w.overlaps(*p)) return false;
        writtenPaths.push_back(*p);
        ind.written.push_back(me);
        ind.writtenParams.push_back(param);
        stateParams.push_back(param);
        continue;
      }
      const auto* d = dyn_cast<DeclRefExpr>(a->IgnoreParenImpCasts());
      const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
      // data itself only in a counted loop whose step keeps its size: the
      // round writes elements, the condition stays the same. A std::array
      // keeps its size by its type, with no contract.
      const bool data = v != nullptr && v == ind.data;
      const bool sizeKept = data && (stdArraySpec(pt.getNonReferenceType()) != nullptr || ind.contract->keepsSize.contains(i));
      if (v == nullptr || !v->hasLocalStorage() || v == k || (data && (k == nullptr || !sizeKept)) ||
          v == ind.state || v == ind.element || !written.insert(v).second)
        return false;
      if (data) ind.dataWritten = true;
      writtenPaths.push_back(PathKey{v, {}});
      ind.written.push_back(d);
      ind.writtenParams.push_back(param);
      stateParams.push_back(param);
      continue;
    }
    if (ind.state != nullptr && refTo(a, ind.state) != nullptr &&
        ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), ind.state->getType())) {
      stateParams.push_back(param);
      ind.stateParam = param;
      ++states;
    } else if (k != nullptr && refTo(a, k) != nullptr && pt->isIntegerType()) {
      ++counters;
    } else if (const DeclRefExpr* d = k != nullptr ? inductionPart(a, *k, ind.width) : nullptr;
               d != nullptr && ind.fits && d->getDecl() == ind.data && silverSpanSpec(pt.getNonReferenceType()) != nullptr) {
      ind.partData = d;
      ind.partWritten = writablePart != nullptr;
      ++parts;
    } else if (const auto* d = dyn_cast<DeclRefExpr>(stripped(a)); d != nullptr && isa<VarDecl>(d->getDecl())) {
      read.insert(d->getDecl());
      readPaths.push_back(PathKey{cast<VarDecl>(d->getDecl()), {}});
    } else if (const auto* me = dyn_cast<MemberExpr>(stripped(a)); me != nullptr && fieldPath(me)) {
      // a field path read as a value or const&
      readPaths.push_back(*fieldPath(me));
    } else if (const auto* view = dyn_cast<CXXConstructExpr>(stripped(a));
               view != nullptr && ind.element != nullptr && view->getNumArgs() == 1 &&
               silverSpanSpec(view->getType()) != nullptr && refTo(view->getArg(0), ind.element) != nullptr) {
      // the element (an array) as a span: read
    } else if (a->IgnoreParenImpCasts()->isIntegerConstantExpr(ctx_)) {
      // a constant
    } else {
      return false;
    }
  }
  if ((ind.state != nullptr && states != 1) || parts > 1 || counters > 1) return false;
  if (ind.dataWritten && parts > 0) return false;
  for (const ValueDecl* v : read)
    if (written.contains(v) || v == ind.state) return false;
  for (const PathKey& r : readPaths)
    for (const PathKey& w : writtenPaths)
      if (r.overlaps(w)) return false;
  for (const PathKey& r : readPaths)
    if (ind.state != nullptr && r.overlaps(PathKey{ind.state, {}})) return false;
  // Without k the invariant cannot follow the position: a precondition on
  // the state (`st.k <= ...`, a count kept in the state) would not be
  // inductive. Silver then falls back on the loop unrolled, except over a
  // part of a span of any size (sizeOnly), which unrolling cannot cover:
  // there only a precondition that leaves the state alone (xor, a flag)
  // goes by induction.
  if (counters == 0 && parts > 0)
    for (const ParmVarDecl* sp : stateParams)
      if (ind.contract->preconditionReads.contains(sp->getFunctionScopeIndex())) return false;
  return true;
}

// SLV-125: what an induction loop needs of its step, read from the step's
// body: null without PORK_POST. In another unit the same facts come from
// the step's own translation (options_.steps).
std::optional<StepContract> Translator::ownStepContract(const FunctionDecl& fn) const {
  const FunctionDecl* def = nullptr;
  if (!fn.hasBody(def) || def == nullptr || !hasPost(*def)) return std::nullopt;
  const auto* body = dyn_cast_or_null<CompoundStmt>(def->getBody());
  if (body == nullptr) return std::nullopt;
  StepContract out;
  for (unsigned i = 0; i < def->getNumParams(); ++i) {
    if (keepsSize(*def, *def->getParamDecl(i))) out.keepsSize.insert(i);
    if (preconditionUses(*def, *def->getParamDecl(i))) out.preconditionReads.insert(i);
  }
  // `base.f` or `base` with base a reference to v (through PORK_OLD when old).
  auto path = [&](const Expr* e, const ValueDecl* v, bool old) -> std::optional<const FieldDecl*> {
    e = e->IgnoreParenImpCasts();
    if (old) {
      if (const Expr* o = oldValue(e)) return [&]() -> std::optional<const FieldDecl*> {
          const Expr* x = o->IgnoreParenImpCasts();
          if (const auto* m = dyn_cast<MemberExpr>(x); m != nullptr && !m->isArrow() && refTo(m->getBase(), v) != nullptr)
            return dyn_cast<FieldDecl>(m->getMemberDecl());
          if (refTo(x, v) != nullptr) return static_cast<const FieldDecl*>(nullptr);
          return std::nullopt;
        }();
      if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow())
        if (const Expr* o = oldValue(m->getBase()); o != nullptr && refTo(o, v) != nullptr)
          return dyn_cast<FieldDecl>(m->getMemberDecl());
      return std::nullopt;
    }
    if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow() && refTo(m->getBase(), v) != nullptr)
      return dyn_cast<FieldDecl>(m->getMemberDecl());
    if (refTo(e, v) != nullptr) return static_cast<const FieldDecl*>(nullptr);
    return std::nullopt;
  };
  auto integer = [](const FieldDecl* f, QualType whole) {
    QualType t = f != nullptr ? f->getType() : whole;
    return t->isIntegerType() && !t->isBooleanType() && !t->isEnumeralType() && (f == nullptr || !f->isBitField());
  };
  auto add = [&](bool result, unsigned param, const FieldDecl* f, std::int64_t c) {
    std::string field = f != nullptr ? f->getNameAsString() : std::string();
    if (f != nullptr && field.empty()) return;  // an anonymous field has no name to find it by
    for (const StepContract::Counting& k : out.counting)
      if (k.result == result && k.param == param && k.field == field) return;
    out.counting.push_back({result, param, field, c});
  };
  // new == old + C (or C + old, old - C), for one state.
  auto match = [&](const Expr* lhs, const Expr* rhs, const ValueDecl* now, const ValueDecl* before, bool old,
                   bool result, unsigned param, QualType whole) {
    std::optional<const FieldDecl*> f = path(lhs, now, false);
    if (!f || !integer(*f, whole)) return;
    const auto* sum = dyn_cast<BinaryOperator>(rhs->IgnoreParenImpCasts());
    if (sum == nullptr || (sum->getOpcode() != BO_Add && sum->getOpcode() != BO_Sub)) return;
    for (int side = 0; side < (sum->getOpcode() == BO_Add ? 2 : 1); ++side) {
      const Expr* x = side == 0 ? sum->getLHS() : sum->getRHS();
      const Expr* c = side == 0 ? sum->getRHS() : sum->getLHS();
      auto v = c->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
      if (!v || v->isZero() || v->getSignificantBits() > 32) continue;
      std::optional<const FieldDecl*> g = path(x, before, old);
      if (!g || *g != *f) continue;
      std::int64_t n = v->getExtValue();
      add(result, param, *f, sum->getOpcode() == BO_Sub ? -n : n);
      return;
    }
  };
  std::function<void(const Expr*, const LambdaExpr&)> conjuncts = [&](const Expr* e, const LambdaExpr& post) {
    e = e->IgnoreParenImpCasts();
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_LAnd) {
      conjuncts(b->getLHS(), post);
      conjuncts(b->getRHS(), post);
      return;
    }
    const auto* eq = dyn_cast<BinaryOperator>(e);
    if (eq == nullptr || eq->getOpcode() != BO_EQ) return;
    const CXXMethodDecl* call = post.getCallOperator();
    const ParmVarDecl* result = call->getNumParams() == 1 ? call->getParamDecl(0) : nullptr;
    for (int flip = 0; flip < 2; ++flip) {
      const Expr* l = flip == 0 ? eq->getLHS() : eq->getRHS();
      const Expr* r = flip == 0 ? eq->getRHS() : eq->getLHS();
      for (unsigned i = 0; i < def->getNumParams(); ++i) {
        const ParmVarDecl* p = def->getParamDecl(i);
        if (result != nullptr) match(l, r, result, p, false, true, i, result->getType().getNonReferenceType());
        match(l, r, p, p, true, false, i, p->getType().getNonReferenceType());
      }
    }
  };
  for (const Stmt* st : body->body()) {
    const LambdaExpr* post = postCondition(st);
    if (post == nullptr) continue;
    const auto* lb = dyn_cast_or_null<CompoundStmt>(post->getBody());
    const auto* ret = lb != nullptr && lb->size() == 1 ? dyn_cast<ReturnStmt>(lb->body_front()) : nullptr;
    if (ret != nullptr && ret->getRetValue() != nullptr) conjuncts(ret->getRetValue(), *post);
  }
  return out;
}

// The step's contract: from its body in this unit, else from its own unit.
// A step defined elsewhere whose contract is not known yet is wanted: the
// unit is translated again once every unit has given its steps (SLV-125).
const StepContract* Translator::stepContract(const FunctionDecl& fn) const {
  const FunctionDecl* key = fn.getCanonicalDecl();
  auto it = stepContracts_.find(key);
  if (it == stepContracts_.end()) {
    std::optional<StepContract> c;
    if (fn.isDefined()) {
      c = ownStepContract(fn);
    } else if (std::string usr = usrOf(fn); !usr.empty()) {
      if (options_.steps != nullptr)
        if (auto s = options_.steps->find(usr); s != options_.steps->end()) c = s->second;
      if (!c) stepsWanted_.insert(usr);
    }
    it = stepContracts_.emplace(key, std::move(c)).first;
  }
  return it->second ? &*it->second : nullptr;
}

std::vector<Translator::Counting> Translator::countingFields(const Induction& ind) const {
  std::vector<Counting> out;
  if (ind.contract == nullptr) return out;
  // The field by its name in the type of the target (the same class in the
  // step's unit); none found, no counting field.
  auto field = [](QualType t, const std::string& name) -> std::optional<const FieldDecl*> {
    if (name.empty()) return static_cast<const FieldDecl*>(nullptr);
    const RecordDecl* rd = t.getNonReferenceType()->getAsRecordDecl();
    if (rd == nullptr) return std::nullopt;
    for (const FieldDecl* f : rd->fields())
      if (f->getName() == name) return f;
    return std::nullopt;
  };
  auto add = [&](const Expr* target, QualType t, const StepContract::Counting& c) {
    std::optional<const FieldDecl*> f = field(t, c.field);
    if (!f) return;
    for (const Counting& k : out)
      if (k.target == target && k.field == *f) return;
    out.push_back({target, *f, c.step});
  };
  for (const StepContract::Counting& c : ind.contract->counting) {
    if (c.result) {
      if (ind.state != nullptr && ind.stateParam != nullptr && ind.stateParam->getFunctionScopeIndex() == c.param)
        add(ind.stateRef, ind.state->getType(), c);
      continue;
    }
    for (std::size_t j = 0; j < ind.written.size(); ++j)
      if (ind.writtenParams[j]->getFunctionScopeIndex() == c.param)
        add(ind.written[j], ind.written[j]->getType(), c);
  }
  return out;
}

std::expected<Translator::CountingText, std::string> Translator::countingText(const Induction& ind) {
  CountingText out;
  for (const Counting& c : countingFields(ind)) {
    TRY(base, expr(c.target));
    std::string value = c.field != nullptr ? "(" + base + ")." + c.field->getNameAsString() : "(" + base + ")";
    std::string f0 = "pork_f0_" + std::to_string(++loops_);
    out.start += "unsigned long " + f0 + " = (unsigned long)" + value + ";\n";
    // Modulo 2^64: exact for fields up to 32 bits, and the same relation
    // where it is assumed and where it is checked.
    const auto* td = dyn_cast<DeclRefExpr>(c.target->IgnoreParenImpCasts());
    const auto* tm = dyn_cast<MemberExpr>(c.target->IgnoreParenImpCasts());
    out.names.push_back(c.field != nullptr ? c.field->getNameAsString()
                        : td != nullptr  ? td->getDecl()->getNameAsString()
                        : tm != nullptr  ? tm->getMemberDecl()->getNameAsString()
                                         : std::string("state"));
    out.relations.push_back("(unsigned long)" + value + " - " + f0 + " == (unsigned long)(" +
                            std::to_string(c.step) + "ll) * (%R)");
  }
  return out;
}

bool Translator::preconditionUses(const FunctionDecl& fn, const ParmVarDecl& p) const {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
  if (body == nullptr) return true;
  std::function<bool(const Stmt*)> uses = [&](const Stmt* s) {
    if (s == nullptr) return false;
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &p) return true;
    for (const Stmt* c : s->children())
      if (uses(c)) return true;
    return false;
  };
  for (const Stmt* s : body->body()) {
    if (const Expr* c = preCondition(s)) {
      if (uses(c)) return true;
    } else if (auto a = assertMacro(s, sm_, ctx_.getLangOpts())) {
      if (uses(a->condition)) return true;
    } else if (postCondition(s) == nullptr && !disabledAssert(s, sm_, ctx_.getLangOpts()) &&
               unchangedValue(s) == nullptr && flowRequirement(s) == nullptr) {
      break;
    }
  }
  return false;
}

// SLV-125: whether fn's contract keeps p.size(): PORK_UNCHANGED(p.size())
// or a conjunct p.size() == PORK_OLD(p.size()) of PORK_POST. A round may
// then write the container of the loop's condition: its elements change,
// the condition does not, and k still runs up to the same size.
bool Translator::keepsSize(const FunctionDecl& fn, const ParmVarDecl& p) const {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
  if (body == nullptr) return false;
  auto isSize = [&](const Expr* e) {
    const auto* mc = e != nullptr ? dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts()) : nullptr;
    return mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
           memberName(*mc->getMethodDecl()) == "size" && refTo(mc->getImplicitObjectArgument(), &p) != nullptr;
  };
  std::function<bool(const Expr*)> conjunct = [&](const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_LAnd)
      return conjunct(b->getLHS()) || conjunct(b->getRHS());
    const auto* eq = dyn_cast<BinaryOperator>(e);
    if (eq == nullptr || eq->getOpcode() != BO_EQ) return false;
    return (isSize(eq->getLHS()) && isSize(oldValue(eq->getRHS()))) ||
           (isSize(eq->getRHS()) && isSize(oldValue(eq->getLHS())));
  };
  for (const Stmt* s : body->body()) {
    if (const Expr* u = unchangedValue(s)) {
      if (isSize(u)) return true;
    } else if (const LambdaExpr* post = postCondition(s)) {
      const auto* lb = dyn_cast_or_null<CompoundStmt>(post->getBody());
      const auto* ret = lb != nullptr && lb->size() == 1 ? dyn_cast<ReturnStmt>(lb->body_front()) : nullptr;
      if (ret != nullptr && ret->getRetValue() != nullptr && conjunct(ret->getRetValue())) return true;
    } else if (preCondition(s) == nullptr && !assertMacro(s, sm_, ctx_.getLangOpts()) &&
               !disabledAssert(s, sm_, ctx_.getLangOpts()) && flowRequirement(s) == nullptr) {
      break;
    }
  }
  return false;
}

// SLV-125: a span parameter of dynamic extent that the body uses only
// through size() and as the data of induction loops: its elements are never
// read, so its size needs no bound.
bool Translator::sizeOnly(const ParmVarDecl& p) const {
  if (fd_.getBody() == nullptr) return false;
  std::set<const DeclRefExpr*> fine;
  std::vector<const DeclRefExpr*> refs;
  bool loop = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr) return;
    std::optional<Induction> ind;
    if (const auto* f = dyn_cast<ForStmt>(s)) ind = induction(*f);
    if (const auto* w = dyn_cast<WhileStmt>(s)) ind = induction(*w);
    if (ind && ind->data == &p && ind->partData != nullptr) {
      fine.insert(ind->partData);
      loop = true;
    }
    if (ind && ind->otherPart != nullptr && ind->otherPart->getDecl() == &p) {
      fine.insert(ind->otherPart);
      loop = true;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s);
        mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
        memberName(*mc->getMethodDecl()) == "size")
      if (const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
          d != nullptr && d->getDecl() == &p)
        fine.insert(d);
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &p) refs.push_back(d);
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(fd_.getBody());
  if (!loop) return false;
  for (const DeclRefExpr* d : refs)
    if (!fine.contains(d)) return false;
  return true;
}

// SLV-125: the induction loop, and with PORK_UNROLL the loop unrolled as
// without SLV-125. Silver proves the unrolled program when the proof by
// induction fails: induction knows only the last round's postcondition
// after the loop, unrolling within the model's bounds knows more. If the
// loop cannot be translated unrolled, there is only the induction loop.
//
// SLV-127: a search loop (rootOnly) is a model of the loop that is not a
// function of its inputs: two calls may take different rounds. That is
// sound for the proof of the function itself, but a function called in
// another's proof, a type invariant above all (assumed on entry, checked on
// exit), shall give the same result for the same state. So the search loop
// is used only when the function is the root of the proof (PORK_ROOT_<name>,
// defined by Silver); called, the loop is unrolled, and its assumptions
// count (CFunction::searchAssumptions).
Text Translator::orUnrolled(const std::string& proof, const Stmt& loop, bool rootOnly) {
  bool was = unrolling_;
  unrolling_ = true;
  std::set<std::string> before = out_.assumptions;
  Text plain = stmt(&loop);
  unrolling_ = was;
  for (const std::string& a : out_.assumptions)
    if (!before.contains(a)) (rootOnly ? out_.searchAssumptions : out_.unrolledAssumptions).insert(a);
  out_.assumptions = std::move(before);
  if (!plain) return proof;
  out_.unrolled = true;
  if (!rootOnly) out_.unrolledInCallers = true;
  else out_.searchLoops = true;
  // SLV-125: with PORK_CALLEES_UNROLLED only the root keeps its induction loops.
  std::string root = "defined(" + rootMacro(out_.name) + ")";
  std::string use = rootOnly ? "#if !defined(PORK_UNROLL) && " + root + "\n"
                             : "#if !defined(PORK_UNROLL) && (!defined(PORK_CALLEES_UNROLLED) || " + root + ")\n";
  return use + proof + "#else\n" + *plain + "#endif\n";
}

// The state of a round: st and what step writes.
Text Translator::inductionHavoc(const Induction& ind) {
  std::string havoc;
  if (ind.state != nullptr) {
    TRY(st, expr(ind.stateRef));
    TRY(h, havocInto(ind.state->getType(), st, true));
    havoc += h;
  }
  for (const Expr* w : ind.written) {
    TRY(target, expr(w));
    TRY(h, havocInto(w->getType().getNonReferenceType(), target, true));
    havoc += h;
  }
  // a step that is a non-const method: earlier rounds wrote *this
  if (ind.selfWritten) {
    const auto* m = cast<CXXMethodDecl>(&fd_);
    TRY(h, havocInto(ctx_.getCanonicalTagType(m->getParent()), "(*self)", true));
    havoc += h;
  }
  // earlier rounds wrote elements of data, passed whole as a span
  if (ind.spanWritten != nullptr) {
    TRY(target, expr(ind.spanWritten));
    TRY(h, havocSpan(*silverSpanSpec(ind.data->getType().getNonReferenceType()), target));
    havoc += h;
  }
  // earlier rounds wrote parts of data. A span of any size (sizeOnly)
  // needs nothing: the body never reads its elements, they are any values.
  if (ind.partWritten && !sizeOnly(*cast<ParmVarDecl>(ind.data))) {
    TRY(target, expr(ind.partData));
    TRY(h, havocSpan(*silverSpanSpec(ind.data->getType().getNonReferenceType()), target));
    havoc += h;
  }
  // the same for parts of another span at a position the round computes
  if (ind.otherWritten) {
    const auto& p = *cast<ParmVarDecl>(ind.otherPart->getDecl());
    if (!sizeOnly(p)) {
      TRY(target, expr(ind.otherPart));
      TRY(h, havocSpan(*silverSpanSpec(p.getType()), target));
      havoc += h;
    }
  }
  return havoc;
}

// The loop without unrolling it. A round starts either at K0 or, by a
// jump, from any k and state where the condition and the invariant (the
// precondition of step) hold. The round runs through step's contract, which
// checks the invariant at its start (at K0 that is the base case). If the
// loop goes on after it, the invariant shall hold again, and the path ends
// there: every later round is a jump. Otherwise the loop is over with the
// state of the last round. The rounds terminate: k grows by M and stays
// below size().
// HLP-FAST-BREAK-1: a round that is a plain call of step (not `if
// (!step(...)) break;`), where step's first statement after its contract
// is `if (c) return ...;` with c reading the state it is given: once c
// holds, every further round does nothing, but the loop still runs them.
// A note, not a finding: the proof is not concerned, and whether it is
// slow is the program's affair.
void Translator::fastBreakNote(const Induction& ind) {
  const Stmt* round = ind.round;
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(round); cs != nullptr && cs->size() == 1) round = cs->body_front();
  if (round == nullptr || isa<IfStmt>(round) || ind.step == nullptr) return;
  const auto* body = dyn_cast_or_null<CompoundStmt>(ind.step->getBody());
  if (body == nullptr) return;
  const Stmt* first = nullptr;
  for (const Stmt* s : body->body()) {
    if (preCondition(s) != nullptr || postCondition(s) != nullptr || unchangedValue(s) != nullptr ||
        flowRequirement(s) != nullptr || assertMacro(s, sm_, ctx_.getLangOpts()) ||
        disabledAssert(s, sm_, ctx_.getLangOpts()))
      continue;
    first = s;
    break;
  }
  const auto* is = dyn_cast_or_null<IfStmt>(first);
  if (is == nullptr || is->getElse() != nullptr || is->getInit() != nullptr || is->getConditionVariable() != nullptr)
    return;
  const Stmt* then = is->getThen();
  if (const auto* cs = dyn_cast<CompoundStmt>(then)) then = cs->size() == 1 ? cs->body_front() : nullptr;
  if (!isa_and_nonnull<ReturnStmt>(then)) return;
  // the condition reads the state: step's parameter for st, or one for a
  // variable the round writes
  std::set<const ParmVarDecl*> state(ind.writtenParams.begin(), ind.writtenParams.end());
  if (ind.stateParam != nullptr) state.insert(ind.stateParam);
  bool reads = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || reads) return;
    if (const auto* d = dyn_cast<DeclRefExpr>(s))
      if (const auto* p = dyn_cast<ParmVarDecl>(d->getDecl()); p != nullptr && state.contains(p)) reads = true;
    for (const Stmt* k : s->children()) walk(k);
  };
  walk(is->getCond());
  if (!reads) return;
  PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(ind.call->getBeginLoc()));
  if (p.isInvalid()) return;
  std::string step = displayName(*ind.step);
  LineNote n{p.getLine(), p.getColumn(),
             "'" + step + "' does nothing once " + quotedSource(is->getCond()->getSourceRange()) +
                 " holds, but the loop still runs every round; letting it return false then, with 'if (!" +
                 step + "(...)) break;', may be faster [HLP-FAST-BREAK-1]"};
  if (std::ranges::find(out_.notes, n) == out_.notes.end()) out_.notes.push_back(n);
}

// SLV-125: a round whose step gets a std::span<T> that is not the
// container of the condition, or by reference, whole: the loop is unrolled,
// which is easy to miss (it shows only as a bound on its rounds). A note
// says why and what form is taken.
void Translator::wholeSpanNote(const ForStmt& f) {
  const Stmt* body = f.getBody();
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(body)) body = cs->size() == 1 ? cs->body_front() : nullptr;
  const Expr* round = nullptr;
  if (const auto* is = dyn_cast_or_null<IfStmt>(body)) {
    round = is->getCond()->IgnoreParenImpCasts();
    if (const auto* u = dyn_cast<UnaryOperator>(round); u != nullptr && u->getOpcode() == UO_LNot)
      round = u->getSubExpr();
  } else if (const auto* e = dyn_cast_or_null<Expr>(body)) {
    round = e;
    if (const auto* bo = dyn_cast<BinaryOperator>(e->IgnoreImplicit()); bo != nullptr && bo->getOpcode() == BO_Assign)
      round = bo->getRHS();
  }
  const auto* call = round != nullptr ? dyn_cast<CallExpr>(stripped(round)) : nullptr;
  const FunctionDecl* step = call != nullptr ? call->getDirectCallee() : nullptr;
  if (call == nullptr || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call) || step == nullptr ||
      isa<CXXMethodDecl>(step) || !step->isDefined() || isTrustedCallee(*step, sm_) || !hasPost(*step))
    return;
  for (unsigned i = 0; i < call->getNumArgs() && i < step->getNumParams(); ++i) {
    QualType pt = step->getParamDecl(i)->getType();
    const auto* spec = silverSpanSpec(pt.getNonReferenceType());
    if (spec == nullptr || !writableSpan(*spec)) continue;
    const auto* d = dyn_cast<DeclRefExpr>(stripped(call->getArg(i)));
    if (d == nullptr) continue;  // a part, or something else: not this note
    PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(call->getArg(i)->getBeginLoc()));
    if (p.isInvalid()) return;
    std::string name = d->getDecl()->getNameAsString();
    LineNote n{p.getLine(), p.getColumn(),
               "the loop is unrolled, not proved by induction (SLV-125): '" + name +
                   "', a std::span whose elements '" + displayName(*step) +
                   "' may write, is passed whole; pass the container of the loop's condition by value, or a part "
                   "of it ('" + name + ".subspan(k).first<M>()') [HLP-WHOLE-SPAN-1]"};
    if (std::ranges::find(out_.notes, n) == out_.notes.end()) out_.notes.push_back(n);
    return;
  }
}

Text Translator::inductionLoop(const Induction& ind, const std::string& at) {
  if (ind.backward) return inductionDown(ind, at);
  if (ind.input != nullptr) return inductionInput(ind, at);
  fastBreakNote(ind);
  TRY(init, stmt(ind.init));
  TRY(c, expr(ind.cond));
  TRY(incText, expr(ind.inc));
  TRY(b, branch(ind.round));
  std::string inc = (ind.incStmt != nullptr ? reached(ind.incStmt) : std::string()) + incText;
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(kt, cType(ind.counter->getType()));
  TRY(size, expr(ind.bound));
  std::string k = varName(*ind.counter);
  llvm::APSInt k0 = *ind.counter->getInit()->getIntegerConstantExpr(ctx_);
  std::string from = llvm::toString(k0, 10) + "ul", m = std::to_string(ind.width) + "ul";
  TRY(havoc, inductionHavoc(ind));
  auto countingResult = countingText(ind);
  if (!countingResult) return std::unexpected(countingResult.error());
  const CountingText& counting = *countingResult;
  std::string rounds = "((" + k + " - " + from + ") / " + m + ")";
  std::string out = "{\n" + init + counting.start + "do {\n";
  out += "  if (" + nondet("_Bool") + ") {\n";  // a later round
  out += "  " + k + " = " + nondet(kt) + ";\n" + havoc;
  out += "  __CPROVER_assume(" + k + " >= " + from + " && (" + k + " - " + from + ") % " + m + " == 0);\n";
  // In a round k + M <= size() holds without wrapping (the part checks it).
  std::string margin = std::to_string(ind.margin) + "ul";
  if (ind.fits)
    out += "  __CPROVER_assume(" + margin + " <= " + size + " && " + k + " <= " + size + " - " + margin + ");\n";
  out += counting.assume(rounds);
  TRY(fitsOther, otherPartFits(ind));
  out += "  __CPROVER_assume(" + c + ");\n" + fitsOther + "  __CPROVER_assume(" + holds + ");\n  }\n";
  out += at + "if (!(" + c + ")) break;\n";
  // k < size() <= the largest size: k + M does not wrap. Checked anyway;
  // with k + C <= E and C not the step M, k + M + C in the next condition.
  if (!ind.fits)
    out += at + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + m + ", " +
           quoted("loop counter wraps around") + ");\n";
  else if (ind.margin != ind.width)
    out += at + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + std::to_string(ind.width + ind.margin) +
           "ul, " + quoted("loop counter wraps around") + ");\n";
  out += b + "  " + inc + ";\n";
  out += at + "if (" + c + ") {\n" + counting.check(at, rounds) + at + "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n  }\n";
  out += "} while (0);\n}\n";
  return out;
}

// SLV-154: a loop that reads until the input ends. A run either reaches
// the first round from the start, or jumps to a later round: what earlier
// rounds wrote (st, the T& arguments, the targets of the read) has any
// value where the invariant, the step's precondition, holds. The read
// (SLV-152) then gives the targets their values or ends the loop. After
// the round the invariant shall hold for the next round; the precondition
// reads no target, so whatever the next read gives does not change it.
// The path that jumps and then fails to read is every exit after a later
// round.
Text Translator::inductionInput(const Induction& ind, const std::string& at) {
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(havoc, inductionHavoc(ind));
  for (const VarDecl* v : ind.inputTargets) {
    TRY(h, havocInto(v->getType(), varName(*v), true));
    havoc += h;
  }
  TRY(c, expr(ind.input));
  TRY(b, branch(ind.round));
  std::string out = "{\ndo {\n";
  out += "  if (" + nondet("_Bool") + ") {\n" + havoc + "  __CPROVER_assume(" + holds + ");\n  }\n";  // a later round
  out += at + "if (!(" + c + ")) break;\n";
  out += b;
  out += at + "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n";
  out += "} while (0);\n}\n";
  return out;
}

// SLV-125: a loop down by induction. A round starts with k = E - 1 (the
// condition, at the first round) or, by a jump, with any k < E (E read at
// the start) and state where the invariant holds. After a round with k > 0
// the invariant shall hold for k - 1; after the round with k = 0 the loop is
// over, and k has wrapped around to its largest value as in C++.
Text Translator::inductionDown(const Induction& ind, const std::string& at) {
  fastBreakNote(ind);
  std::string init;
  if (ind.init != nullptr) {
    TRY(i, stmt(ind.init));
    init = i;
  }
  TRY(c, expr(ind.cond));
  TRY(b, branch(ind.round));
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(kt, cType(ind.counter->getType()));
  std::string k = varName(*ind.counter);
  std::string e0 = "pork_e0_" + std::to_string(++loops_);
  TRY(havoc, inductionHavoc(ind));
  auto countingResult = countingText(ind);
  if (!countingResult) return std::unexpected(countingResult.error());
  const CountingText& counting = *countingResult;
  std::string rounds = "(" + e0 + " - 1ul - " + k + ")";
  std::string out = "{\n" + init + "unsigned long " + e0 + " = " + k + ";\n" + counting.start + "do {\n";
  out += "  if (" + nondet("_Bool") + ") {\n";  // a later round
  out += "  " + k + " = " + nondet(kt) + ";\n" + havoc;
  out += "  __CPROVER_assume(" + k + " < " + e0 + ");\n";
  out += counting.assume(rounds);
  TRY(fitsOther, otherPartFits(ind));
  out += fitsOther + "  __CPROVER_assume(" + holds + ");\n  } else {\n";
  out += at + "if (!(" + c + ")) break;\n  }\n";
  out += b;
  out += at + "if (" + k + " > 0ul) {\n  " + k + " = " + k + " - 1ul;\n" + counting.check(at, rounds) + at +
         "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n  }\n";
  out += "  " + k + " = " + k + " - 1ul;\n";  // the last k-- of the condition
  out += "} while (0);\n}\n";
  return out;
}

// SLV-125: a range-for by induction, as inductionLoop with the hidden
// index i of the element x. A round starts at i = 0 or, by a jump, at any
// i < n with any state where the invariant holds for x = data[i]. After the
// round the invariant shall hold for the next element.
Text Translator::inductionRange(const CXXForRangeStmt& rf, const Induction& ind, const std::string& at, const std::string& i,
                    const std::string& decl, const std::string& n) {
  fastBreakNote(ind);
  TRY(b, branch(rf.getBody()));
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(havoc, inductionHavoc(ind));
  auto countingResult = countingText(ind);
  if (!countingResult) return std::unexpected(countingResult.error());
  const CountingText& counting = *countingResult;
  std::string jump = i + "__jump";
  std::string out = "{\n" + at + "unsigned long " + i + " = 0;\n_Bool " + jump + " = " + nondet("_Bool") + ";\n" +
                    counting.start;
  out += "do {\n  if (" + jump + ") {\n  " + i + " = " + nondet("unsigned long") + ";\n" + havoc +
         counting.assume(i) + "  __CPROVER_assume(" + i + " < " + n + ");\n  }\n";
  out += at + "if (!(" + i + " < " + n + ")) break;\n";
  out += "{\n" + decl + at + "__CPROVER_assume(!" + jump + " || " + holds + ");\n" + b + "}\n";
  out += "  " + i + " = " + i + " + 1ul;\n";
  out += at + "if (" + i + " < " + n + ") {\n" + counting.check(at, i) + decl + at + "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n  }\n";
  out += "} while (0);\n}\n";
  return out;
}

}  // namespace pork::ctranslate
