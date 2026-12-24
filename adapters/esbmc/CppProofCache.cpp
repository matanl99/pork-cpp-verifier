#include "CppProofCache.hpp"

#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/Chrono.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <tuple>

namespace pork::esbmc_cpp {

namespace {

// Raise when the layout of Subject::text or of the file changes: older
// files are then never read.
constexpr const char* kHeader = "pork standalone C++ proof 1\n";
constexpr const char* kTrailer = "proved\n";
// The unit is described as written to this path, wherever a run puts it.
constexpr const char* kUnitPath = "pork_cpp_query.cpp";

std::string sha256(llvm::StringRef text) {
  llvm::SHA256 sha;
  sha.update(text);
  return llvm::toHex(sha.final(), /*LowerCase=*/true);
}

// A field with its length, so that no value can pass for two fields.
void field(std::string& out, llvm::StringRef name, llvm::StringRef value) {
  out += name.str() + " " + std::to_string(value.size()) + "\n" + value.str() + "\n";
}

void fields(std::string& out, llvm::StringRef name, const std::vector<std::string>& values) {
  field(out, (name + " count").str(), std::to_string(values.size()));
  for (const std::string& value : values) field(out, name, value);
}

// The tool's first line of output for --version, "" when it has none.
std::string versionLine(const std::string& path) {
  llvm::SmallString<128> out;
  if (llvm::sys::fs::createTemporaryFile("pork-esbmc-version", "txt", out)) return {};
  std::optional<llvm::StringRef> redirects[] = {llvm::StringRef(""), llvm::StringRef(out), llvm::StringRef(out)};
  int rc = llvm::sys::ExecuteAndWait(path, {path, "--version"}, std::nullopt, redirects, /*SecondsToWait=*/10);
  std::string line;
  if (auto buffer = llvm::MemoryBuffer::getFile(out)) line = (*buffer)->getBuffer().trim().split('\n').first.trim().str();
  (void)llvm::sys::fs::remove(out);
  return rc == 0 ? line : std::string();
}

bool writeFile(const std::string& path, llvm::StringRef content) {
  if (llvm::sys::fs::create_directories(llvm::sys::path::parent_path(path))) return false;
  // A temporary file in the same directory, moved into place: a reader
  // sees the whole file or none, also with several writers.
  llvm::SmallString<256> temp;
  int fd = -1;
  if (llvm::sys::fs::createUniqueFile(path + ".tmp-%%%%%%%%", fd, temp)) return false;
  bool written;
  {
    llvm::raw_fd_ostream os(fd, /*shouldClose=*/true);
    os << content;
    os.close();
    written = !os.has_error();
    os.clear_error();
  }
  if (written && !llvm::sys::fs::rename(temp, path)) return true;
  (void)llvm::sys::fs::remove(temp);
  return false;
}

std::string namespaceDir(const std::string& dir, llvm::StringRef part) {
  llvm::SmallString<256> path(dir);
  llvm::sys::path::append(path, "standalone-cpp", part);
  return std::string(path);
}

}  // namespace

std::optional<ToolIdentity> identify(const std::string& esbmc) {
  auto path = llvm::sys::findProgramByName(esbmc);
  if (!path || !llvm::sys::fs::can_execute(*path)) return std::nullopt;
  llvm::sys::fs::file_status status;
  if (llvm::sys::fs::status(*path, status)) return std::nullopt;
  ToolIdentity tool;
  tool.path = *path;
  tool.size = status.getSize();
  tool.modified =
      std::chrono::duration_cast<std::chrono::nanoseconds>(status.getLastModificationTime().time_since_epoch()).count();

  // One question to the tool per file as it is now, not one per proof.
  static std::mutex mutex;
  static std::map<std::tuple<std::string, std::uint64_t, std::int64_t>, std::string> versions;
  std::lock_guard lock(mutex);
  auto key = std::make_tuple(tool.path, tool.size, tool.modified);
  auto known = versions.find(key);
  if (known == versions.end()) known = versions.emplace(key, versionLine(tool.path)).first;
  if (known->second.empty()) return std::nullopt;
  tool.version = known->second;
  return tool;
}

std::optional<Subject> describe(const Query& query, const Options& options, const ProofContext& context,
                                const ToolIdentity& tool) {
  if (tool.version.empty()) return std::nullopt;
  Subject subject;
  std::string& text = subject.text;
  field(text, "domain", context.domain);
  field(text, "model version", context.modelVersion);
  field(text, "target", context.target);
  fields(text, "build choice", context.buildChoices);

  field(text, "program", query.program);
  field(text, "entry", query.entry);
  fields(text, "flag", query.flags);
  field(text, "unwind", std::to_string(query.unwind));
  field(text, "returns", std::to_string(query.returns));
  field(text, "path variable", query.pathVariable);
  field(text, "witness bound", query.witnessBound ? std::to_string(*query.witnessBound) : "none");
  fields(text, "expected assertion", query.expectedAssertions);
  field(text, "identity", query.identity());

  field(text, "solver", options.solver);
  field(text, "tool version", tool.version);
  field(text, "tool size", std::to_string(tool.size));
  field(text, "tool modified", std::to_string(tool.modified));

  // Every run as the tool gets it. A change of a check, of the language
  // flag or of the adapter's own wrapper is a change here.
  Options unlimited = options;
  unlimited.timeoutSeconds = 0;
  unlimited.memoryLimitMB = 0;
  std::vector<std::pair<QueryKind, unsigned>> runs{{QueryKind::safety, 0}};
  if (query.hasInputHook()) runs.emplace_back(QueryKind::inputWitness, 0);
  for (unsigned i = 1; i <= std::clamp(query.returns, 1u, 8u); ++i) runs.emplace_back(QueryKind::returnWitness, i);
  for (auto [kind, index] : runs) {
    auto prepared = prepare(query, unlimited, kind, index, kUnitPath);
    if (!prepared) return std::nullopt;
    field(text, "run", std::string(name(kind)) + " " + std::to_string(index));
    field(text, "unit", prepared->unit);
    fields(text, "argument", prepared->arguments);
    field(text, "marker", prepared->expectation.marker);
  }

  subject.key = sha256(text);
  subject.identity = query.identity();
  subject.toolVersion = tool.version;
  subject.runs = static_cast<unsigned>(runs.size());
  return subject;
}

std::string ProofCache::pathOf(const Subject& subject) const {
  llvm::SmallString<256> path(namespaceDir(options_.dir, "proofs"));
  llvm::sys::path::append(path, subject.key.substr(0, 2), subject.key + ".proof");
  return std::string(path);
}

bool ProofCache::find(const Subject& subject) {
  if (options_.proveAgain || subject.key.size() != 64) return false;
  auto buffer = llvm::MemoryBuffer::getFile(pathOf(subject), /*IsText=*/false, /*RequiresNullTerminator=*/false);
  if (!buffer) return false;
  // The whole description is compared, not only its digest.
  if ((*buffer)->getBuffer() != kHeader + subject.text + kTrailer) return false;
  ++hits_;
  return true;
}

bool ProofCache::save(const Subject& subject, const Result& result) {
  if (subject.key.size() != 64 || subject.runs == 0 || subject.toolVersion.empty()) return false;
  if (!result.proved() || result.identity != subject.identity || result.toolVersion != subject.toolVersion) return false;
  if (result.answers.size() != subject.runs) return false;
  for (std::size_t i = 0; i < result.answers.size(); ++i) {
    const Answer& answer = result.answers[i];
    if (answer.cls != (i == 0 ? AnswerClass::safetyProof : AnswerClass::verifiedWitness)) return false;
    if ((answer.kind == QueryKind::safety) != (i == 0)) return false;
    if (answer.interruption != Interruption::none || answer.toolVersion != subject.toolVersion) return false;
  }
  if (!writeFile(pathOf(subject), kHeader + subject.text + kTrailer)) return false;
  ++stored_;
  return true;
}

CachedResult ask(const Query& query, const Options& options, const ProofContext& context, ProofCache& cache) {
  auto tool = identify(options.esbmc);
  auto subject = tool ? describe(query, options, context, *tool) : std::nullopt;
  if (!subject) return {ask(query, options), false};
  if (cache.find(*subject)) {
    Result result;
    result.status = Status::proved;
    result.identity = subject->identity;
    result.toolVersion = subject->toolVersion;
    result.detail = "saved proof";
    return {std::move(result), true};
  }
  cache.countMiss();
  Result result = ask(query, options);
  // The proof belongs to the tool that was there before and after it.
  if (result.proved() && identify(options.esbmc) == tool) (void)cache.save(*subject, result);
  return {std::move(result), false};
}

WinnerPreference::WinnerPreference(const ProofCache::Options& options, const std::string& file,
                                   const std::string& function)
    : proveAgain_(options.proveAgain) {
  std::string name;
  field(name, "file", file);
  field(name, "function", function);
  llvm::SmallString<256> path(namespaceDir(options.dir, "winners"));
  llvm::sys::path::append(path, sha256(name) + ".txt");
  path_ = std::string(path);
}

std::optional<std::string> WinnerPreference::read(const std::vector<std::string>& participants) const {
  if (proveAgain_) return std::nullopt;
  auto buffer = llvm::MemoryBuffer::getFile(path_, /*IsText=*/false, /*RequiresNullTerminator=*/false);
  if (!buffer) return std::nullopt;
  for (const std::string& participant : participants)
    if ((*buffer)->getBuffer() == "v1 " + participant + "\n") return participant;
  return std::nullopt;
}

bool WinnerPreference::save(const std::string& participant) const {
  auto allowed = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == ':';
  };
  if (participant.empty() || !std::ranges::all_of(participant, allowed)) return false;
  return writeFile(path_, "v1 " + participant + "\n");
}

}  // namespace pork::esbmc_cpp
