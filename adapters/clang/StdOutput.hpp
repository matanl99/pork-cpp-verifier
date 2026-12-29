#pragma once

#include "PlainChar.hpp"
#include "LibraryOrigin.hpp"

// STN-170: utskrift till standardströmmarna. Delas av LocalCheck (Stone) och
// LoanCheck (lånemodellen).

#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

// printf, fprintf, puts and putchar of the C library.
inline std::string cOutputName(const clang::FunctionDecl& fd) {
  using namespace clang;
  if (!library::systemDeclaration(fd) || fd.getIdentifier() == nullptr) return "";
  const DeclContext* dc = fd.getDeclContext()->getRedeclContext();
  if (!dc->isTranslationUnit() && !(dc->isNamespace() && cast<NamespaceDecl>(dc)->getName() == "std")) return "";
  StringRef n = fd.getName();
  if (n == "printf" || n == "fprintf" || n == "puts" || n == "putchar") return n.str();
  return "";
}

// En ström eller strömbuffert ur <ios>, <istream>, <ostream>, <fstream>,
// <sstream>, <spanstream> eller <syncstream> (mallens namn).
inline bool streamTemplate(const std::string& name) {
  static const std::set<std::string> streams = {
      "std::basic_ios",           "std::basic_istream",       "std::basic_ostream",     "std::basic_iostream",
      "std::basic_ifstream",      "std::basic_ofstream",      "std::basic_fstream",     "std::basic_istringstream",
      "std::basic_ostringstream", "std::basic_stringstream",  "std::basic_ispanstream", "std::basic_ospanstream",
      "std::basic_spanstream",    "std::basic_streambuf",     "std::basic_filebuf",     "std::basic_stringbuf",
      "std::basic_spanbuf",       "std::basic_syncbuf",       "std::basic_osyncstream"};
  return streams.contains(name);
}

// `in >> x` (std:s operator>> på en ström) eller std::getline(in, ...).
inline bool inputFromStream(const clang::Expr* e) {
  using namespace clang;
  const auto* call = dyn_cast<CallExpr>(e->IgnoreParens());
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || call->getNumArgs() < 2 ||
      pork::library::projectDeclaration(*fd))
    return false;
  bool extract = false;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(call)) extract = oc->getOperator() == OO_GreaterGreater;
  else extract = fd->getQualifiedNameAsString() == "std::getline";
  if (!extract) return false;
  const CXXRecordDecl* rd = call->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  return spec != nullptr && streamTemplate(spec->getSpecializedTemplate()->getQualifiedNameAsString());
}

// STN-170 (del 1): typen för en lokal utström, std::ofstream eller
// std::ostringstream (char, inte referens): "std::ofstream" eller
// "std::ostringstream", annars tomt.
inline std::string localOutputStreamType(clang::QualType t) {
  using namespace clang;
  if (t->isReferenceType()) return {};
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0) return {};
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  if (ch.getKind() != TemplateArgument::Type) return {};
  const auto* bt = ch.getAsType()->getAs<BuiltinType>();
  if (bt == nullptr || (bt->getKind() != BuiltinType::Char_S && bt->getKind() != BuiltinType::Char_U)) return {};
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (name == "std::basic_ofstream") return "std::ofstream";
  if (name == "std::basic_ostringstream") return "std::ostringstream";
  if (name == "std::basic_stringstream") return "std::stringstream";  // STN-171 del 3: båda hållen
  if (name == "std::basic_fstream") return "std::fstream";
  return {};
}

// Ett namn på en lokal utström (en lokal variabel, inte en parameter):
// "std::ofstream"/"std::ostringstream", annars tomt. Bara den regel i
// LocalCheck som godtar deklarationen låter en sådan lokal finnas.
inline std::string localStream(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage()) return {};
  return localOutputStreamType(vd->getType());
}

// std::cout, std::cerr eller std::clog, eller de breda std::wcout, std::wcerr
// och std::wclog (namnet ur systemheadern), annars tomt.
inline std::string standardStream(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || pork::library::projectDeclaration(*vd)) return {};
  std::string name = vd->getQualifiedNameAsString();
  // the wide standard streams, [wide.stream.objects].
  return name == "std::cout" || name == "std::cerr" || name == "std::clog" || name == "std::wcout" ||
                 name == "std::wcerr" || name == "std::wclog"
             ? name
             : std::string();
}

