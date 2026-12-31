// SLV-176: a local std::istringstream, std::ostringstream or
// std::stringstream whose text the proof follows: its buffer, its read and
// write positions and its state flags, with std's formatted input and
// output of integers, characters and strings ([istream.formatted],
// [ostream.formatted], [stringbuf]). Only when every use of the stream is
// one of the operations below, written directly in the function and outside
// any loop; otherwise SLV-155 applies (nothing in the stream is followed).

#include "Translator.hpp"
#include "StdOutput.hpp"
#include "StringLiteralArg.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

const VarDecl* streamVar(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
}

// A signed integer type that formatted input reads as a number: int, long
// or long long ([istream.formatted.arithmetic]).
bool signedTarget(QualType t) {
  const auto* bt = t->getAs<BuiltinType>();
  return bt != nullptr && (bt->getKind() == BuiltinType::Int || bt->getKind() == BuiltinType::Long ||
                           bt->getKind() == BuiltinType::LongLong);
}

// An integer type that formatted output writes as a number:
// [ostream.inserters.arithmetic] for int, long, long long and their
// unsigned forms.
bool integerValue(QualType t) {
  const auto* bt = t->getAs<BuiltinType>();
  if (bt == nullptr) return false;
  switch (bt->getKind()) {
    case BuiltinType::Int:
    case BuiltinType::Long:
    case BuiltinType::LongLong:
    case BuiltinType::UInt:
    case BuiltinType::ULong:
    case BuiltinType::ULongLong:
      return true;
    default:
      return false;
  }
}

bool plainChar(QualType t) {
  return t->isSpecificBuiltinType(BuiltinType::Char_S) || t->isSpecificBuiltinType(BuiltinType::Char_U);
}

// The value of one step of `s << v` that the model writes: an integer, a
// char, a std::string or an ordinary string literal.
bool writtenValue(const Expr* v) {
  const Expr* x = v->IgnoreParenImpCasts();
  if (const auto* lit = dyn_cast<StringLiteral>(x)) return lit->isOrdinary();
  QualType t = x->getType().getNonReferenceType().getUnqualifiedType();
  if (plainChar(t) || integerValue(t)) return true;
  return stringSpec(v->getType()) != nullptr;
}

}  // namespace

// The std::string type of a string stream: what its str() returns.
QualType Translator::knownStreamString(const VarDecl& vd) {
  const CXXRecordDecl* rd = vd.getType()->getAsCXXRecordDecl();
  if (rd == nullptr) return {};
  for (const NamedDecl* d : rd->lookup(&ctx_.Idents.get("str")))
    if (const auto* md = dyn_cast<CXXMethodDecl>(d); md != nullptr && md->getNumParams() == 0)
      if (stringSpec(md->getReturnType()) != nullptr) return md->getReturnType().getUnqualifiedType();
  return {};
}

// Is vd a stream that SLV-176 follows? Cached per variable.
bool Translator::knownStream(const VarDecl& vd) {
  if (auto it = knownStreams_.find(&vd); it != knownStreams_.end()) return it->second;
  bool& known = knownStreams_[&vd];
  known = false;
  std::string kind = localStreamType(vd.getType());
  if (kind != "std::istringstream" && kind != "std::ostringstream" && kind != "std::stringstream") return false;
  if (!vd.hasLocalStorage() || isa<ParmVarDecl>(vd) || knownStreamString(vd).isNull()) return false;
  // Constructed from nothing, or from a std::string, in the default mode.
  const auto* ce = vd.getInit() != nullptr ? dyn_cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit()) : nullptr;
  if (ce == nullptr) return false;
  unsigned given = 0;
  for (const Expr* a : ce->arguments())
    if (!isa<CXXDefaultArgExpr>(a)) ++given;
  if (given > 1) return false;
  if (given == 1 && (isa<CXXDefaultArgExpr>(ce->getArg(0)) || stringSpec(ce->getArg(0)->getType()) == nullptr))
    return false;
  if (fd_.getBody() == nullptr) return false;
  bool ok = true;
  // Every use of vd, outside loops.
  std::function<void(const Stmt*, bool)> scan = [&](const Stmt* s, bool inLoop) {
    if (s == nullptr || !ok) return;
    if (isa<LambdaExpr>(s)) {
      // a lambda cannot capture a stream (STN-170); its body is no use here
      return;
    }
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &vd) {
      if (inLoop || !knownStreamUse(*dr)) ok = false;
      return;
    }
    bool loop = isa<WhileStmt, DoStmt, ForStmt, CXXForRangeStmt>(s);
    for (const Stmt* c : s->children()) scan(c, inLoop || loop);
  };
  scan(fd_.getBody(), false);
  known = ok;
  return known;
}

