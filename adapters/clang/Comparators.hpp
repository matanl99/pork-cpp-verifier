#pragma once

// STN-177: jämförare som inte är en strikt svag ordning ([alg.sorting]) där
// standarden kräver en: <=, >=, == och != är aldrig irreflexiva eller ingen
// ordning alls, så behållaren eller algoritmen är odefinierad oavsett värden.
// Bara standardens egna funktionsobjekt; egna jämförare prövas inte (än).

#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Type.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace pork {

// Namnet på jämförartypen t om den är std::less_equal, std::greater_equal,
// std::equal_to eller std::not_equal_to (<T>, <> eller std::ranges::).
inline std::optional<std::string> invalidOrdering(clang::QualType t) {
  if (t.isNull()) return std::nullopt;
  const clang::CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr) return std::nullopt;
  std::string name = rd->getQualifiedNameAsString();
  for (std::string_view bad : {"less_equal", "greater_equal", "equal_to", "not_equal_to"})
    if (name == "std::" + std::string(bad) || name == "std::ranges::" + std::string(bad))
      return t.getNonReferenceType().getUnqualifiedType().getAsString(rd->getASTContext().getPrintingPolicy());
  return std::nullopt;
}

// Jämförarens plats bland templateargumenten för en ordnad behållare, eller
// -1: std::set/multiset<K, Compare>, std::map/multimap<K, V, Compare>,
// std::priority_queue<T, C, Compare>.
inline int orderingArgument(const std::string& tmpl) {
  if (tmpl == "std::set" || tmpl == "std::multiset") return 1;
  if (tmpl == "std::map" || tmpl == "std::multimap" || tmpl == "std::priority_queue") return 2;
  return -1;
}

// Algoritmer i <algorithm> vars jämförare ska vara en strikt svag ordning
// (std:: och std::ranges::). Inte de som tar ett likhetspredikat (equal,
// unique, search, adjacent_find, mismatch, ...): där är equal_to rätt.
inline bool orderingAlgorithm(const std::string& qualified) {
  static constexpr std::array<std::string_view, 34> names{
      "sort",          "stable_sort",   "partial_sort",   "partial_sort_copy",
      "nth_element",   "is_sorted",     "is_sorted_until", "lower_bound",
      "upper_bound",   "equal_range",   "binary_search",  "merge",
      "inplace_merge", "includes",      "set_union",      "set_intersection",
      "set_difference", "set_symmetric_difference", "push_heap", "pop_heap",
      "make_heap",     "sort_heap",     "is_heap",        "is_heap_until",
      "min",           "max",           "minmax",         "min_element",
      "max_element",   "minmax_element", "clamp",         "lexicographical_compare",
      "next_permutation", "prev_permutation"};
  std::string_view q = qualified;
  if (q.starts_with("std::ranges::")) q.remove_prefix(13);
  else if (q.starts_with("std::")) q.remove_prefix(5);
  else return false;
  for (std::string_view n : names)
    if (q == n) return true;
  return false;
}

}  // namespace pork
