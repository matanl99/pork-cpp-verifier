#include "PorkHeader.hpp"

#include <algorithm>
#include <array>

namespace pork {
namespace {
#include "PorkAnnotationsText.inc"
}  // namespace

bool annotationHeaderName(llvm::StringRef path) {
  return path.ends_with("pork/annotations.hpp") || path.ends_with("pork/annotations.h");
}

bool annotationHeader(llvm::StringRef path, llvm::StringRef text) {
  if (path.ends_with("pork/annotations.hpp")) return std::string_view(text) == kPorkAnnotationsHpp;
  if (path.ends_with("pork/annotations.h")) return std::string_view(text) == kPorkAnnotationsH;
  return false;
}

bool spelledByPork(const clang::Attr& a, const clang::SourceManager& sm) {
  clang::SourceLocation at = sm.getExpansionLoc(a.getLocation());
  if (at.isInvalid()) return false;
  clang::FileID id = sm.getFileID(at);
  clang::OptionalFileEntryRef file = sm.getFileEntryRefForID(id);
  return file && annotationHeader(file->getName(), sm.getBufferData(id));
}

bool contractMarker(std::string_view annotation) {
  static constexpr std::array<std::string_view, 9> kMarkers = {
      "pork::pre", "pork::proved_for", "pork::proof_value", "pork::post", "pork::unchanged",
      "pork::old", "pork::depends", "pork::depends_result", "pork::loop_invariant"};
  return std::ranges::find(kMarkers, annotation) != kMarkers.end();
}

}  // namespace pork
