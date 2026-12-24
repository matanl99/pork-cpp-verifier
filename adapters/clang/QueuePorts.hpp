// STN-207: queue ports, interfaces marked PORK_QUEUE or named by a trust
// file's `queue C` line.
#pragma once

#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>

#include "Facts.hpp"
#include "PorkHeader.hpp"

namespace pork {

inline bool queuePort(const clang::CXXRecordDecl& rd, const TrustList& trust) {
  const clang::CXXRecordDecl* def = rd.getDefinition() != nullptr ? rd.getDefinition() : &rd;
  for (const clang::Decl* d : def->redecls())
    for (const auto* a : d->specific_attrs<clang::AnnotateAttr>())
      if (isAnnotation(*a, Annotation::queue)) return true;
  return trust.queues.contains(def->getQualifiedNameAsString());
}

// The queue port whose message md is or overrides, if any.
inline const clang::CXXRecordDecl* queuePortOf(const clang::CXXMethodDecl& md, const TrustList& trust) {
  if (queuePort(*md.getParent(), trust)) return md.getParent();
  for (const clang::CXXMethodDecl* o : md.overridden_methods())
    if (const clang::CXXRecordDecl* q = queuePortOf(*o, trust)) return q;
  return nullptr;
}

}  // namespace pork