// STN-170: a constructor of std::ostream_iterator<T, char> from the library.
inline bool ostreamIteratorCtor(const clang::CXXConstructorDecl& ctor) {
  using namespace clang;
  if (pork::library::projectDeclaration(ctor)) return false;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(ctor.getParent());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::ostream_iterator" ||
      spec->getTemplateArgs().size() < 2)
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[1];
  return ch.getKind() == TemplateArgument::Type && isPlainChar(ch.getAsType());
}

// `std::ostream&`: en icke-const lvalue-referens till std::basic_ostream<char>.
inline bool isOutputStreamRef(clang::QualType t) {
  using namespace clang;
  if (!t->isLValueReferenceType()) return false;
  QualType p = t->getPointeeType();
  if (p.isConstQualified() || p.isVolatileQualified()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(p->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_ostream" ||
      spec->getTemplateArgs().size() == 0)
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && isPlainChar(ch.getAsType());
}

// En egen inserterare: `std::ostream& operator<<(std::ostream&, T)` utanför
// systemheaders, där T tas som värde eller const-referens (den läser bara).
inline bool userInserter(const clang::FunctionDecl& fd) {
  using namespace clang;
  if (fd.getOverloadedOperator() != OO_LessLess || fd.getNumParams() != 2 || isa<CXXMethodDecl>(fd) ||
      pork::library::systemDeclaration(fd))
    return false;
  QualType second = fd.getParamDecl(1)->getType();
  if (second->isReferenceType() && !second->getPointeeType().isConstQualified()) return false;
  return isOutputStreamRef(fd.getParamDecl(0)->getType()) && isOutputStreamRef(fd.getReturnType());
}

// STN-170: a function (no operator: those follow userInserter) that
// returns `std::ostream&` and has exactly one `std::ostream&` parameter,
// the stream it may return; null otherwise.
inline const clang::ParmVarDecl* returnedStreamParameter(const clang::FunctionDecl& fd) {
  if (!isOutputStreamRef(fd.getReturnType()) || fd.isOverloadedOperator() ||
      pork::library::systemDeclaration(fd))
    return nullptr;
  const clang::ParmVarDecl* found = nullptr;
  for (const clang::ParmVarDecl* p : fd.parameters()) {
    if (!isOutputStreamRef(p->getType())) continue;
    if (found != nullptr) return nullptr;
    found = p;
  }
  return found;
}

// A call of such a function (returnedStreamParameter).
inline bool returnsStreamArgument(const clang::Expr* e) {
  const auto* c = clang::dyn_cast<clang::CallExpr>(e->IgnoreParens());
  const clang::FunctionDecl* fd = c != nullptr ? c->getDirectCallee() : nullptr;
  return fd != nullptr && !clang::isa<clang::CXXOperatorCallExpr>(c) && returnedStreamParameter(*fd) != nullptr;
}

// STN-171 del 3: `std::iostream&`, en icke-const lvalue-referens till
// std::basic_iostream<char>. Also `std::fstream&` (std::basic_fstream<char>):
// it is followed as its base std::iostream, with the same members and the
// same unknown direction at entry; its own members (open, close, is_open,
// swap, rdbuf) are not among them.
inline bool isIOStreamRef(clang::QualType t) {
  using namespace clang;
  if (!t->isLValueReferenceType()) return false;
  QualType p = t->getPointeeType();
  if (p.isConstQualified() || p.isVolatileQualified()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(p->getAsCXXRecordDecl());
  if (spec == nullptr || !pork::library::systemDeclaration(*spec)) return false;
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if ((name != "std::basic_iostream" && name != "std::basic_fstream") || spec->getTemplateArgs().size() == 0)
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && isPlainChar(ch.getAsType());
}

// En `std::ostream&`- eller `std::iostream&`-parameter: "std::ostream&" eller
// "std::iostream&", annars tomt.
inline std::string streamParameter(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* pv = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
  if (pv == nullptr) return {};
  if (isOutputStreamRef(pv->getType())) return "std::ostream&";
  return isIOStreamRef(pv->getType()) ? "std::iostream&" : std::string();
}

// Ett steg i en kedja: `<<` ur en systemheader eller en egen inserterare.
inline const clang::CXXOperatorCallExpr* insertionStep(const clang::Expr* e) {
  using namespace clang;
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
  const FunctionDecl* fd = oc != nullptr ? oc->getDirectCallee() : nullptr;
  if (fd == nullptr || oc->getOperator() != OO_LessLess || oc->getNumArgs() != 2) return nullptr;
  if (pork::library::projectDeclaration(*fd) && !userInserter(*fd))
    return nullptr;
  return oc;
}

// Strömmen längst till vänster i `s << a << b`: std::cout, std::cerr,
// std::clog eller en std::ostream&-parameter, under steg som insertionStep
// godtar; annars tomt.
inline std::string insertionStream(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    e = e->IgnoreParenImpCasts();
    const CXXOperatorCallExpr* oc = insertionStep(e);
    if (oc == nullptr) {
      std::string s = standardStream(e);
      if (s.empty()) s = streamParameter(e);
      return s.empty() ? localStream(e) : s;
    }
    e = oc->getArg(0);
  }
}

// --- STN-171: inläsning ------------------------------------------------------

// Typen för en lokal inström, std::ifstream eller std::istringstream (char,
// inte referens): "std::ifstream"/"std::istringstream", annars tomt.
inline std::string localInputStreamType(clang::QualType t) {
  using namespace clang;
  if (t->isReferenceType()) return {};
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0) return {};
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  if (ch.getKind() != TemplateArgument::Type) return {};
  const auto* bt = ch.getAsType()->getAs<BuiltinType>();
  if (bt == nullptr || (bt->getKind() != BuiltinType::Char_S && bt->getKind() != BuiltinType::Char_U)) return {};
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (name == "std::basic_ifstream") return "std::ifstream";
  if (name == "std::basic_istringstream") return "std::istringstream";
  if (name == "std::basic_stringstream") return "std::stringstream";
  if (name == "std::basic_fstream") return "std::fstream";
  return {};
}

