#pragma once
// STN-7: the curiously recurring template pattern. A member function of a
// base class B = Base<D> reaches the derived class D by a cast of *this
// (`static_cast<const D&>(*this)`). The cast is defined only when the object
// is a D ([expr.static.cast]/2), so it is accepted under a closed world: in
// the analysed sources every B is the base of a D. The units report what
// may break that (crtpBreaks), and the whole program decides.

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>

#include <map>
#include <optional>
#include <string>

namespace pork {

struct CrtpCast {
  const clang::CXXRecordDecl* base;     // B, a specialization of a class template
  const clang::CXXRecordDecl* derived;  // D, a type argument of B that derives from B
};

// A cast of *this to D& or const D&, or of this to D* or const D*, in a
// member function of B, where D is a type argument of B and derives from B.
std::optional<CrtpCast> crtpCast(const clang::CastExpr& c);

// The key of the closed-world assumption for B among a function's callees.
std::string crtpKey(const clang::CXXRecordDecl& base);

// For each CRTP base B in the unit (by usr): the first thing found that may
// make a B that is not the base of a D, as text ("'Other' derives from it
// (file.cpp:12)"). A B is safe when no unit reports one.
std::map<std::string, std::string> crtpBreaks(clang::ASTContext& ctx);

}  // namespace pork
