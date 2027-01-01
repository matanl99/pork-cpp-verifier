// STN-251: an attribute or pragma that Stone does not know rejects the
// function. The list of known ones is data (summaries/attributes.txt); what
// is not on it may change what the compiler does with the code, and Stone
// does not check it.
#include "Attributes.hpp"
#include "LocalCheck.hpp"
#include "LibraryOrigin.hpp"
#include "VectorTypes.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/DiagnosticIDs.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Lex/Lexer.h>
#include <llvm/ADT/SmallPtrSet.h>

#include <algorithm>
#include <cctype>
#include <set>

using namespace clang;

namespace pork {

std::string_view builtinAttributesText();  // generated from summaries/attributes.txt

namespace {

struct Known {
  std::set<std::string, std::less<>> attributes;
  std::set<std::string, std::less<>> pragmas;
};

const Known& known() {
  static const Known k = [] {
    Known out;
    std::string_view text = builtinAttributesText();
    while (!text.empty()) {
      auto end = text.find('\n');
      std::string_view line = text.substr(0, end);
      text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
      while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
      if (line.empty() || line.front() == '#') continue;
      if (line.starts_with("attribute ")) out.attributes.emplace(line.substr(10));
      else if (line.starts_with("pragma ")) out.pragmas.emplace(line.substr(7));
    }
    return out;
  }();
  return k;
}

// The name the list and the reason use: the normalized name with its scope
// (`gnu::cold` for `__attribute__((cold))`), a keyword by its spelling.
std::string attributeName(const Attr& a) {
  if (a.isKeywordAttribute() || a.getAttrName() == nullptr) {
    if (isa<AsmLabelAttr>(a)) return "asm";
    return a.getSpelling();
  }
  std::string name = a.getNormalizedFullName();
  // `__attribute__((cold))` is `gnu::cold`, as with the scope written.
  if (a.isGNUAttribute() && name.find("::") == std::string::npos) name = "gnu::" + name;
  return name;
}

struct Walk {
  explicit Walk(ASTContext& c) : ctx(c) {}
  ASTContext& ctx;
  const SourceManager& sm = ctx.getSourceManager();
  llvm::SmallPtrSet<const void*, 32> seen;
  std::optional<std::string> found;
  std::map<const Decl*, std::string> ignoredOn;  // canonical declaration: where the ignored attribute is

