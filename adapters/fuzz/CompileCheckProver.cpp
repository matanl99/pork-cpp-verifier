#include "CompileCheckProver.hpp"

#include "ProverProcess.hpp"

#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Program.h>

namespace pork {

std::string CompileCheckProver::firstError(const std::string& output) {
  llvm::StringRef text = output;
  llvm::StringRef first;
  while (!text.empty()) {
    auto [line, rest] = text.split('\n');
    text = rest;
    if (first.empty() && !line.trim().empty()) first = line;
    size_t at = line.find(" error: ");
    if (at != llvm::StringRef::npos) return line.drop_front(at + 1).trim().str();
  }
  return first.trim().str();
}

std::optional<std::string> CompileCheckProver::outOfMemory(const std::string& output) {
  llvm::StringRef text = output;
  std::optional<std::string> found;
  while (!text.empty()) {
    auto [line, rest] = text.split('\n');
    text = rest;
    // A diagnostic of the compiler: the C did not compile, whatever else
    // the output says (a source line echoed after it may hold any text).
    if (line.contains(" error: ")) return std::nullopt;
    if (!found && (line.contains_insensitive("out of memory") || line.contains("std::bad_alloc") ||
                   line.contains("Cannot allocate memory") || line.contains_insensitive("memory exhausted")))
      found = line.trim().str();
  }
  return found;
}

ProofResult CompileCheckProver::prove(const std::string& program) {
  auto cc = llvm::sys::findProgramByName(options_.cc);
  if (!cc) return std::unexpected(ProverError{"cannot check the generated C: " + options_.cc + " not found"});
  process::TempFile source, log;
  static const std::string noKeep;
  if (auto w = process::writeProgram(source, program, noKeep, count_); !w) return std::unexpected(w.error());
  if (auto t = process::makeTemp(log, "txt"); !t) return std::unexpected(ProverError{t.error()});
  std::vector<std::string> store = {*cc, "-std=gnu11", "-fsyntax-only", "-fno-diagnostics-color", "-include",
                                    options_.header};
  for (const auto& d : options_.includeDirs) store.insert(store.end(), {"-I", d});
  if (charUnsigned(program)) store.push_back("-funsigned-char");  // SLV-2
  store.push_back(source.path.str().str());
  std::vector<llvm::StringRef> args(store.begin(), store.end());
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(log.path), llvm::StringRef(log.path)};
  auto built = process::run("cc", *cc, args, redirects, {60, options_.memoryLimitMB});
  if (!built) {
    // Killed by a signal (SIGKILL from the kernel when memory runs out):
    // no answer, not an error in the C.
    ProverError e = built.error();
    if (!hitLimit(e) && llvm::StringRef(e.message).ends_with("Killed"))
      e.message = "the C compiler was killed while checking the generated C, probably out of memory (" + e.message + ")";
    return std::unexpected(std::move(e));
  }
  if (*built != 0) {
    std::string out;
    if (auto text = process::readOutputs(log, log)) out = *text;
    // The step ran out of memory (the compiler, or pork's child process
    // before it became the compiler): no answer, and a plain error, so the
    // cache does not keep it.
    if (auto line = outOfMemory(out))
      return std::unexpected(ProverError{"the C compiler ran out of memory while checking the generated C (" + *line +
                                         "), not an error in pork's translation"});
    ++rejected_;
    return std::unexpected(ProverError{"the generated C does not compile, an error in pork's translation (" +
                                       firstError(out) + ")"});
  }
  return other_.prove(program);
}

}  // namespace pork
