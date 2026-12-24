// Pork's own annotation headers (pork/annotations.hpp, pork/annotations.h),
// known by their text as this pork was built with them (STN-128).
#pragma once
#include <clang/AST/Attr.h>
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

// The annotation is spelled in pork's own annotation header.
bool spelledByPork(const clang::Attr& a, const clang::SourceManager& sm);

// Annotations that mark pork's contract functions (pork::pre, pork::post ...):
// they count only on the functions pork's header declares (STN-256).
bool contractMarker(std::string_view annotation);

}  // namespace pork