  void ignoredAttribute(const Decl& d) {
    if (found || ignoredOn.empty()) return;
    // An instance carries what its pattern carries.
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&d); spec != nullptr && !spec->isExplicitSpecialization()) {
      llvm::PointerUnion<ClassTemplateDecl*, ClassTemplatePartialSpecializationDecl*> from =
          spec->getSpecializedTemplateOrPartial();
      if (const auto* t = from.dyn_cast<ClassTemplateDecl*>()) ignoredAttribute(*t->getTemplatedDecl());
      else if (const auto* ps = from.dyn_cast<ClassTemplatePartialSpecializationDecl*>()) ignoredAttribute(*ps);
      if (found) return;
    }
    if (const auto* rd = dyn_cast<CXXRecordDecl>(&d))
      if (const CXXRecordDecl* pattern = rd->getTemplateInstantiationPattern(); pattern != nullptr && pattern != rd) {
        ignoredAttribute(*pattern);
        if (found) return;
      }
    if (const auto* f = dyn_cast<FieldDecl>(&d))
      if (const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent()))
        if (const CXXRecordDecl* pattern = rd->getTemplateInstantiationPattern(); pattern != nullptr && pattern != rd)
          for (const FieldDecl* pf : pattern->fields())
            if (pf->getFieldIndex() == f->getFieldIndex()) {
              ignoredAttribute(*pf);
              if (found) return;
            }
    if (const auto* v = dyn_cast<VarDecl>(&d))
      if (const VarDecl* pattern = v->getTemplateInstantiationPattern(); pattern != nullptr && pattern != v) {
        ignoredAttribute(*pattern);
        if (found) return;
      }
    if (const auto* fd = dyn_cast<FunctionDecl>(&d))
      if (const FunctionDecl* pattern = fd->getTemplateInstantiationPattern(); pattern != nullptr && pattern != fd) {
        ignoredAttribute(*pattern);
        if (found) return;
      }
    if (auto it = ignoredOn.find(d.getCanonicalDecl()); it != ignoredOn.end()) {
      std::string on;
      if (const auto* nd = dyn_cast<NamedDecl>(&d);
          nd != nullptr && nd->getDeclName().isIdentifier() && !nd->getName().empty())
        on = " on '" + nd->getNameAsString() + "'";
      found = "an attribute at " + it->second + that + on + " (STN-251)";
    }
  }
  static constexpr const char* that = " that the compiler ignores";

  bool system(SourceLocation at) const { return at.isValid() && pork::library::systemLocation(sm, sm.getExpansionLoc(at)); }

  void attrs(const Decl& d, const char* what) {
    if (found || system(d.getLocation())) return;
    ignoredAttribute(d);
    if (found) return;
    for (const Attr* a : d.attrs()) {
      if (a->isImplicit() || a->isInherited() || system(a->getLocation())) continue;
      std::string name = attributeName(*a);
      if (knownAttribute(name)) continue;
      std::string on = what;
      if (const auto* nd = dyn_cast<NamedDecl>(&d);
          nd != nullptr && nd->getDeclName().isIdentifier() && !nd->getName().empty())
        on += " '" + nd->getNameAsString() + "'";
      found = "attribute '" + name + "' on " + on + " is not one Stone knows (STN-251)";
      return;
    }
  }

  void attr(const Attr& a, const char* what) {
    if (found || a.isImplicit() || system(a.getLocation())) return;
    std::string name = attributeName(a);
    if (!knownAttribute(name))
      found = "attribute '" + name + "' on " + what + " is not one Stone knows (STN-251)";
  }

  void record(const RecordDecl& rd) {
    const RecordDecl* def = rd.getDefinition();
    if (def == nullptr || found || system(def->getLocation()) || !seen.insert(def).second) return;
    attrs(*def, "the type");
    for (const FieldDecl* f : def->fields()) {
      attrs(*f, "the field");
      type(f->getType());
    }
    if (const auto* cxx = dyn_cast<CXXRecordDecl>(def))
      for (const CXXBaseSpecifier& b : cxx->bases()) type(b.getType());
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(def))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
        if (a.getKind() == TemplateArgument::Type) type(a.getAsType());
  }

  void type(QualType t) {
    if (found || t.isNull() || !seen.insert(t.getAsOpaquePtr()).second) return;
    const Type* ty = t.getTypePtr();
    if (const auto* at = dyn_cast<AttributedType>(ty)) {
      if (const Attr* a = at->getAttr()) attr(*a, "a type");
    }
    if (const auto* td = dyn_cast<TypedefType>(ty)) {
      const TypedefNameDecl* d = td->getDecl();
      attrs(*d, "the alias");
      if (!system(d->getLocation())) type(d->getUnderlyingType());
    }
    if (const auto* ts = dyn_cast<TemplateSpecializationType>(ty))
      for (const TemplateArgument& a : ts->template_arguments())
        if (a.getKind() == TemplateArgument::Type) type(a.getAsType());
    // vector_size and ext_vector_type leave no attribute: they make a
    // vector type, which is what the attribute names.
    if (isa<VectorType>(ty) && !found) {
      // STN-269: a supported vector type is a value type.
      if (!vectorReason(*cast<VectorType>(ty), ctx)) return;
      std::string name = isa<ExtVectorType>(ty) ? "clang::ext_vector_type" : "gnu::vector_size";
      if (!knownAttribute(name)) found = "attribute '" + name + "' on a type is not one Stone knows (STN-251)";
      return;
    }
    QualType next = t.getSingleStepDesugaredType(ctx);
    if (next != t) return type(next);
    if (ty->isPointerType() || ty->isReferenceType() || ty->isMemberPointerType()) type(ty->getPointeeType());
    if (const auto* a = ctx.getAsArrayType(t)) type(a->getElementType());
    if (const auto* fn = ty->getAs<FunctionProtoType>()) {
      type(fn->getReturnType());
      for (QualType p : fn->param_types()) type(p);
    }
    if (const auto* tag = ty->getAsTagDecl()) {
      if (const auto* rd = dyn_cast<RecordDecl>(tag)) record(*rd);
      else if (const auto* ed = dyn_cast<EnumDecl>(tag); ed != nullptr && seen.insert(ed).second)
        attrs(*ed, "the enum");
    }
  }

  void var(const VarDecl& v, const char* what) {
    if (!seen.insert(&v).second) return;
    attrs(v, what);
    type(v.getType());
  }

  void body(const Stmt* s) {
    if (s == nullptr || found) return;
    if (const auto* as = dyn_cast<AttributedStmt>(s))
      for (const Attr* a : as->getAttrs()) attr(*a, "a statement");
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls()) {
        if (const auto* v = dyn_cast<VarDecl>(d)) var(*v, "the variable");
        else if (const auto* td = dyn_cast<TypedefNameDecl>(d)) {
          attrs(*td, "the alias");
          type(td->getUnderlyingType());
        }
        else if (const auto* rd = dyn_cast<RecordDecl>(d)) record(*rd);
      }
    if (const auto* e = dyn_cast<Expr>(s)) type(e->getType());
    if (const auto* c = dyn_cast<ExplicitCastExpr>(s)) type(c->getTypeAsWritten());
    // sizeof(T), alignof(T): a type the function uses (STN-251).
    if (const auto* u = dyn_cast<UnaryExprOrTypeTraitExpr>(s); u != nullptr && u->isArgumentType())
      type(u->getArgumentType());
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) {
      if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v != nullptr && !v->isLocalVarDeclOrParm())
        var(*v, "the variable");
      if (const auto* ec = dyn_cast<EnumConstantDecl>(d->getDecl())) attrs(*ec, "the enumerator");
    }
    if (const auto* m = dyn_cast<MemberExpr>(s)) ignoredAttribute(*m->getMemberDecl());
    if (const auto* l = dyn_cast<LambdaExpr>(s)) {
      if (const CXXMethodDecl* call = l->getCallOperator()) {
        attrs(*call, "the lambda");
        for (const ParmVarDecl* p : call->parameters()) var(*p, "the parameter");
      }
      body(l->getBody());
      return;
    }
    for (const Stmt* child : s->children()) body(child);
  }
};

}  // namespace

