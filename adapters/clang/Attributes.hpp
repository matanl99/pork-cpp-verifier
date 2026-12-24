// STN-251: attributes and pragmas that Stone does not know.
#pragma once
#include <clang/AST/Decl.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace clang {
class CompilerInstance;
}

namespace pork {

// A pragma written in the project's sources that is not on the list, where
// the preprocessor met it.
struct UnknownPragma {
  clang::SourceLocation at;
  std::string name;  // empty: an attribute the compiler ignored
  std::string where;  // file:line
  // An ignored attribute inside a function's declaration or body rejects
  // that function only (placeIgnoredAttributes).
  const clang::FunctionDecl* owner = nullptr;
  // One on another declaration outside a function (an enumerator, a
  // variable, a field, an alias, a type) rejects the functions that use it.
  const clang::Decl* on = nullptr;
  // One on a local declaration of another function (`void g() { [[x]] int
  // f(int); }`) rejects that function too: it is f's attribute.
  const clang::FunctionDecl* declares = nullptr;
};

// The first attribute not on the list that is written in the project's
// sources on fd, its parameters, its locals, its statements, the types and
// variables it uses, or fd's class.
std::optional<std::string> unknownAttribute(const clang::FunctionDecl& fd,
                                            const std::vector<UnknownPragma>& ignored = {});

// The first pragma not on the list that comes before the end of fd's
// definition in the unit.
std::optional<std::string> unknownPragma(const clang::FunctionDecl& fd, const std::vector<UnknownPragma>& pragmas);

// Records, in out with an empty name, each attribute in the project's
// sources that the compiler ignores (unknown to it, or on the wrong kind of
// declaration): another compiler may not ignore it.
void watchIgnoredAttributes(clang::CompilerInstance& ci, std::vector<UnknownPragma>& out);

// The functions declared in the unit, without their body, that a
// declaration here gives an attribute Stone does not know, or an ignored
// one: usr -> reason. The definition in another unit is rejected with it.
std::map<std::string, std::string> declarationAttributes(clang::ASTContext& ctx,
                                                         const std::vector<UnknownPragma>& ignored);

// Finds, for each ignored attribute, the function whose declaration or body
// holds it.
void placeIgnoredAttributes(clang::ASTContext& ctx, std::vector<UnknownPragma>& ignored);

// Collects the unit's pragmas that are not on the list.
class PragmaWatch : public clang::PPCallbacks {
 public:
  PragmaWatch(const clang::SourceManager& sm, const clang::Preprocessor& pp, bool openmp,
              std::vector<UnknownPragma>& out)
      : sm_(sm), pp_(pp), openmp_(openmp), out_(out) {}
  void PragmaDirective(clang::SourceLocation loc, clang::PragmaIntroducerKind introducer) override;

 private:
  const clang::SourceManager& sm_;
  const clang::Preprocessor& pp_;
  bool openmp_;
  std::vector<UnknownPragma>& out_;
};

// The name the list uses for a pragma, from the text after `pragma` (or
// inside `_Pragma("...")`): its first word, or two when the first is a
// namespace such as clang, GCC, STDC or omp.
std::string pragmaName(std::string_view text);

bool knownAttribute(std::string_view name);
bool knownPragma(std::string_view name);

}  // namespace pork
