#include "ContractSymbols.hpp"

#include "ProverProcess.hpp"

#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>

namespace pork {

std::expected<std::set<std::string>, std::string> cbmcContractDefinitions(const std::string& cbmc,
                                                                          const std::string& file,
                                                                          const std::vector<std::string>& includeDirs,
                                                                          bool unsignedChar) {
  std::set<std::string> names;
  auto program = llvm::sys::findProgramByName(cbmc);
  if (!program) return names;
  process::TempFile output;
  if (!process::makeTemp(output, "json")) return std::unexpected("cannot make a temporary file");
  std::vector<llvm::StringRef> args{*program, file};
  for (const auto& d : includeDirs) {
    args.push_back("-I");
    args.push_back(d);
  }
  args.push_back("--show-symbol-table");
  args.push_back("--json-ui");
  if (unsignedChar) args.push_back("--unsigned-char");  // SLV-2, as the proof of such a unit
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path), std::nullopt};
  auto run = process::run("cbmc", *program, args, redirects, {60, 4096, ""});
  if (!run) return std::unexpected(run.error().message);
  if (*run != 0) return std::unexpected("cbmc ended with exit " + std::to_string(*run));
  auto buf = llvm::MemoryBuffer::getFile(output.path);
  if (!buf) return std::unexpected("cannot read cbmc's output");
  auto parsed = llvm::json::parse((*buf)->getBuffer());
  if (!parsed) {
    llvm::consumeError(parsed.takeError());
    return std::unexpected("cannot parse cbmc's output");
  }
  const auto* messages = parsed->getAsArray();
  if (messages == nullptr) return std::unexpected("cannot parse cbmc's output");
  for (const auto& message : *messages) {
    const auto* object = message.getAsObject();
    const auto* table = object ? object->getObject("symbolTable") : nullptr;
    if (table == nullptr) continue;
    for (const auto& [name, value] : *table) {
      const auto* symbol = value.getAsObject();
      if (symbol == nullptr || symbol->getBoolean("isFileLocal").value_or(false)) continue;
      const auto* type = symbol->getObject("type");
      const auto* body = symbol->getObject("value");
      if (type == nullptr || type->getString("id") != "code" || body == nullptr) continue;
      const auto id = body->getString("id");
      if (!id || *id == "nil" || id->empty()) continue;
      const std::string text = llvm::StringRef(name).str();
      if (text.starts_with("__CPROVER") || text.contains("::")) continue;
      names.insert(text);
    }
  }
  return names;
}

std::expected<std::string, std::string> cbmcPreprocessed(const std::string& cbmc, const std::string& file,
                                                         const std::vector<std::string>& includeDirs,
                                                         bool unsignedChar) {
  auto program = llvm::sys::findProgramByName(cbmc);
  if (!program) return std::unexpected(std::string("cbmc not found"));
  process::TempFile output;
  if (!process::makeTemp(output, "i")) return std::unexpected(std::string("cannot make a temporary file"));
  std::vector<llvm::StringRef> args{*program, file};
  for (const auto& d : includeDirs) {
    args.push_back("-I");
    args.push_back(d);
  }
  args.push_back("--preprocess");
  if (unsignedChar) args.push_back("--unsigned-char");
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path), std::nullopt};
  auto run = process::run("cbmc", *program, args, redirects, {60, 4096, ""});
  if (!run) return std::unexpected(run.error().message);
  if (*run != 0) return std::unexpected("cbmc --preprocess ended with exit " + std::to_string(*run));
  auto buf = llvm::MemoryBuffer::getFile(output.path);
  if (!buf) return std::unexpected(std::string("cannot read cbmc's output"));
  return (*buf)->getBuffer().str();
}

}  // namespace pork