// The parent of e, through parentheses and implicit nodes.
const Stmt* Translator::streamUseParent(const Stmt* e, const Stmt** child) {
  const Stmt* at = e;
  for (;;) {
    auto parents = ctx_.getParents(*at);
    if (parents.size() != 1) return nullptr;
    const Stmt* p = parents[0].get<Stmt>();
    if (p == nullptr) return nullptr;
    // the object of a member call: the call, through its MemberExpr
    if (isa<ParenExpr, ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups,
            MemberExpr>(p)) {
      at = p;
      continue;
    }
    if (child != nullptr) *child = at;
    return p;
  }
}

// Does c stand as a whole statement in up: in a block, after a case or
// default label, or as the then or else branch of an if (not its
// condition or init statement)?
bool Translator::statementSlot(const Stmt* up, const Stmt* c) {
  if (up == nullptr || c == nullptr) return false;
  if (isa<CompoundStmt>(up)) return true;
  if (const auto* cs = dyn_cast<CaseStmt>(up)) return cs->getSubStmt() == c;
  if (const auto* ds = dyn_cast<DefaultStmt>(up)) return ds->getSubStmt() == c;
  if (const auto* is = dyn_cast<IfStmt>(up)) return is->getThen() == c || is->getElse() == c;
  return false;
}