bool knownAttribute(std::string_view name) { return known().attributes.contains(name); }
bool knownPragma(std::string_view name) { return known().pragmas.contains(name); }

std::optional<std::string> unknownAttribute(const FunctionDecl& fd, const std::vector<UnknownPragma>& ignored) {
  Walk w{fd.getASTContext()};
  for (const UnknownPragma& p : ignored)
    if (p.name.empty() && p.on != nullptr) w.ignoredOn.try_emplace(p.on->getCanonicalDecl(), p.where);
  for (const FunctionDecl* r : fd.redecls()) {
    w.attrs(*r, "the function");
    w.type(r->getReturnType());
    for (const ParmVarDecl* p : r->parameters()) w.var(*p, "the parameter");
  }
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd)) w.record(*md->getParent());
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const CXXCtorInitializer* init : ctor->inits()) w.body(init->getInit());
  w.body(fd.getBody());
  return w.found;
}

std::map<std::string, std::string> declarationAttributes(ASTContext& ctx, const std::vector<UnknownPragma>& ignored) {
  struct Finder : DynamicRecursiveASTVisitor {
    ASTContext& ctx;
    const std::vector<UnknownPragma>& ignored;
    std::map<std::string, std::string> out;
    Finder(ASTContext& c, const std::vector<UnknownPragma>& i) : ctx(c), ignored(i) {}
    bool VisitFunctionDecl(FunctionDecl* fd) override {
      if (fd->isThisDeclarationADefinition() || fd->isImplicit() ||
          pork::library::systemCodeAt(*fd, ctx.getSourceManager().getExpansionLoc(fd->getLocation())))
        return true;
      Walk w{ctx};
      w.attrs(*fd, "the function");
      w.type(fd->getType());
      for (const ParmVarDecl* p : fd->parameters()) w.var(*p, "the parameter");
      std::optional<std::string> reason = w.found;
      for (const UnknownPragma& p : ignored)
        if (!reason && p.name.empty() && (p.owner == fd || p.declares == fd))
          reason = "an attribute at " + p.where + " that the compiler ignores (STN-251)";
      if (reason) out.try_emplace(usrOf(*fd), "a declaration at " + where(*fd) + ": " + *reason);
      return true;
    }
    std::string where(const FunctionDecl& fd) const {
      PresumedLoc p = ctx.getSourceManager().getPresumedLoc(ctx.getSourceManager().getExpansionLoc(fd.getLocation()));
      return p.isValid() ? std::string(p.getFilename()) + ":" + std::to_string(p.getLine()) : std::string("?");
    }
  } finder(ctx, ignored);
  finder.TraverseDecl(ctx.getTranslationUnitDecl());
  return std::move(finder.out);
}

