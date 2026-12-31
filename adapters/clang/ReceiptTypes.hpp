// STN-228: compare the interface as compiled on both sides of a receipt.
#pragma once
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/RecordLayout.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/TargetInfo.h>
#include <map>
#include <set>
#include <sstream>
#include "LibraryOrigin.hpp"

namespace pork {
class ReceiptTypes {
 public:
  using Entries = std::map<std::string, std::string>;
  explicit ReceiptTypes(clang::ASTContext& ctx) : ctx_(ctx) {}

  Entries collect(const clang::FunctionDecl& fd) {
    const auto& t = ctx_.getTargetInfo();
    std::ostringstream model;
    // The vendor field of a Linux triple (pc or unknown) changes nothing the
    // compiler does for the target: the same predefined macros and data
    // layout. It is recorded as unknown, as the Shield builder compiles, so
    // that a client built for the host's default triple matches.
    llvm::Triple triple = t.getTriple();
    if (triple.isOSLinux() && triple.getVendor() == llvm::Triple::PC) triple.setVendor(llvm::Triple::UnknownVendor);
    model << triple.str() << ' ' << ctx_.getLangOpts().CharIsSigned
          << ' ' << ctx_.getLangOpts().ShortEnums << ' ' << t.getWCharType()
          << ' ' << ctx_.getSizeType().getAsString() << ' ' << ctx_.getPointerDiffType().getAsString()
          << ' ' << llvm::APFloat::semanticsPrecision(t.getLongDoubleFormat());
    for (clang::QualType q : {ctx_.CharTy, ctx_.ShortTy, ctx_.IntTy, ctx_.LongTy, ctx_.LongLongTy,
                              ctx_.VoidPtrTy, ctx_.WCharTy, ctx_.FloatTy, ctx_.DoubleTy, ctx_.LongDoubleTy})
      model << ' ' << ctx_.getTypeSize(q) << '/' << ctx_.getTypeAlign(q);
    // Keep the default target fingerprint compatible with existing receipts.
    if (ctx_.getLangOpts().PackStruct) model << " pack-struct=" << ctx_.getLangOpts().PackStruct;
    if (ctx_.getLangOpts().RoundingMath) model << " rounding-math";
    entries_["target"] = model.str();
    entries_["signature"] = fd.getType().getCanonicalType().getAsString();
    if (const auto* m = llvm::dyn_cast<clang::CXXMethodDecl>(&fd))
      visit(ctx_.getCanonicalTagType(m->getParent()));
    if (const auto* args = fd.getTemplateSpecializationArgs())
      for (const auto& a : args->asArray()) argument(a);
    visit(fd.getType());
    return std::move(entries_);
  }

 private:
  clang::ASTContext& ctx_;
  Entries entries_;
  std::set<const clang::Type*> seen_;

  void argument(const clang::TemplateArgument& a) {
    using A = clang::TemplateArgument;
    switch (a.getKind()) {
      case A::Pack:
        for (const auto& element : a.pack_elements()) argument(element);
        break;
      case A::Type: visit(a.getAsType()); break;
      case A::Declaration:
        visit(a.getParamTypeForDecl());
        visit(a.getAsDecl()->getType());
        break;
      case A::NullPtr: visit(a.getNullPtrType()); break;
      case A::Integral: visit(a.getIntegralType()); break;
      case A::StructuralValue: visit(a.getStructuralValueType()); break;
      case A::Expression: visit(a.getAsExpr()->getType()); break;
      case A::Template:
      case A::TemplateExpansion:
      case A::Null: break;
    }
  }

  void visit(clang::QualType q) {
    using namespace clang;
    if (q.isNull() || q->isDependentType() || !seen_.insert(q.getTypePtr()).second) return;
    if (const auto* alias = dyn_cast<TypedefType>(q.getTypePtr())) {
      const auto* d = alias->getDecl();
      if (pork::library::projectDeclaration(*d))
        entries_["alias " + d->getQualifiedNameAsString()] = q.getCanonicalType().getAsString();
      visit(d->getUnderlyingType());
      return;
    }
    auto inner = q.getSingleStepDesugaredType(ctx_);
    if (inner != q) return visit(inner);
    if (const auto* member = q->getAs<MemberPointerType>()) {
      if (const auto* owner = member->getMostRecentCXXRecordDecl()) visit(ctx_.getCanonicalTagType(owner));
      return visit(member->getPointeeType());
    }
    if (q->isPointerType() || q->isReferenceType()) return visit(q->getPointeeType());
    if (const auto* a = ctx_.getAsArrayType(q)) return visit(a->getElementType());
    if (const auto* f = q->getAs<FunctionProtoType>()) {
      visit(f->getReturnType());
      for (auto p : f->param_types()) visit(p);
      return;
    }
    const auto* tag = q->getAsTagDecl();
    if (!tag) return;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(tag))
      for (const auto& a : spec->getTemplateArgs().asArray())
        argument(a);
    const auto* def = tag->getDefinition();
    if (!def || def->isInvalidDecl() || pork::library::systemDeclaration(*def)) return;
    std::ostringstream value;
    value << ctx_.getTypeSize(q) << '/' << ctx_.getTypeAlign(q);
    if (const auto* e = dyn_cast<EnumDecl>(def)) {
      value << ' ' << const_cast<EnumDecl*>(e)->getODRHash() << ' ' << e->getIntegerType().getAsString();
    } else if (const auto* r = dyn_cast<RecordDecl>(def)) {
      const auto& layout = ctx_.getASTRecordLayout(r);
      if (const auto* c = dyn_cast<CXXRecordDecl>(r)) {
        const auto* pattern = c->getTemplateInstantiationPattern();
        const auto* source = pattern && pattern->getDefinition() ? pattern->getDefinition() : c;
        value << ' ' << const_cast<CXXRecordDecl*>(source)->getODRHash();
        for (const auto& base : c->bases()) {
          const auto* b = base.getType()->getAsCXXRecordDecl();
          if (b) value << ' ' << (base.isVirtual() ? layout.getVBaseClassOffset(b) :
                                  layout.getBaseClassOffset(b)).getQuantity();
          visit(base.getType());
        }
      } else {
        value << ' ' << const_cast<RecordDecl*>(r)->getODRHash();
      }
      for (const auto* field : r->fields()) {
        value << ' ' << layout.getFieldOffset(field->getFieldIndex()) << ':'
              << field->getType().getCanonicalType().getAsString();
        visit(field->getType());
      }
    }
    entries_[q.getCanonicalType().getUnqualifiedType().getAsString()] = value.str();
  }
};
}