// One use of a known stream: the object of a member SLV-176 follows, the
// operand of `!`, the left of a chain of std's << (with written values) or
// of >> (with targets the model reads), or the stream of std::getline.
bool Translator::knownStreamUse(const DeclRefExpr& dr) {
  const Stmt* child = nullptr;
  const Stmt* p = streamUseParent(&dr, &child);
  if (p == nullptr) return false;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(p); mc != nullptr && mc->getImplicitObjectArgument() != nullptr &&
                                                       mc->getMethodDecl() != nullptr &&
                                                       pork::library::systemDeclaration(*mc->getMethodDecl())) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    std::string n = md->getNameAsString();
    unsigned args = mc->getNumArgs();
    if (isa<CXXConversionDecl>(md) || n == "good" || n == "fail" || n == "bad" || n == "eof") return args == 0;
    if (n == "str") return args == 0 || (args == 1 && stringSpec(mc->getArg(0)->getType()) != nullptr);
    if (n == "view" || n == "flush") return args == 0;
    if (n == "clear") return args == 0 || (args == 1 && isa<CXXDefaultArgExpr>(mc->getArg(0)));
    if (n == "put") return args == 1 && plainChar(mc->getArg(0)->getType());
    return false;
  }
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(p);
  if (oc != nullptr && oc->getOperator() == OO_Exclaim && oc->getNumArgs() == 1 && oc->getDirectCallee() != nullptr &&
      pork::library::systemDeclaration(*oc->getDirectCallee()))
    return true;
  if (oc != nullptr && oc->getNumArgs() == 2 && oc->getArg(0)->IgnoreParenImpCasts() == cast<Expr>(child)->IgnoreParenImpCasts() &&
      oc->getDirectCallee() != nullptr && pork::library::systemDeclaration(*oc->getDirectCallee()) &&
      (oc->getOperator() == OO_LessLess || oc->getOperator() == OO_GreaterGreater)) {
    bool out = oc->getOperator() == OO_LessLess;
    const Stmt* top = oc;
    const auto* step = oc;
    for (;;) {
      const Expr* v = step->getArg(1);
      if (out ? !writtenValue(v) : !readTarget(v)) return false;
      const Stmt* c = nullptr;
      const Stmt* up = streamUseParent(step, &c);
      const auto* next = dyn_cast_or_null<CXXOperatorCallExpr>(up);
      if (next != nullptr && next->getOperator() == oc->getOperator() && next->getNumArgs() == 2 &&
          next->getDirectCallee() != nullptr && pork::library::systemDeclaration(*next->getDirectCallee()) &&
          next->getArg(0)->IgnoreParenImpCasts() == cast<Expr>(c)->IgnoreParenImpCasts()) {
        step = next;
        top = next;
        continue;
      }
      // Output only as a whole statement; input also as a condition
      // (inputExpression: the conversion to bool or `!`).
      if (up == nullptr) return false;
      if (out) return statementSlot(up, c);
      (void)top;
      if (statementSlot(up, c)) return true;
      if (const auto* conv = dyn_cast<CXXMemberCallExpr>(up);
          conv != nullptr && isa_and_nonnull<CXXConversionDecl>(conv->getMethodDecl()))
        return true;
      if (const auto* neg = dyn_cast<CXXOperatorCallExpr>(up); neg != nullptr && neg->getOperator() == OO_Exclaim)
        return true;
      return false;
    }
  }
  if (const auto* call = dyn_cast<CallExpr>(p); call != nullptr && !isa<CXXOperatorCallExpr>(call)) {
    const FunctionDecl* fd = call->getDirectCallee();
    if (fd == nullptr || pork::library::projectDeclaration(*fd) || fd->getQualifiedNameAsString() != "std::getline")
      return false;
    if (call->getNumArgs() < 2 || call->getArg(0)->IgnoreParenImpCasts() != cast<Expr>(child)->IgnoreParenImpCasts()) return false;
    if (stringSpec(call->getArg(1)->getType()) == nullptr || !isPath(call->getArg(1)->IgnoreParenImpCasts()))
      return false;
    if (call->getNumArgs() == 3 && !plainChar(call->getArg(2)->getType())) return false;
    const Stmt* c = nullptr;
    const Stmt* up = streamUseParent(call, &c);
    if (up == nullptr) return false;
    if (statementSlot(up, c)) return true;
    if (const auto* conv = dyn_cast<CXXMemberCallExpr>(up);
        conv != nullptr && isa_and_nonnull<CXXConversionDecl>(conv->getMethodDecl()))
      return true;
    if (const auto* neg = dyn_cast<CXXOperatorCallExpr>(up); neg != nullptr && neg->getOperator() == OO_Exclaim)
      return true;
    return false;
  }
  return false;
}

// A target of `s >> x` that the model reads: int, long, long long, char or
// a std::string, as a place (a variable, a field, an element).
bool Translator::readTarget(const Expr* t) {
  QualType tt = t->getType().getNonReferenceType().getUnqualifiedType();
  if (!signedTarget(tt) && !plainChar(tt) && stringSpec(tt) == nullptr) return false;
  return t->isGLValue();
}