std::optional<std::string> unknownPragma(const FunctionDecl& fd, const std::vector<UnknownPragma>& pragmas) {
  const SourceManager& sm = fd.getASTContext().getSourceManager();
  const FunctionDecl* def = nullptr;
  if (!fd.hasBody(def) || def == nullptr) return std::nullopt;
  // An instance of a template takes the pattern's place in the unit, and is
  // made at the end of it: compare with the pattern, and also reject when the
  // pragma comes before the point of instantiation.
  SourceLocation end = sm.getExpansionLoc(def->getEndLoc());
  const FunctionDecl* pattern = fd.getTemplateInstantiationPattern();
  for (const UnknownPragma& p : pragmas) {
    if (p.on != nullptr) continue;  // unknownAttribute: the functions that use it
    if (p.owner != nullptr) {
      if (p.owner->getCanonicalDecl() == fd.getCanonicalDecl() ||
          (pattern != nullptr && p.owner->getCanonicalDecl() == pattern->getCanonicalDecl()))
        return "an attribute at " + p.where + " that the compiler ignores (STN-251)";
      if (p.declares != nullptr && (p.declares->getCanonicalDecl() == fd.getCanonicalDecl() ||
                                    (pattern != nullptr && p.declares->getCanonicalDecl() == pattern->getCanonicalDecl())))
        return "an attribute at " + p.where + " on a local declaration of it that the compiler ignores (STN-251)";
      continue;
    }
    bool before = sm.isBeforeInTranslationUnit(p.at, end);
    if (!before && fd.isTemplateInstantiation()) before = true;
    if (!before) continue;
    if (p.name.empty()) return "an attribute at " + p.where + " that the compiler ignores (STN-251)";
    return "#pragma " + p.name + " at " + p.where + " is not one Stone knows (STN-251)";
  }
  return std::nullopt;
}

