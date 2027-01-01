#include "Intrinsics.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>

#include <map>
#include <string>
#include <vector>
#include <unordered_set>

namespace pork {

using namespace clang;

namespace {

const std::unordered_set<std::string_view>& intrinsics() {
  static const std::unordered_set<std::string_view> names = [] {
    std::unordered_set<std::string_view> out;
    std::string_view text = builtinIntrinsicsText();
    while (!text.empty()) {
      auto end = text.find('\n');
      std::string_view line = text.substr(0, end);
      text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
      while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) line.remove_suffix(1);
      if (line.empty() || line.front() == '#') continue;
      out.insert(line);
    }
    return out;
  }();
  return names;
}

// A header of clang's resource directory, where the intrinsics live.
bool resourceHeader(SourceLocation loc, const SourceManager& sm) {
  if (loc.isInvalid()) return false;
  std::string_view file = sm.getFilename(sm.getSpellingLoc(loc));
  return file.find("/lib/clang/") != std::string_view::npos && file.find("/include/") != std::string_view::npos;
}

bool takesPointer(const FunctionDecl& fd) {
  if (fd.getReturnType()->isPointerType()) return true;
  for (const ParmVarDecl* p : fd.parameters())
    if (p->getType()->isPointerType()) return true;
  return false;
}

}  // namespace

bool valueIntrinsic(std::string_view name) { return intrinsics().contains(name); }

std::optional<std::string> builtinModel(std::string_view builtin) {
  static const std::map<std::string, std::string, std::less<>> models = [] {
    std::map<std::string, std::string, std::less<>> out;
    std::string_view text = builtinModelsText();
    std::string name, body;
    while (!text.empty()) {
      auto end = text.find('\n');
      std::string_view line = text.substr(0, end);
      text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
      if (name.empty()) {
        if (line.starts_with("model ")) name = std::string(line.substr(6));
        continue;
      }
      if (line == "end") {
        out.emplace(std::move(name), std::move(body));
        name.clear();
        body.clear();
        continue;
      }
      (body += line) += '\n';
    }
    return out;
  }();
  if (auto it = models.find(builtin); it != models.end()) return it->second;
  return std::nullopt;
}

std::optional<std::optional<std::string>> intrinsicCall(const CallExpr& c, const ASTContext& ctx) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr) return std::nullopt;
  const SourceManager& sm = ctx.getSourceManager();
  std::string name = fd->getNameAsString();
  if (fd->getBuiltinID() != 0 && name.starts_with("__builtin_ia32_")) {
    // A macro intrinsic (`_mm_shuffle_epi32`) expands to its builtin,
    // written in the header's definition of the macro.
    if (SourceLocation loc = c.getBeginLoc(); loc.isMacroID() && resourceHeader(sm.getSpellingLoc(loc), sm)) {
      StringRef macro = Lexer::getImmediateMacroName(loc, sm, ctx.getLangOpts());
      if (valueIntrinsic(macro)) return std::optional<std::string>{};
      if (!macro.empty())
        return std::optional<std::string>{"calls the intrinsic '" + macro.str() +
                                          "', which is not a value operation: it reads or writes through a pointer, "
                                          "reads or writes processor state or leaves lanes undefined (STN-269)"};
    }
    return std::optional<std::string>{"calls the builtin '" + name +
                                      "' (write the intrinsic of <immintrin.h> that names it, STN-269)"};
  }
  // _mm_getcsr and the like are library builtins declared in the headers,
  // inside extern "C".
  if (!resourceHeader(fd->getLocation(), sm) || !fd->getDeclContext()->getRedeclContext()->isFileContext())
    return std::nullopt;
  if (valueIntrinsic(name)) return std::optional<std::string>{};
  if (auto unaligned = alignedIntrinsic(name))
    return std::optional<std::string>{
        "calls the intrinsic '" + name + "', which requires an aligned address, which is not known for a buffer's data" +
        (unaligned->empty() ? std::string() : " (write '" + *unaligned + "')") + " (STN-273)"};
  std::string why = takesPointer(*fd) ? "it reads or writes through a pointer, other than the loads and stores at a position in a buffer (STN-273) (STN-269)"
                    : fd->getReturnType()->isVectorType() ? "its result has undefined lanes (STN-269, STN-15)"
                                                          : "it reads or writes processor state (STN-269)";
  return std::optional<std::string>{"calls the intrinsic '" + name + "', which is not a value operation: " + why};
}

namespace {

struct MemoryTables {
  std::map<std::string, MemoryIntrinsic, std::less<>> unaligned;
  std::map<std::string, std::string, std::less<>> aligned;
};

const MemoryTables& memoryTables() {
  static const MemoryTables tables = [] {
    MemoryTables out;
    std::string_view text = intrinsicMemoryText();
    while (!text.empty()) {
      auto end = text.find('\n');
      std::string_view line = text.substr(0, end);
      text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
      if (line.empty() || line.starts_with('#')) continue;
      std::vector<std::string> w;
      for (std::size_t at = 0; at < line.size();) {
        std::size_t stop = line.find(' ', at);
        if (stop == std::string_view::npos) stop = line.size();
        if (stop > at) w.emplace_back(line.substr(at, stop - at));
        at = stop + 1;
      }
      if (w.size() == 3 && w[0] == "aligned") {
        out.aligned.emplace(w[1], w[2] == "-" ? std::string() : w[2]);
        continue;
      }
      if (w.size() != 5 || (w[0] != "load" && w[0] != "store")) continue;  // the list's test rejects these
      static const std::map<std::string, MemoryIntrinsic::Form, std::less<>> forms = {
          {"whole", MemoryIntrinsic::Form::whole},         {"low", MemoryIntrinsic::Form::low},
          {"high", MemoryIntrinsic::Form::high},           {"broadcast", MemoryIntrinsic::Form::broadcast},
          {"merge-low", MemoryIntrinsic::Form::mergeLow},  {"merge-high", MemoryIntrinsic::Form::mergeHigh}};
      auto form = forms.find(w[2]);
      if (form == forms.end()) continue;
      MemoryIntrinsic m;
      m.store = w[0] == "store";
      m.bytes = static_cast<unsigned>(std::stoul(w[1]));
      m.form = form->second;
      m.pointer = static_cast<unsigned>(std::stoul(w[3]));
      out.unaligned.emplace(w[4], m);
    }
    return out;
  }();
  return tables;
}

}  // namespace

std::optional<MemoryIntrinsic> memoryIntrinsic(std::string_view name) {
  const auto& t = memoryTables().unaligned;
  if (auto it = t.find(name); it != t.end()) return it->second;
  return std::nullopt;
}

std::optional<std::string> alignedIntrinsic(std::string_view name) {
  const auto& t = memoryTables().aligned;
  if (auto it = t.find(name); it != t.end()) return it->second;
  return std::nullopt;
}

}  // namespace pork