// The struct of a known stream and its helpers, once per string type.
Text Translator::knownStreamStruct(const VarDecl& vd) {
  QualType st = knownStreamString(vd);
  TRY(s, cType(st));
  std::string id;
  for (char c : s) id += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
  std::string k = "pork_ks_" + id;
  std::string name = "struct " + k;
  if (!types_.insert(name).second) return name;
  std::string cap = std::to_string(capacity()) + "ul";
  std::string d;
  d += name + " {\n  " + s + " buf;\n  unsigned long g;\n  unsigned long p;\n  _Bool eof;\n  _Bool fail;\n  _Bool bad;\n};\n";
  // [ios.members.state]: good() is no flag set.
  d += "static _Bool " + k + "_good(const " + name + " *s)\n{\n  return !s->eof && !s->fail && !s->bad;\n}\n";
  // [istream.sentry] with the C locale's white space ([category.ctype]).
  d += "static _Bool " + k + "_space(char c)\n{\n  return c == ' ' || c == '\\t' || c == '\\n' || c == '\\v' || "
       "c == '\\f' || c == '\\r';\n}\n";
  d += "static _Bool " + k + "_isentry(" + name + " *s, _Bool skipws)\n{\n  if (!" + k +
       "_good(s)) {\n    s->fail = 1;\n    return 0;\n  }\n  if (skipws) {\n    while (s->g < s->buf.size && s->g < " + cap +
       " && " + k + "_space(s->buf.data[s->g]))\n      s->g = s->g + 1;\n    if (s->g >= s->buf.size) {\n      s->eof = 1;\n"
       "      s->fail = 1;\n      return 0;\n    }\n  }\n  return 1;\n}\n";
  // [istream.formatted.arithmetic], [facet.num.get.virtuals]: an optional
  // sign and decimal digits; none gives 0 and failbit, a value outside
  // [lo, hi] the nearest of them and failbit; the end of the text sets
  // eofbit. A sentry that fails writes nothing.
  d += "static _Bool " + k + "_getint(" + name +
       " *s, long long lo, long long hi, long long *v)\n{\n  if (!" + k +
       "_isentry(s, 1)) return 0;\n  _Bool neg = 0;\n  if (s->buf.data[s->g] == '-' || s->buf.data[s->g] == '+') {\n"
       "    neg = s->buf.data[s->g] == '-';\n    s->g = s->g + 1;\n  }\n  unsigned long long mag = 0;\n  _Bool any = 0;\n"
       "  _Bool over = 0;\n  while (s->g < s->buf.size && s->g < " + cap +
       " && s->buf.data[s->g] >= '0' && s->buf.data[s->g] <= '9') {\n"
       "    unsigned long long dig = (unsigned long long)(s->buf.data[s->g] - '0');\n"
       "    if (mag > 922337203685477580ull) over = 1;\n    else if (!over) mag = mag * 10ull + dig;\n"
       "    any = 1;\n    s->g = s->g + 1;\n  }\n  if (s->g >= s->buf.size) s->eof = 1;\n  if (!any) {\n    *v = 0;\n"
       "    s->fail = 1;\n    return 1;\n  }\n  if (!neg) {\n    if (over || mag > (unsigned long long)hi) {\n      *v = hi;\n"
       "      s->fail = 1;\n    } else {\n      *v = (long long)mag;\n    }\n    return 1;\n  }\n"
       "  unsigned long long lim = (unsigned long long)(-(lo + 1)) + 1ull;\n  if (over || mag > lim) {\n    *v = lo;\n"
       "    s->fail = 1;\n  } else if (mag == lim) {\n    *v = lo;\n  } else {\n    *v = -(long long)mag;\n  }\n"
       "  return 1;\n}\n";
  // [istream.extractors]: one character after white space.
  d += "static _Bool " + k + "_getc(" + name + " *s, char *c)\n{\n  if (!" + k +
       "_isentry(s, 1)) return 0;\n  *c = s->buf.data[s->g];\n  s->g = s->g + 1;\n  return 1;\n}\n";
  // [string.io]: the characters up to white space or the end.
  d += "static void " + k + "_gets(" + name + " *s, " + s + " *o)\n{\n  if (!" + k +
       "_isentry(s, 1)) return;\n  o->size = 0;\n  while (s->g < s->buf.size && s->g < " + cap + " && !" + k +
       "_space(s->buf.data[s->g])) {\n    o->data[o->size] = s->buf.data[s->g];\n    o->size = o->size + 1;\n"
       "    s->g = s->g + 1;\n  }\n  if (s->g >= s->buf.size) s->eof = 1;\n}\n";
  // [string.io] getline: up to the delimiter, which is extracted and not
  // stored; the end sets eofbit, nothing extracted failbit.
  d += "static void " + k + "_getline(" + name + " *s, " + s + " *o, char delim)\n{\n  if (!" + k +
       "_isentry(s, 0)) return;\n  o->size = 0;\n  _Bool found = 0;\n  unsigned long n = 0;\n"
       "  while (!found && s->g < s->buf.size && s->g < " + cap +
       ") {\n    char c = s->buf.data[s->g];\n    s->g = s->g + 1;\n    n = n + 1;\n    if (c == delim) {\n"
       "      found = 1;\n    } else {\n      o->data[o->size] = c;\n      o->size = o->size + 1;\n    }\n  }\n"
       "  if (!found) s->eof = 1;\n  if (n == 0) s->fail = 1;\n}\n";
  // [stringbuf.virtuals] overflow: a character at the write position,
  // over the text or after it. 0: past the model's capacity.
  d += "static _Bool " + k + "_putc(" + name + " *s, char c)\n{\n  if (s->p >= " + cap +
       ") return 0;\n  s->buf.data[s->p] = c;\n  s->p = s->p + 1;\n  if (s->p > s->buf.size) s->buf.size = s->p;\n"
       "  return 1;\n}\n";
  // [ostream.sentry]: output only when good().
  d += "static _Bool " + k + "_osentry(" + name + " *s)\n{\n  if (" + k +
       "_good(s)) return 1;\n  if (s->bad) s->fail = 1;\n  return 0;\n}\n";
  d += "static _Bool " + k + "_digits(" + name +
       " *s, unsigned long long u)\n{\n  char t[20];\n  int n = 0;\n  do {\n    t[n] = (char)('0' + (int)(u % 10ull));\n"
       "    n = n + 1;\n    u = u / 10ull;\n  } while (u != 0ull && n < 20);\n  while (n > 0) {\n    n = n - 1;\n"
       "    if (!" + k + "_putc(s, t[n])) return 0;\n  }\n  return 1;\n}\n";
  d += "static _Bool " + k + "_digits32(" + name +
       " *s, unsigned int u)\n{\n  char t[10];\n  int n = 0;\n  do {\n    t[n] = (char)('0' + (int)(u % 10u));\n"
       "    n = n + 1;\n    u = u / 10u;\n  } while (u != 0u && n < 10);\n  while (n > 0) {\n    n = n - 1;\n"
       "    if (!" + k + "_putc(s, t[n])) return 0;\n  }\n  return 1;\n}\n";
  d += "static _Bool " + k + "_put32(" + name + " *s, int v)\n{\n  if (!" + k +
       "_osentry(s)) return 1;\n  unsigned int u = v < 0 ? 0u - (unsigned int)v : (unsigned int)v;\n"
       "  if (v < 0 && !" + k + "_putc(s, '-')) return 0;\n  return " + k + "_digits32(s, u);\n}\n";
  d += "static _Bool " + k + "_putu32(" + name + " *s, unsigned int u)\n{\n  if (!" + k +
       "_osentry(s)) return 1;\n  return " + k + "_digits32(s, u);\n}\n";
  // [ostream.inserters.arithmetic], [facet.num.put.virtuals]: %d, %ld,
  // %lld, %u, ... without width or other flags.
  d += "static _Bool " + k + "_putll(" + name + " *s, long long v)\n{\n  if (!" + k +
       "_osentry(s)) return 1;\n  unsigned long long u = v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v;\n"
       "  if (v < 0 && !" + k + "_putc(s, '-')) return 0;\n  return " + k + "_digits(s, u);\n}\n";
  d += "static _Bool " + k + "_putull(" + name + " *s, unsigned long long u)\n{\n  if (!" + k +
       "_osentry(s)) return 1;\n  return " + k + "_digits(s, u);\n}\n";
  d += "static _Bool " + k + "_putch(" + name + " *s, char c)\n{\n  if (!" + k + "_osentry(s)) return 1;\n  return " +
       k + "_putc(s, c);\n}\n";
  // [ostream.inserters.character], [string.io]: the characters as they are.
  d += "static _Bool " + k + "_puts(" + name + " *s, " + s + " t)\n{\n  if (!" + k +
       "_osentry(s)) return 1;\n  for (unsigned long i = 0; i < t.size && i < " + cap + "; ++i)\n    if (!" + k +
       "_putc(s, t.data[i])) return 0;\n  return 1;\n}\n";
  out_.decls.emplace_back(name, d);
  return name;
}