void placeIgnoredAttributes(ASTContext& ctx, std::vector<UnknownPragma>& ignored) {
  if (std::ranges::none_of(ignored, [](const UnknownPragma& p) { return p.name.empty(); })) return;
  struct Finder : DynamicRecursiveASTVisitor {
    const SourceManager& sm;
    std::vector<UnknownPragma>& ignored;
    Finder(const SourceManager& s, std::vector<UnknownPragma>& i) : sm(s), ignored(i) {}
    bool VisitFunctionDecl(FunctionDecl* fd) override {
      // What follows its name: in `int f(int), g [[x]] (int), h(int);`
      // the attribute is g's, though h's text starts at `int`.
      SourceRange r(sm.getExpansionLoc(fd->getLocation()), sm.getExpansionLoc(fd->getEndLoc()));
      if (r.isInvalid()) return true;
      // Written by one macro use: every position is the use's, so which
      // one holds it is not known here (placeIgnoredAttributes gives it to
      // each declaration of the use).
      if (fd->getLocation().isMacroID() && r.getBegin() == r.getEnd() && !fd->doesThisDeclarationHaveABody())
        return true;
      for (UnknownPragma& p : ignored)
        // The innermost: a lambda's operator() lies inside its function, and
        // is visited after it.
        if (p.name.empty() && !sm.isBeforeInTranslationUnit(p.at, r.getBegin()) &&
            !sm.isBeforeInTranslationUnit(r.getEnd(), p.at) &&
            (p.owner == nullptr || !isa<CXXMethodDecl>(fd) || !cast<CXXMethodDecl>(fd)->getParent()->isLambda()))
          p.owner = fd;
      return true;
    }
  } finder(ctx.getSourceManager(), ignored);
  finder.TraverseDecl(ctx.getTranslationUnitDecl());
  // An attribute written in the [[...]] spelling first (or last) on a
  // function declaration lies outside the declaration's range. It belongs
  // to the declaration it is next to: nothing but the attribute itself
  // between them (no `;`, `{` or `}`). Otherwise it stays a position, which
  // rejects the functions after it.
  struct Decls : DynamicRecursiveASTVisitor {
    std::vector<const FunctionDecl*> all;
    std::vector<const Decl*> others;  // outside functions: enumerators, variables, fields, aliases, types
    bool VisitFunctionDecl(FunctionDecl* fd) override {
      if (!fd->isImplicit()) all.push_back(fd);
      return true;
    }
    bool VisitDecl(Decl* d) override {
      if (d->isImplicit() || d->getParentFunctionOrMethod() != nullptr || isa<ParmVarDecl>(d) ||
          !isa<EnumConstantDecl, VarDecl, FieldDecl, TypedefNameDecl, TagDecl>(d))
        return true;
      // An instance lies where its pattern does: the pattern is the one.
      for (const DeclContext* dc = isa<TagDecl>(d) ? cast<DeclContext>(d) : d->getDeclContext(); dc != nullptr;
           dc = dc->getParent())
        if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(dc);
            spec != nullptr && !spec->isExplicitSpecialization() && !isa<ClassTemplatePartialSpecializationDecl>(spec))
          return true;
      others.push_back(d);
      return true;
    }
  } decls;
  decls.TraverseDecl(ctx.getTranslationUnitDecl());
  const SourceManager& sm = ctx.getSourceManager();
  // No `;`, `{` or `}` token between: comments do not count.
  auto onlyAttribute = [&](SourceLocation from, SourceLocation to) {
    if (sm.getFileID(from) != sm.getFileID(to) || sm.isBeforeInTranslationUnit(to, from)) return false;
    bool invalid = false;
    const char* a = sm.getCharacterData(from, &invalid);
    if (invalid) return false;
    const char* b = sm.getCharacterData(to, &invalid);
    if (invalid || b < a || b - a > 400) return false;
    llvm::StringRef buffer = sm.getBufferData(sm.getFileID(from), &invalid);
    if (invalid) return false;
    Lexer lex(sm.getLocForStartOfFile(sm.getFileID(from)), ctx.getLangOpts(), buffer.begin(), a, buffer.end());
    for (Token t;;) {
      lex.LexFromRawLexer(t);
      if (t.is(tok::eof) || !sm.isBeforeInTranslationUnit(t.getLocation(), to)) return true;
      if (t.isOneOf(tok::semi, tok::l_brace, tok::r_brace)) return false;
    }
  };
  // The declaration an attribute belongs to: the innermost that holds it;
  // else the one it follows (`A [[x]], B` is A's, as `int f(int) [[x]];`
  // is f's); else the one it precedes (`[[x]] int f(int);`).
  auto range = [&](const Decl& d) {
    return std::pair{sm.getExpansionLoc(d.getBeginLoc()), sm.getExpansionLoc(d.getEndLoc())};
  };
  // The declarations an attribute belongs to: the innermost that holds
  // it; else the one it directly follows (`A [[x]], B` is A's, as
  // `int f(int) [[x]];` is f's, and `int f(int), g(int) [[x]];` is g's);
  // else every one it directly precedes: one written first appertains to
  // each entity of the declaration (`[[x]] int f(int), g(int);`,
  // [dcl.pre]).
  auto belongs = [&](const UnknownPragma& p, const std::vector<const Decl*>& candidates) {
    // Declarations written by the macro use the attribute comes from: each
    // of them (which one holds it is not known at the use).
    std::vector<const Decl*> used;
    for (const Decl* d : candidates)
      if (d->getLocation().isMacroID()) {
        auto [b, e] = range(*d);
        if (b.isValid() && e.isValid() && !sm.isBeforeInTranslationUnit(p.at, b) && !sm.isBeforeInTranslationUnit(e, p.at) &&
            sm.getExpansionLoc(d->getLocation()) == p.at)
          used.push_back(d);
      }
    if (!used.empty()) return used;
    const Decl* inside = nullptr;
    // Those it follows, nearest last; several when one macro use wrote
    // them all (their ends are the use's), as `TWO(f, g) [[x]];`, whose
    // last one is not known at the use.
    std::vector<const Decl*> after;
    std::vector<const Decl*> before;
    SourceLocation first;
    for (const Decl* d : candidates) {
      auto [b, e] = range(*d);
      if (b.isInvalid() || e.isInvalid()) continue;
      // A declarator holds what follows its name: in `int f(int) [[x]],
      // g(int);` the attribute is f's, though g's text starts at `int`.
      SourceLocation from = isa<DeclaratorDecl>(d) ? sm.getExpansionLoc(d->getLocation()) : b;
      // In the specifiers before the name (`int [[x]] f(int), g(int);`):
      // they are every declarator's, as an attribute written first.
      bool specifiers = from != b && !sm.isBeforeInTranslationUnit(p.at, b) && sm.isBeforeInTranslationUnit(p.at, from);
      if (specifiers) {
        if (before.empty() || sm.isBeforeInTranslationUnit(b, first)) {
          before = {d};
          first = b;
        } else if (b == first) {
          before.push_back(d);
        }
      } else if (!sm.isBeforeInTranslationUnit(p.at, from) && !sm.isBeforeInTranslationUnit(e, p.at)) {
        if (inside == nullptr || sm.isBeforeInTranslationUnit(range(*inside).first, b)) inside = d;
      } else if (sm.isBeforeInTranslationUnit(e, p.at) && onlyAttribute(e, p.at)) {
        if (after.empty() || sm.isBeforeInTranslationUnit(range(*after.front()).second, e)) after = {d};
        else if (range(*after.front()).second == e) after.push_back(d);
      } else if (sm.isBeforeInTranslationUnit(p.at, b) && onlyAttribute(p.at, b)) {
        if (before.empty() || sm.isBeforeInTranslationUnit(b, first)) {
          before = {d};
          first = b;
        } else if (b == first) {
          before.push_back(d);
        }
      }
    }
    // One it follows or precedes inside the one that holds it (`enum E {
    // A [[x]], B }`) is the nearer.
    // Nested in it, not next to it in one declaration (`int a = 1, b
    // [[x]] = 2;`: a's text lies inside b's, but a is not in b).
    auto within = [&](const Decl* in, const Decl* d) {
      const auto* dc = dyn_cast<DeclContext>(in);
      if (dc == nullptr || in == d) return false;
      for (const DeclContext* c = d->getDeclContext(); c != nullptr; c = c->getParent())
        if (c == dc) return true;
      return false;
    };
    if (inside != nullptr) std::erase_if(after, [&](const Decl* d) { return !within(inside, d); });
    if (inside != nullptr)
      std::erase_if(before, [&](const Decl* d) { return !within(inside, d); });
    if (!after.empty()) return after;
    if (!before.empty()) return before;
    if (inside != nullptr) return std::vector<const Decl*>{inside};
    return std::vector<const Decl*>{};
  };
  // An attribute in a body that belongs to a local declaration of a
  // function is also that function's.
  std::vector<const Decl*> locals;
  for (const FunctionDecl* fd : decls.all)
    if (fd->isLocalExternDecl()) locals.push_back(fd);
  std::vector<UnknownPragma> more;
  for (UnknownPragma& p : ignored) {
    if (!p.name.empty() || p.owner == nullptr) continue;
    std::vector<const Decl*> to = belongs(p, locals);
    std::erase(to, static_cast<const Decl*>(p.owner));
    for (std::size_t k = 0; k < to.size(); ++k) {
      if (k == 0) {
        p.declares = cast<FunctionDecl>(to[k]);
      } else {
        UnknownPragma q = p;
        q.declares = cast<FunctionDecl>(to[k]);
        more.push_back(q);
      }
    }
  }
  std::vector<const Decl*> outside(decls.others.begin(), decls.others.end());
  for (const FunctionDecl* fd : decls.all)
    if (!fd->isLocalExternDecl()) outside.push_back(fd);
  for (UnknownPragma& p : ignored) {
    if (!p.name.empty() || p.owner != nullptr) continue;
    std::vector<const Decl*> to = belongs(p, outside);
    for (std::size_t k = 0; k < to.size(); ++k) {
      UnknownPragma q = p;
      if (const auto* fd = dyn_cast<FunctionDecl>(to[k])) q.owner = fd;
      else q.on = to[k];
      if (k == 0) p = q;
      else more.push_back(q);
    }
  }
  for (UnknownPragma& q : more) ignored.push_back(std::move(q));
}

