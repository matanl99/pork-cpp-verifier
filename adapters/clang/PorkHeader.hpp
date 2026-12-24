// Pork's own annotation headers (pork/annotations.hpp, pork/annotations.h),
// known by their text as this pork was built with them (STN-128).
#pragma once
#include <clang/AST/Attr.h>
#include <clang/AST/Decl.h>
#include <clang/Basic/SourceManager.h>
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

// Annotations that mark pork's contract functions (pork::pre, pork::post ...):
// they count only on the functions pork's header declares (STN-256).
bool contractMarker(std::string_view annotation);

// Some declaration of the function (or of the template pattern it is an
// instance of) has [[clang::annotate("<annotation>")]]; a contract marker
// only as spelled in pork's header. The one way the adapter knows pork's
// annotations on functions (tests/check_annotation_queries.py).
bool hasAnnotation(const clang::FunctionDecl& fd, std::string_view annotation);

}  // namespace pork