std::string Translator::knownStreamPrefix(const std::string& structName) {
  return structName.substr(std::string("struct ").size());
}

std::string Translator::knownStreamGrow(const VarDecl& vd) {
  return localStreamType(vd.getType()) + " may grow beyond " + std::to_string(capacity()) +
         " characters (raise --vector-growth)";
}

// The declaration: the text it is given, or none; both positions at 0
// ([stringbuf.cons], the default mode).
Text Translator::knownStreamLocal(const VarDecl& vd) {
  TRY(name, knownStreamStruct(vd));
  QualType st = knownStreamString(vd);
  TRY(z, zero(st));
  std::string text = z;
  const auto* ce = cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit());
  if (ce->getNumArgs() >= 1 && !isa<CXXDefaultArgExpr>(ce->getArg(0))) {
    TRY(t, expr(ce->getArg(0)));
    text = t;
  }
  return name + " " + varName(vd) + " = {" + text + ", 0ul, 0ul, 0, 0, 0};\n";
}

// `s >> a >> b` and std::getline(s, x[, c]) on a known stream; the value
// is !fail() (or fail() under `!`), as the condition reads it.
Text Translator::knownStreamRead(const VarDecl& vd, const InputExpr& in, bool negated) {
  TRY(name, knownStreamStruct(vd));
  std::string k = knownStreamPrefix(name);
  std::string s = "(&" + varName(vd) + ")";
  std::string out = "({ ";
  if (in.getline) {
    TRY(p, address(in.targets[0]));
    std::string delim = "'\\n'";
    if (in.delimiter != nullptr) {
      TRY(dl, expr(in.delimiter));
      delim = "(char)(" + dl + ")";
    }
    out += k + "_getline(" + s + ", " + p + ", " + delim + "); ";
  } else {
    unsigned n = 0;
    for (const Expr* t : in.targets) {
      QualType tt = t->getType().getNonReferenceType().getUnqualifiedType();
      TRY(p, address(t));
      std::string tag = std::to_string(++loops_) + "_" + std::to_string(++n);
      if (stringSpec(tt) != nullptr) {
        out += k + "_gets(" + s + ", " + p + "); ";
      } else if (plainChar(tt)) {
        out += "{ char pork_kc" + tag + "; char *pork_kp" + tag + " = " + p + "; if (" + k + "_getc(" + s +
               ", &pork_kc" + tag + ")) *pork_kp" + tag + " = pork_kc" + tag + "; } ";
      } else {
        TRY(ct, cType(tt));
        uint64_t bits = ctx_.getTypeSize(tt);
        std::string hi = bits >= 64 ? "9223372036854775807ll" : "2147483647ll";
        std::string lo = bits >= 64 ? "(-9223372036854775807ll - 1ll)" : "(-2147483647ll - 1ll)";
        out += "{ long long pork_kv" + tag + " = 0; " + ct + " *pork_kp" + tag + " = " + p + "; if (" + k +
               "_getint(" + s + ", " + lo + ", " + hi + ", &pork_kv" + tag + ")) *pork_kp" + tag + " = (" + ct +
               ")pork_kv" + tag + "; } ";
      }
    }
  }
  out += std::string(negated ? "" : "!") + "(" + varName(vd) + ".fail || " + varName(vd) + ".bad); })";
  return out;
}

