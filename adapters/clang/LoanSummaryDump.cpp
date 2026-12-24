#include "LoanSummaryDump.hpp"

#include <clang/AST/DeclCXX.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

namespace pork::loancheck {

using namespace clang;

namespace {

// The function a lambda's call operator is written in, or nullptr.
const FunctionDecl* lambdaHome(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || !md->getParent()->isLambda()) return nullptr;
  for (const DeclContext* dc = md->getParent()->getDeclContext(); dc != nullptr; dc = dc->getParent())
    if (const auto* f = dyn_cast<FunctionDecl>(dc)) return f;
  return nullptr;
}

// A field: its name, or for a field of a lambda's closure the variable it
// captures.
std::string fieldText(const FieldDecl& f) {
  if (const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent()); rd != nullptr && rd->isLambda()) {
    llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
    FieldDecl* thisField = nullptr;
    rd->getCaptureFields(fields, thisField);
    if (&f == thisField) return "this";
    for (const auto& [v, fd] : fields)
      if (fd == &f) return v->getNameAsString();
  }
  return f.getNameAsString();
}

std::string pathText(const Path& path) {
  std::string s;
  for (const FieldDecl* f : path) s += f != nullptr ? "." + fieldText(*f) : "[*]";
  return s;
}

// Place `slot` of fd: 0 the object (for a lambda, its closure), i+1
// parameter i.
std::string slotText(const FunctionDecl& fd, unsigned slot) {
  if (slot == 0) {
    if (lambdaHome(fd) != nullptr) return "(closure)";
    return "*this";
  }
  if (slot - 1 < fd.getNumParams()) {
    std::string n = fd.getParamDecl(slot - 1)->getNameAsString();
    return n.empty() ? "parameter " + std::to_string(slot) : n;
  }
  return "slot " + std::to_string(slot);
}

std::string keepsText(unsigned char bits) {
  std::string s;
  auto add = [&](unsigned char bit, const char* name) {
    if ((bits & bit) == 0) return;
    s += s.empty() ? " (keeps " : ", ";
    s += name;
  };
  add(kKeepsPointees, "pointees");
  add(kKeepsAddresses, "addresses");
  add(kKeepsPositions, "positions");
  return s.empty() ? s : s + ")";
}

// The name of a root's declaration; a capture field of a closure by the
// variable it captures.
std::string declText(const Decl* d) {
  if (const auto* f = dyn_cast_or_null<FieldDecl>(d)) return fieldText(*f);
  if (const auto* nd = dyn_cast_or_null<NamedDecl>(d)) return nd->getNameAsString();
  return "?";
}

std::string placeText(const Place& p) {
  std::string s;
  const auto* nd = dyn_cast_or_null<NamedDecl>(p.root.decl);
  const bool capture = isa_and_nonnull<FieldDecl>(p.root.decl);
  switch (p.root.kind) {
    case Root::object: s = nd != nullptr ? declText(nd) : "an object"; break;
    case Root::referent:
      if (p.root == kOutside) s = "(outside)";
      else if (capture && !p.root.held) s = declText(p.root.decl) + " (captured by reference)";
      else s = std::string(p.root.held ? "what " : "*") + declText(p.root.decl) + (p.root.held ? " holds" : "");
      break;
    case Root::self: s = "*this"; break;
    case Root::temporary:
    case Root::extended: s = "(a temporary)"; break;
    case Root::staticStorage: s = nd != nullptr ? nd->getNameAsString() : "(static storage)"; break;
    case Root::shared:
      s = "(behind std::shared_ptr<" + (p.root.type != nullptr ? QualType(p.root.type, 0).getAsString() : "T") + ">)";
      break;
  }
  s += pathText(p.path);
  for (unsigned i = 0; i < p.extra && i < kMaxExtra; ++i) s += "[*]";
  if (p.extra >= kMaxExtra) s += "...";
  return s;
}

std::string retText(const FunctionDecl& fd, const Summary::Ret& r) {
  std::string s = r.slot < 0 ? placeText(r.place)
                             : (r.held ? "what " + slotText(fd, static_cast<unsigned>(r.slot)) + " holds"
                                       : slotText(fd, static_cast<unsigned>(r.slot))) +
                                   pathText(r.place.path);
  return s + (r.exclusive ? " (exclusive)" : " (shared)");
}

