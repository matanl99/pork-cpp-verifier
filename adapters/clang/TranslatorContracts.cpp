// Contract expressions in Silver's C translation.
#include "Translator.hpp"

#include <llvm/Support/SaveAndRestore.h>

using namespace clang;

namespace pork::ctranslate {

Text Translator::contractExpr(const Expr* e, ContractUse use) {
  llvm::SaveAndRestore active(inContract_, true);
  auto text = expr(e);
  if (text && use == ContractUse::precondition) wrapBounds(e);
  return text;
}

Text Translator::postText(const std::vector<Postcondition>& posts, const std::string& result,
                          PostUse use, PostNames names) {
  llvm::SaveAndRestore assumed(assumedPost_, use == PostUse::assume);
  llvm::SaveAndRestore bindings(overrides_, std::move(names));
  std::string all;
  for (const Postcondition& post : posts) {
    const Expr* cond = post.condition;
    if (cond == nullptr) return fail("unsupported PORK_POST");
    const VarDecl* param = post.result;
    if (param) {
      // STN-73 checks every return before the postcondition is translated.
      const bool receiver = self_ == Self::pointer && fd_.getReturnType()->isLValueReferenceType() &&
                            returnsOwnClass(fd_);
      overrides_[param] = receiver ? selfValue() : result;
    }
    TRY(c, contractExpr(cond));
    if (param) overrides_.erase(param);
    all += (all.empty() ? "" : " && ") + std::string("(") + c + ")";
  }
  return all;
}

}  // namespace pork::ctranslate