// En lokal ström (ut eller in) som LocalCheck godtar som deklaration.
inline std::string localStreamType(clang::QualType t) {
  std::string k = localOutputStreamType(t);
  return k.empty() ? localInputStreamType(t) : k;
}

// Ett namn på en lokal inström: "std::ifstream"/"std::istringstream", annars tomt.
inline std::string localInStream(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage()) return {};
  return localInputStreamType(vd->getType());
}

// En lokal ström, ut eller in.
inline std::string localAnyStream(const clang::Expr* e) {
  std::string k = localStream(e);
  return k.empty() ? localInStream(e) : k;
}

// `std::istream&`: en icke-const lvalue-referens till std::basic_istream<char>.
inline bool isInputStreamRef(clang::QualType t) {
  using namespace clang;
  if (!t->isLValueReferenceType()) return false;
  QualType p = t->getPointeeType();
  if (p.isConstQualified() || p.isVolatileQualified()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(p->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_istream" ||
      spec->getTemplateArgs().size() == 0)
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && isPlainChar(ch.getAsType());
}

// Strömmen en inläsning läser ur: "std::cin", "std::istream&" (en parameter),
// "std::ifstream" eller "std::istringstream" (en lokal), annars tomt.
inline std::string inputStream(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  if (dr == nullptr) return {};
  if (const auto* pv = dyn_cast<ParmVarDecl>(dr->getDecl()))
    return isInputStreamRef(pv->getType()) ? "std::istream&" : isIOStreamRef(pv->getType()) ? "std::iostream&" : "";
  const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
  if (vd == nullptr) return {};
  if (pork::library::systemDeclaration(*vd))
    return vd->getQualifiedNameAsString() == "std::cin" ? "std::cin" : "";
  return localInStream(e);
}

// `in >> a >> b`, `std::getline(in, s)` eller `std::getline(in, s, c)` med
// std:s funktioner, möjligen omsluten av `!` eller omvandlingen till bool
// (som villkor). Målen vänster till höger.
struct InputExpr {
  std::string stream;
  const clang::Expr* streamExpr = nullptr;
  std::vector<const clang::Expr*> targets;
  const clang::Expr* delimiter = nullptr;  // getline(in, s, c)
  const clang::Expr* call = nullptr;       // det yttersta anropet (kedjan eller getline)
  const clang::Expr* source = nullptr;     // the text of a temporary std::istringstream
  bool getline = false;
};

inline bool inSystem(const clang::FunctionDecl& fd) {
  return pork::library::systemDeclaration(fd);
}

inline const clang::CXXOperatorCallExpr* extractionStep(const clang::Expr* e) {
  using namespace clang;
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
  const FunctionDecl* fd = oc != nullptr ? oc->getDirectCallee() : nullptr;
  if (fd == nullptr || oc->getOperator() != OO_GreaterGreater || oc->getNumArgs() != 2 || !inSystem(*fd)) return nullptr;
  return oc;
}

// STN-171: `std::istringstream(text)` given to std::getline: a temporary
// std::basic_istringstream<char> with the standard traits and allocator,
// constructed by std's constructor from a std::string (copied into the
// stream, [istringstream.cons]) with the default open mode. The text, or
// nullptr.
inline const clang::Expr* temporaryInStreamSource(const clang::Expr* e) {
  using namespace clang;
  e = e->IgnoreImplicit();
  if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(e)) e = fc->getSubExpr()->IgnoreImplicit();
  const auto* ce = dyn_cast<CXXConstructExpr>(e);
  if (ce == nullptr || ce->getNumArgs() == 0 || !pork::library::systemDeclaration(*ce->getConstructor()))
    return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(ce->getType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_istringstream")
    return nullptr;
  const TemplateArgumentList& ta = spec->getTemplateArgs();
  auto stdClass = [](const TemplateArgument& a, llvm::StringRef name) {
    if (a.getKind() != TemplateArgument::Type) return false;
    const auto* r = dyn_cast_or_null<ClassTemplateSpecializationDecl>(a.getAsType()->getAsCXXRecordDecl());
    return r != nullptr && r->getSpecializedTemplate()->getQualifiedNameAsString() == name &&
           r->getTemplateArgs().size() > 0 && r->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
           isPlainChar(r->getTemplateArgs()[0].getAsType());
  };
  if (ta.size() != 3 || ta[0].getKind() != TemplateArgument::Type || !isPlainChar(ta[0].getAsType()) ||
      !stdClass(ta[1], "std::char_traits") || !stdClass(ta[2], "std::allocator"))
    return nullptr;
  const CXXConstructorDecl* ctor = ce->getConstructor();
  const auto* str = ctor->getNumParams() > 0 ? dyn_cast_or_null<ClassTemplateSpecializationDecl>(
                                                   ctor->getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl())
                                             : nullptr;
  if (str == nullptr || str->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_string") return nullptr;
  for (unsigned i = 1; i < ce->getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(ce->getArg(i))) return nullptr;
  return ce->getArg(0);
}

inline std::optional<InputExpr> inputExpr(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return std::nullopt;
  e = e->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParenImpCasts();
  // Villkoret: `in >> x` och `getline(...)` omvandlade till bool, eller `!`.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
      mc != nullptr && isa_and_nonnull<CXXConversionDecl>(mc->getMethodDecl()) && inSystem(*mc->getMethodDecl()))
    e = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
  else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getOperator() == OO_Exclaim &&
                                                              oc->getNumArgs() == 1 && oc->getDirectCallee() != nullptr &&
                                                              inSystem(*oc->getDirectCallee()))
    e = oc->getArg(0)->IgnoreParenImpCasts();
  InputExpr in;
  in.call = e;
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && !isa<CXXOperatorCallExpr>(call)) {
    const FunctionDecl* fd = call->getDirectCallee();
    if (fd == nullptr || !inSystem(*fd) || fd->getQualifiedNameAsString() != "std::getline" ||
        (call->getNumArgs() != 2 && call->getNumArgs() != 3))
      return std::nullopt;
    in.getline = true;
    in.streamExpr = call->getArg(0);
    in.targets.push_back(call->getArg(1));
    if (call->getNumArgs() == 3) in.delimiter = call->getArg(2);
  } else {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      const CXXOperatorCallExpr* oc = extractionStep(e);
      if (oc == nullptr) break;
      in.targets.push_back(oc->getArg(1));
      e = oc->getArg(0);
    }
    if (in.targets.empty()) return std::nullopt;
    std::reverse(in.targets.begin(), in.targets.end());
    in.streamExpr = e;
  }
  in.stream = inputStream(in.streamExpr);
  // std::getline's overload for an rvalue stream ([string.io]).
  if (in.stream.empty() && in.getline && (in.source = temporaryInStreamSource(in.streamExpr)) != nullptr)
    in.stream = "a temporary std::istringstream";
  if (in.stream.empty()) return std::nullopt;
  return in;
}