std::string pragmaName(std::string_view text) {
  auto word = [&]() {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    std::size_t n = 0;
    while (n < text.size() && (std::isalnum(static_cast<unsigned char>(text[n])) || text[n] == '_')) ++n;
    std::string w(text.substr(0, n));
    text.remove_prefix(n);
    return w;
  };
  std::string first = word();
  if (first == "clang" || first == "GCC" || first == "STDC" || first == "omp" || first == "acc") {
    std::string second = word();
    if (!second.empty()) return first + " " + second;
  }
  return first;
}

void PragmaWatch::PragmaDirective(SourceLocation loc, PragmaIntroducerKind introducer) {
  SourceLocation at = sm_.getExpansionLoc(loc);
  if (at.isInvalid() || pork::library::systemLocation(sm_, at)) return;
  std::string_view text;
  // The lexer the preprocessor reads the pragma from stands at its text:
  // after `pragma` in the file, at the start of the destringified
  // `_Pragma("...")`, also one that a macro builds (`_Pragma(#x)`).
  // Every PreprocessorLexer is a Lexer; `__pragma` is read from tokens.
  if (const auto* lexer = static_cast<const Lexer*>(pp_.getCurrentLexer());
      lexer != nullptr && introducer != PIK___pragma) {
    const char* from = lexer->getBufferLocation();
    llvm::StringRef buffer = lexer->getBuffer();
    if (from >= buffer.begin() && from <= buffer.end()) text = std::string_view(from, buffer.end() - from);
  }
  if (text.empty()) {
    // `__pragma(x)` comes as tokens: read the source after the keyword.
    SourceLocation spelling = sm_.getSpellingLoc(loc);
    bool invalid = false;
    const char* data = sm_.getCharacterData(spelling, &invalid);
    llvm::StringRef buffer = sm_.getBufferData(sm_.getFileID(spelling), &invalid);
    if (invalid || data == nullptr) return;
    text = std::string_view(data, buffer.end() - data);
    std::string_view keyword = introducer == PIK___pragma ? "__pragma" : introducer == PIK__Pragma ? "_Pragma" : "pragma";
    auto key = text.find(keyword);
    if (key == std::string_view::npos) return;
    text.remove_prefix(key + keyword.size());
    while (!text.empty() && (text.front() == ' ' || text.front() == '(' || text.front() == '"')) text.remove_prefix(1);
  }
  text = text.substr(0, std::min(text.find('\n'), std::size_t(200)));
  std::string name = pragmaName(text);
  // Without -fopenmp the compiler ignores an OpenMP pragma.
  if ((name == "omp" || name.starts_with("omp ")) && !openmp_) return;
  // A diagnostic pragma that silences the warnings for ignored attributes
  // would hide them from watchIgnoredAttributes.
  bool hides = false;
  if (name == "clang diagnostic" || name == "GCC diagnostic") {
    std::string_view rest = text;
    std::string kind = pragmaName(rest.substr(rest.find("diagnostic") + 10));
    hides = kind == "ignored" &&
            (rest.find("attributes") != std::string_view::npos || rest.find("everything") != std::string_view::npos);
  }
  if (knownPragma(name) && !hides) return;
  if (hides) name += " ignored";
  PresumedLoc p = sm_.getPresumedLoc(at);
  std::string where = p.isValid() ? std::string(p.getFilename()) + ":" + std::to_string(p.getLine()) : std::string();
  out_.push_back({at, name.empty() ? "(empty)" : name, where});
}