void slotPaths(std::string& out, const FunctionDecl& fd, const char* what,
               const std::set<std::pair<unsigned, Path>, SrcLess>& set,
               const std::map<std::pair<unsigned, Path>, unsigned char, SrcLess>* keeps = nullptr) {
  for (const auto& key : set) {
    out += std::string("  ") + what + ": " + slotText(fd, key.first) + pathText(key.second);
    if (keeps != nullptr)
      if (auto it = keeps->find(key); it != keeps->end()) out += keepsText(it->second);
    out += "\n";
  }
}

void places(std::string& out, const char* what, const std::set<Place>& set,
            const std::map<Place, unsigned char>* keeps = nullptr) {
  for (const Place& p : set) {
    out += std::string("  ") + what + ": " + placeText(p);
    if (keeps != nullptr)
      if (auto it = keeps->find(p); it != keeps->end()) out += keepsText(it->second);
    out += "\n";
  }
}

}  // namespace

bool dumpWanted(const FunctionDecl& fd, std::string_view filter) {
  if (filter.empty()) return false;
  const FunctionDecl* named = lambdaHome(fd);
  if (named == nullptr) named = &fd;
  return named->getNameAsString() == filter || named->getQualifiedNameAsString() == filter;
}

std::string dumpSummary(const FunctionDecl& fd, const std::optional<Summary>& summary,
                        const std::optional<std::string>& verdict) {
  const SourceManager& sm = fd.getASTContext().getSourceManager();
  PresumedLoc at = sm.getPresumedLoc(sm.getExpansionLoc(fd.getLocation()));
  std::string out = "loan summary of '";
  if (const FunctionDecl* home = lambdaHome(fd)) out += "lambda in " + home->getQualifiedNameAsString();
  else out += fd.getQualifiedNameAsString();
  out += "'";
  if (at.isValid()) out += std::string(" at ") + at.getFilename() + ":" + std::to_string(at.getLine());
  out += "\n";
  if (lambdaHome(fd) != nullptr) {
    const CXXRecordDecl* closure = cast<CXXMethodDecl>(fd).getParent();
    std::string caps;
    for (const LambdaCapture& c : closure->captures()) {
      if (!caps.empty()) caps += ", ";
      if (c.capturesThis()) caps += c.getCaptureKind() == LCK_StarThis ? "*this (by copy)" : "this";
      else if (c.capturesVariable())
        caps += c.getCapturedVar()->getNameAsString() + (c.getCaptureKind() == LCK_ByRef ? " (by reference)" : " (by copy)");
      else caps += "(a VLA bound)";
    }
    out += "  captures: " + (caps.empty() ? std::string("nothing") : caps) + "\n";
  }
  out += "  verdict: " + (verdict ? "rejected: " + *verdict : std::string("accepted")) + "\n";
  if (!summary || !summary->known) {
    out += "  summary: unknown (a call of it changes everything it reaches)\n";
    return out;
  }
  const Summary& s = *summary;
  std::string body;
  slotPaths(body, fd, "write", s.writes, &s.keeps);
  places(body, "absolute write", s.absoluteWrites, &s.absoluteKeeps);
  slotPaths(body, fd, "write through what it holds", s.heldWrites);
  places(body, "shared write", s.sharedWrites);
  for (const Summary::Ret& r : s.returns) body += "  returns a loan of: " + retText(fd, r) + "\n";
  for (const Summary::Store& st : s.stores)
    body += "  stores in " + slotText(fd, st.slot) + pathText(st.path) + ": " + retText(fd, st.src) + "\n";
  slotPaths(body, fd, "requires full", s.requiresFull);
  slotPaths(body, fd, "requires all full", s.requiresAll);
  places(body, "requires full", s.requiresFullAbs);
  places(body, "requires all full", s.requiresAllAbs);
  slotPaths(body, fd, "may be empty after", s.exitEmpty);
  slotPaths(body, fd, "full after", s.exitFull);
  places(body, "may be empty after", s.exitEmptyAbs);
  slotPaths(body, fd, "may be empty after a throw", s.throwEmpty);
  places(body, "may be empty after a throw", s.throwEmptyAbs);
  if (s.exitOutsideEmpty) body += "  may empty what is outside the function\n";
  if (s.throwOutsideEmpty) body += "  may empty what is outside the function, on a throw\n";
  if (s.returnsMaybeEmpty) body += "  may return an empty value\n";
  if (!s.returnsNonNull) body += "  may return a null pointer\n";
  out += body.empty() ? "  summary: known, no effects\n" : "  summary: known\n" + body;
  return out;
}

}  // namespace pork::loancheck
