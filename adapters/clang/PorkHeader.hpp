// Pork's own annotation headers (pork/annotations.hpp, pork/annotations.h),
// known by their text as this pork was built with them (STN-128).
#pragma once
#include <clang/AST/Attr.h>
#include <clang/AST/Decl.h>
#include <clang/Basic/SourceManager.h>

#include <optional>
#include <string>
#include <vector>
#include <llvm/ADT/StringRef.h>

#include <string_view>

namespace pork {

// A file named as one of pork's annotation headers.
bool annotationHeaderName(llvm::StringRef path);

// A file with that name and exactly the text this pork was built with. A
// file of the same name with other text (the project's own, an older copy)
// is project code.
bool annotationHeader(llvm::StringRef path, llvm::StringRef text);

// The location and every macro step that led to it (where each macro was
// expanded and where each token was written) lie in pork's own annotation
// header: no project macro expanded inside the header put it there.
bool writtenByPork(clang::SourceLocation at, const clang::SourceManager& sm);

// A contract function that is pork's own (STN-256): the declaration `carrier`
// with the annotation `a`, the called function fd and the code a call of fd
// runs (its definition, or the template pattern it is instantiated from) are
// all written by pork; another declaration without the annotation does not
// matter. A project's explicit specialization, its own
// definition, or a declaration that a project macro builds inside the header
// is not.
bool porkContractFunction(const clang::FunctionDecl& fd, const clang::FunctionDecl& carrier,
                          const clang::Attr& a, const clang::SourceManager& sm);

// Pork's annotations, [[clang::annotate("pork::...")]]. Their texts stand
// only in PorkHeader.cpp, so a misspelled one does not compile
// (tests/check_annotation_queries.py).
enum class Annotation {
  // Pork's contract functions: they count only on the functions pork's
  // header declares (STN-256).
  pre,            // pork::pre, PORK_PRE
  throwsIf,       // pork::throws_if, PORK_THROWS_IF
  provedFor,      // pork::proved_for, PORK_PROVED_FOR
  proofValue,     // pork::proof_value
  post,           // pork::post, PORK_POST
  unchanged,      // pork::unchanged, PORK_UNCHANGED
  old,            // pork::old, PORK_OLD
  depends,        // pork::depends, PORK_DEPENDS
  dependsResult,  // pork::depends_result, PORK_DEPENDS_RESULT
  loopInvariant,  // pork::loop_invariant, PORK_LOOP_INVARIANT
  active,         // pork::active, PORK_ACTIVE
  // Marks on the project's own declarations.
  trusted,            // PORK_TRUSTED
  stone,              // PORK_STONE
  invariant,          // PORK_INVARIANT (its generated method)
  interfaceContract,  // PORK_INTERFACE_CONTRACT
  equivalent,         // PORK_EQUIVALENT(reference)
  queue,              // PORK_QUEUE (a class)
  effect,             // PORK_EFFECT(word) (a trusted function, STN-258)
  noAlloc,            // PORK_NO_ALLOC (STN-272)
};

// One of pork's contract functions (STN-256).
bool contractMarker(Annotation annotation);

// The attribute is this annotation (for PORK_EQUIVALENT, its first
// argument; the reference is the attribute's own).
bool isAnnotation(const clang::AnnotateAttr& a, Annotation annotation);

// Some declaration of the function (or of the template pattern it is an
// instance of) has the annotation; a contract marker only as written in
// pork's header. The one way the adapter knows pork's annotations on
// functions.
bool hasAnnotation(const clang::FunctionDecl& fd, Annotation annotation);

// Some declaration of d has the annotation, for a declaration that is no
// function (a field, a class): the way the adapter knows pork's marks on
// them.
bool hasAnnotation(const clang::Decl& d, Annotation annotation);

// STN-259: why the attribute on d is a pork mark without effect there, or
// nothing: an unknown pork annotation, or a mark on a kind of declaration
// no rule reads it on. Contract markers are STN-256's.
std::optional<std::string> markWithoutEffect(const clang::Decl& d, const clang::AnnotateAttr& a);

// STN-259: the attribute (an annotate attribute on a declaration, a
// statement or a type) is a pork annotation ("pork::..."), known or not.
bool porkMark(const clang::Attr& a);

// STN-258: the words of PORK_EFFECT on the function's declarations, with
// where each is written (several when it is written more than once).
struct EffectMark {
  std::string word;
  clang::SourceLocation at;
};
std::vector<EffectMark> effectMarks(const clang::FunctionDecl& fd);

}  // namespace pork