namespace {

// Records each attribute that the compiler ignores, and passes on what the
// unit would have shown without it.
class IgnoredAttributes : public DiagnosticConsumer {
 public:
  IgnoredAttributes(DiagnosticConsumer* next, std::unique_ptr<DiagnosticConsumer> owned, std::set<unsigned> watched,
                    std::set<unsigned> silent, std::vector<UnknownPragma>& out)
      : next_(next), owned_(std::move(owned)), watched_(std::move(watched)), silent_(std::move(silent)), out_(out) {}
  void BeginSourceFile(const LangOptions& lo, const Preprocessor* pp) override { next_->BeginSourceFile(lo, pp); }
  void EndSourceFile() override { next_->EndSourceFile(); }
  bool IncludeInDiagnosticCounts() const override { return next_->IncludeInDiagnosticCounts(); }
  void HandleDiagnostic(DiagnosticsEngine::Level level, const Diagnostic& info) override {
    const unsigned id = info.getID();
    if (watched_.contains(id) && info.hasSourceManager() && info.getLocation().isValid()) {
      const SourceManager& sm = info.getSourceManager();
      SourceLocation at = sm.getExpansionLoc(info.getLocation());
      if (!pork::library::systemLocation(sm, at)) {
        PresumedLoc p = sm.getPresumedLoc(at);
        std::string where = p.isValid() ? std::string(p.getFilename()) + ":" + std::to_string(p.getLine()) : "";
        out_.push_back({at, "", where});
      }
    }
    // Only the remark made here: a pragma (the annotation header's) may
    // have raised the warning to an error at this place.
    if (level == DiagnosticsEngine::Remark && silent_.contains(id)) return;
    DiagnosticConsumer::HandleDiagnostic(level, info);
    next_->HandleDiagnostic(level, info);
  }

