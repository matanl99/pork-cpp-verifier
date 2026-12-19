#pragma once

#include <vector>

// Satsattribut som inte ändrar vad programmet gör: [[likely]], [[unlikely]]
// och [[fallthrough]]. Delas av LocalCheck, CTranslate, FlowBuild och LoanCheck,
// som ser igenom dem. Andra attribut ([[assume(x)]], musttail) granskas inte
// här och avvisas av respektive tillåtelselista.

#include <clang/AST/Attr.h>
#include <clang/AST/Stmt.h>

namespace pork {

inline bool isHintOnly(const clang::AttributedStmt& a) {
  for (const clang::Attr* attr : a.getAttrs())
    if (!clang::isa<clang::LikelyAttr, clang::UnlikelyAttr, clang::FallThroughAttr>(attr)) return false;
  return true;
}

// Satsen under sådana attribut.
inline const clang::Stmt* withoutHints(const clang::Stmt* s) {
  while (const auto* a = clang::dyn_cast_or_null<clang::AttributedStmt>(s)) {
    if (!isHintOnly(*a)) break;
    s = a->getSubStmt();
  }
  return s;
}

// STN-221: `[[assume(e)]];` ([dcl.attr.assume]): the assumptions of a
// statement whose attributes are all assume, or nothing.
inline std::vector<const clang::Expr*> assumptions(const clang::Stmt* s) {
  std::vector<const clang::Expr*> out;
  const auto* a = clang::dyn_cast_or_null<clang::AttributedStmt>(s);
  if (a == nullptr || !clang::isa<clang::NullStmt>(a->getSubStmt())) return out;
  for (const clang::Attr* attr : a->getAttrs()) {
    const auto* x = clang::dyn_cast<clang::CXXAssumeAttr>(attr);
    if (x == nullptr || x->getAssumption() == nullptr) return {};
    out.push_back(x->getAssumption());
  }
  return out;
}

}  // namespace pork