// [ostream.formatted.reqmts], [istream.formatted.reqmts]: varje steg i
// `s << a << b` och `in >> a >> b` (std:s) returnerar sin vänstra operand.
// Vänsterledet i ett steg: under inre steg strömmen själv.
inline const clang::Expr* streamChainRoot(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    const Expr* x = e->IgnoreParenImpCasts();
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(x);
    const FunctionDecl* fd = oc != nullptr ? oc->getDirectCallee() : nullptr;
    if (fd == nullptr || oc->getNumArgs() != 2 || !inSystem(*fd) ||
        (oc->getOperator() != OO_LessLess && oc->getOperator() != OO_GreaterGreater))
      return e;
    e = oc->getArg(0);
  }
}

// Lånemodellen och flödet: strömmen i `s << a`, `in >> x` eller
// `std::getline(in, s)` som inte är en plats i programmets data (std::cout,
// std::cin, en std::ostream&- eller std::istream&-parameter). En lokal ström
// är en plats som anropet ändrar.
// STN-170: `std::cout.precision(n)` and the other format-state members
// of std::ios_base and std::basic_ios on a standard stream or a stream
// parameter: the object is no place in the program's data either.
inline bool formatStateOutsideProgram(const clang::CallExpr* c);

// STN-170, STN-171: a state query (good, fail, bad, eof, !, the
// conversion to bool) of std's on std::cout, std::cerr, std::clog, std::cin
// or a std::ostream&, std::istream& or std::iostream& parameter, or flush()
// and put(c) on one that writes: it reads or writes only the stream, no
// place in the program's data (put's character is an argument).
inline bool streamStateOutsideProgram(const clang::CallExpr* c) {
  using namespace clang;
  const Expr* object = nullptr;
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee());
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) object = mc->getImplicitObjectArgument();
  else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c); oc != nullptr && oc->getOperator() == OO_Exclaim &&
                                                               oc->getNumArgs() == 1)
    object = oc->getArg(0);
  if (object == nullptr || md == nullptr || !inSystem(*md)) return false;
  std::string n = md->getNameAsString();
  if (!isa<CXXConversionDecl>(md) && n != "good" && n != "fail" && n != "bad" && n != "eof" && n != "operator!" &&
      n != "flush" && n != "put")
    return false;
  std::string s = standardStream(object), in = inputStream(object);
  bool out = s == "std::cout" || s == "std::cerr" || s == "std::clog" || !streamParameter(object).empty();
  if (n == "flush" || n == "put") return out;
  return out || in == "std::cin" || in == "std::istream&" || in == "std::iostream&";
}