 private:
  DiagnosticConsumer* next_;
  std::unique_ptr<DiagnosticConsumer> owned_;
  std::set<unsigned> watched_;
  std::set<unsigned> silent_;
  std::vector<UnknownPragma>& out_;
};

}  // namespace

void watchIgnoredAttributes(CompilerInstance& ci, std::vector<UnknownPragma>& out) {
  DiagnosticsEngine& diags = ci.getDiagnostics();
  std::set<unsigned> watched, silent;
  for (const char* group : {"unknown-attributes", "ignored-attributes"}) {
    llvm::SmallVector<diag::kind, 64> ids;
    if (diags.getDiagnosticIDs()->getDiagnosticsInGroup(diag::Flavor::WarningOrError, group, ids)) continue;
    for (diag::kind id : ids) {
      watched.insert(id);
      // A warning the unit does not show is made a remark, which -Werror
      // leaves alone, and is not passed on.
      if (diags.getDiagnosticLevel(id, SourceLocation()) == DiagnosticsEngine::Ignored) {
        diags.setSeverity(id, diag::Severity::Remark, SourceLocation());
        silent.insert(id);
      }
    }
  }
  DiagnosticConsumer* next = diags.getClient();
  std::unique_ptr<DiagnosticConsumer> owned = diags.ownsClient() ? diags.takeClient() : nullptr;
  diags.setClient(new IgnoredAttributes(next, std::move(owned), std::move(watched), std::move(silent), out),
                  /*ShouldOwnClient=*/true);
}

}  // namespace pork
