// The C proof backend uses a fixed LP64 data model.
#pragma once
#include <clang/AST/ASTContext.h>
#include <clang/Basic/TargetInfo.h>

namespace pork {
// These flags change the layout represented by the generated C.
inline const char* unsupportedProofLayout(const clang::LangOptions& opts) {
  if (opts.PackStruct) return "-fpack-struct";
  if (opts.ShortEnums) return "-fshort-enums";
  return nullptr;
}

inline bool supportedProofTarget(const clang::ASTContext& ctx) {
  const auto& t = ctx.getTargetInfo();
  return t.getCharWidth() == 8 && t.getShortWidth() == 16 &&
         t.getIntWidth() == 32 && t.getLongWidth() == 64 &&
         t.getLongLongWidth() == 64 && ctx.getTypeSize(ctx.VoidPtrTy) == 64 &&
         ctx.hasSameType(ctx.getSizeType(), ctx.UnsignedLongTy) &&
         ctx.hasSameType(ctx.getPointerDiffType(), ctx.LongTy) &&
         t.getWCharType() == clang::TargetInfo::SignedInt &&
         t.getFloatWidth() == 32 && t.getDoubleWidth() == 64 &&
         t.getLongDoubleWidth() == 128 &&
         &t.getLongDoubleFormat() == &llvm::APFloat::x87DoubleExtended();
}
}