inline bool streamOutsideProgram(const clang::CallExpr* c) {
  using namespace clang;
  if (formatStateOutsideProgram(c) || streamStateOutsideProgram(c)) return true;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c); oc != nullptr && insertionStep(oc) != nullptr)
    return !insertionStream(oc).empty() && localAnyStream(streamChainRoot(oc)).empty();
  const Expr* root = nullptr;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c); oc != nullptr && extractionStep(oc) != nullptr) {
    root = oc;
    while (const CXXOperatorCallExpr* step = extractionStep(root->IgnoreParenImpCasts())) root = step->getArg(0);
  } else if (const FunctionDecl* fd = c->getDirectCallee();
             fd != nullptr && c->getNumArgs() >= 2 && inSystem(*fd) && fd->getQualifiedNameAsString() == "std::getline") {
    root = c->getArg(0);
  }
  if (root == nullptr) return false;
  std::string s = inputStream(root);
  return s == "std::cin" || s == "std::istream&" || s == "std::iostream&";
}


// STN-171 (2b): `in.rdbuf()` utan argument på en lokal inström, std:s
// metod. Strömmen, annars nullptr.
inline const clang::Expr* rdbufSource(const clang::Expr* e) {
  using namespace clang;
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || md->getNameAsString() != "rdbuf" || mc->getNumArgs() != 0 || !inSystem(*md)) return nullptr;
  const Expr* object = mc->getImplicitObjectArgument();
  return localInStream(object).empty() ? nullptr : object;
}

inline bool formatStateOutsideProgram(const clang::CallExpr* c) {
  using namespace clang;
  const auto* mc = dyn_cast<CXXMemberCallExpr>(c);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || !inSystem(*md)) return false;
  std::string n = md->getNameAsString(), owner = md->getParent()->getQualifiedNameAsString();
  if (n != "precision" && n != "width" && n != "fill" && n != "setf" && n != "unsetf" && n != "flags") return false;
  if (owner != "std::ios_base" && owner != "std::basic_ios") return false;
  const Expr* root = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
  std::string s = standardStream(root);
  if (s.empty()) s = streamParameter(root);
  return !s.empty() && s != "std::cin";
}

}  // namespace pork
