#include "DeclaredEffect.hpp"

#include "PorkHeader.hpp"

#include <clang/AST/DeclCXX.h>
#include <clang/AST/Type.h>

#include <array>
#include <string_view>

using namespace clang;

namespace pork {

namespace {
// The effects of summaries/std.txt (core/LoanSummaries.cpp), and those a
// trusted function may declare so far.
constexpr std::array<std::string_view, 7> kWords{"default", "reads",    "access", "self",
                                                 "writeAccess", "identity", "insert"};
}  // namespace

std::optional<std::expected<DeclaredEffect, std::string>> declaredEffect(const FunctionDecl& fd) {
  std::vector<EffectMark> marks = effectMarks(fd);
  if (marks.empty()) return std::nullopt;
  auto fail = [](std::string why) { return std::expected<DeclaredEffect, std::string>(std::unexpected(std::move(why))); };
  const std::string& word = marks.front().word;
  for (const EffectMark& m : marks)
    if (m.word != word) return fail("PORK_EFFECT written twice with different words ('" + word + "', '" + m.word + "')");
  std::string name = "'" + fd.getQualifiedNameAsString() + "'";
  // A function pork analyses has the effects its body has: a mark could
  // only replace that analysis with a claim.
  if (!hasAnnotation(fd, Annotation::trusted))
    return fail("PORK_EFFECT(" + word + ") on " + name +
                ", which pork analyses: only a PORK_TRUSTED function declares its effects");
  bool known = false;
  for (std::string_view w : kWords) known = known || w == word;
  if (!known) return fail("unknown effect '" + word + "' (the words of summaries/std.txt)");
  if (word != "reads" && word != "self")
    return fail("effect '" + word + "' on a trusted function is not supported yet (reads, self)");
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (word == "self" && (md == nullptr || md->isStatic()))
    return fail("PORK_EFFECT(self) on " + name + ", which has no object: self changes *this");
  // Nothing may borrow through the result or point anywhere.
  QualType r = fd.getReturnType();
  if (!r->isVoidType() && (!r->isScalarType() || r->isPointerType() || r->isMemberPointerType() ||
                           r->isBlockPointerType() || r->isNullPtrType()))
    return fail("the result of " + name + " is not void or a number: PORK_EFFECT(" + word +
                ") does not say what it borrows yet");
  for (const ParmVarDecl* p : fd.parameters())
    if (p->getType()->isPointerType())
      return fail("PORK_EFFECT(" + word + ") on " + name + ", which has the pointer parameter '" +
                  p->getNameAsString() + "': not supported yet");
  return word == "reads" ? DeclaredEffect::reads : DeclaredEffect::self;
}

std::string effectText(DeclaredEffect e) {
  return e == DeclaredEffect::reads ? "reads its arguments, keeps no loan"
                                    : "changes only the object, reads its arguments, keeps no loan";
}

}  // namespace pork