// `s << a << b` as a statement on a known stream.
Text Translator::knownStreamWrite(const VarDecl& vd, const Expr* chain) {
  TRY(name, knownStreamStruct(vd));
  noteModelCost(chain->getBeginLoc(), "the string stream write");
  std::string k = knownStreamPrefix(name);
  std::string s = "(&" + varName(vd) + ")";
  std::vector<const Expr*> values;
  for (const Expr* e = chain->IgnoreParenImpCasts();;) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
    if (oc == nullptr || oc->getOperator() != OO_LessLess) break;
    values.push_back(oc->getArg(1));
    e = oc->getArg(0)->IgnoreParenImpCasts();
  }
  std::reverse(values.begin(), values.end());
  const auto* spec = stringSpec(knownStreamString(vd));
  std::string out;
  for (const Expr* v : values) {
    const Expr* x = v->IgnoreParenImpCasts();
    QualType t = x->getType().getNonReferenceType().getUnqualifiedType();
    std::string call;
    if (isa<StringLiteral>(x) || stringSpec(v->getType()) != nullptr) {
      TRY(str, stringArg(*spec, isa<StringLiteral>(x) ? x : v));
      call = k + "_puts(" + s + ", " + str + ")";
    } else if (plainChar(t)) {
      TRY(c, expr(x));
      call = k + "_putch(" + s + ", (char)(" + c + "))";
    } else if (t->isUnsignedIntegerType()) {
      TRY(c, expr(x));
      call = ctx_.getTypeSize(t) <= 32 ? k + "_putu32(" + s + ", (unsigned int)(" + c + "))"
                                       : k + "_putull(" + s + ", (unsigned long long)(" + c + "))";
    } else if (ctx_.getTypeSize(t) <= 32) {
      TRY(c, expr(x));
      call = k + "_put32(" + s + ", (int)(" + c + "))";
    } else {
      TRY(c, expr(x));
      call = k + "_putll(" + s + ", (long long)(" + c + "))";
    }
    // PORK_LIMIT reads its condition twice: the write happens once, before.
    std::string ok = "pork_kw" + std::to_string(++loops_);
    // All the writes of one statement on one line of C: a finding in any of
    // them is at the statement's line, not some lines below it.
    out += "{ _Bool " + ok + " = " + call + "; PORK_LIMIT(" + ok + ", " + quoted(knownStreamGrow(vd)) + "); } ";
  }
  if (!out.empty()) out.back() = '\n';
  return out.empty() ? std::string(";\n") : out;
}

// A state query, str(), str(t), view(), clear(), put(c) or flush() on a
// known stream, as an expression.
std::optional<Text> Translator::knownStreamMember(const Expr* e) {
  const Expr* x = e->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(x)) x = w->getSubExpr()->IgnoreParenImpCasts();
  const Expr* object = nullptr;
  std::string n;
  const CXXMemberCallExpr* mc = dyn_cast<CXXMemberCallExpr>(x);
  if (mc != nullptr && mc->getMethodDecl() != nullptr && pork::library::systemDeclaration(*mc->getMethodDecl())) {
    object = mc->getImplicitObjectArgument();
    n = isa<CXXConversionDecl>(mc->getMethodDecl()) ? "bool" : mc->getMethodDecl()->getNameAsString();
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(x);
             oc != nullptr && oc->getOperator() == OO_Exclaim && oc->getNumArgs() == 1) {
    object = oc->getArg(0);
    n = "!";
  }
  if (object == nullptr) return std::nullopt;
  const VarDecl* vd = streamVar(object);
  if (vd == nullptr || !knownStream(*vd)) return std::nullopt;
  TRY(name, knownStreamStruct(*vd));
  std::string k = knownStreamPrefix(name);
  std::string v = varName(*vd);
  std::string failed = "(" + v + ".fail || " + v + ".bad)";
  if (n == "good") return Text(k + "_good(&" + v + ")");
  if (n == "fail" || n == "!") return Text(failed);
  if (n == "bool") return Text("!" + failed);
  if (n == "bad") return Text("(" + v + ".bad)");
  if (n == "eof") return Text("(" + v + ".eof)");
  if (n == "clear") return Text("(" + v + ".eof = 0, " + v + ".fail = 0, " + v + ".bad = 0, (void)0)");
  if (n == "flush") return Text("(&" + v + ")");
  if (n == "put") {
    TRY(c, expr(mc->getArg(0)));
    std::string ok = "pork_kw" + std::to_string(++loops_);
    return Text("({ _Bool " + ok + " = " + k + "_putch(&" + v + ", (char)(" + c + ")); PORK_LIMIT(" + ok + ", " +
                quoted(knownStreamGrow(*vd)) + "); &" + v + "; })");
  }
  if (n == "str" && mc->getNumArgs() == 0) return Text("(" + v + ".buf)");
  if (n == "str") {
    TRY(t, expr(mc->getArg(0)));
    return Text("(" + v + ".buf = " + t + ", " + v + ".g = 0ul, " + v + ".p = 0ul, (void)0)");
  }
  if (n == "view") {
    TRY(vt, cType(mc->getType()));
    return Text("((" + vt + "){" + v + ".buf.size, " + v + ".buf.data})");
  }
  return std::nullopt;
}

}  // namespace pork::ctranslate
