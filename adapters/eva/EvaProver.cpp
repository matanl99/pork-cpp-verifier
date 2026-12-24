#include "EvaProver.hpp"

#include "ProverProcess.hpp"

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include <regex>
#include <set>

namespace pork {

namespace {

using process::TempFile;

// Egenskaper som räknas som bevisade. "Considered valid" är Frama-C:s status
// för specen på en funktion utan kod (abort, isnan, pork_eva_check): den
// antas, och accepteras bara för de satser som beskriver vad funktionen gör.
bool accepted(llvm::StringRef kind, llvm::StringRef status) {
  if (status == "Valid" || status == "Dead") return true;
  if (status != "Considered valid") return false;
  return kind == "assigns clause" || kind == "from clause" || kind == "postcondition" || kind == "exits clause" ||
         kind == "termination clause" ||  // abort: "terminates \false"
         kind == "user hypothesis";       // testramens `admit \is_finite` (finiteAsAdmit)
}

}  // namespace

EvaProver::EvaProver(Options options) : options_(std::move(options)) {}

std::string EvaProver::finiteAsAdmit(const std::string& program) {
  // SLV-22: testramen antar att varje flyttal i indata är ändligt, som
  // "__CPROVER_assume(!__CPROVER_isnan<s>(E) && !__CPROVER_isinf<s>(E));".
  // Eva larmar (is_nan_or_infinite) redan när E läses i villkoret, före
  // antagandet. Samma antagande som ACSL-admit läser inget: Eva antar det.
  std::string out;
  out.reserve(program.size());
  llvm::SmallVector<llvm::StringRef> lines;
  llvm::StringRef(program).split(lines, '\n');  // behåller tomma rader; sista efter sista '\n'
  for (size_t i = 0; i < lines.size(); ++i) {
    llvm::StringRef line = lines[i];
    llvm::StringRef t = line.trim();
    std::string replaced;
    for (const char* sfx : {"f", "d", "ld"}) {
      std::string open = std::string("__CPROVER_assume(!__CPROVER_isnan") + sfx + "(";
      std::string mid = std::string(") && !__CPROVER_isinf") + sfx + "(";
      if (!t.starts_with(open) || !t.ends_with("));")) continue;
      llvm::StringRef body = t.drop_front(open.size()).drop_back(3);
      size_t m = body.find(mid);
      if (m == llvm::StringRef::npos) continue;
      llvm::StringRef e1 = body.take_front(m), e2 = body.drop_front(m + mid.size());
      if (e1 != e2 || e1.contains(';') || e1.contains("/*") || e1.contains("*/")) continue;
      replaced = "  /*@ admit \\is_finite(" + e1.str() + "); */";
      break;
    }
    out += replaced.empty() ? line.str() : replaced;
    if (i + 1 < lines.size()) out += '\n';
  }
  return out;
}

std::string EvaProver::withNondetSpecs(const std::string& program) {
  // "T __VERIFIER_nondet_pork_<x>(void);" -> samma deklaration med spec, sist i programmet.
  static const std::regex decl(R"(^([A-Za-z_][\w ]*?\s+\**)(__VERIFIER_nondet_\w+)\(void\);$)",
                               std::regex::multiline);
  std::string specs;
  std::set<std::string> seen;
  for (auto it = std::sregex_iterator(program.begin(), program.end(), decl); it != std::sregex_iterator(); ++it)
    if (seen.insert((*it)[2]).second)
      specs += "/*@ assigns \\result \\from \\nothing; */ " + (*it)[1].str() + (*it)[2].str() + "(void);\n";
  if (specs.empty()) return program;
  return program + "\n/* pork: nondet = godtyckligt värde (EvaProver) */\n" + specs;
}

ProofResult EvaProver::parseOutput(llvm::StringRef output, int exitCode, llvm::StringRef reportCsv,
                                   unsigned memoryLimitMB) {
  std::vector<ProofFailure> failures;
  std::set<std::string> missing;
  std::string errorLine;
  bool generated = false;
  llvm::SmallVector<llvm::StringRef> lines;
  output.split(lines, '\n');
  for (std::size_t li = 0; li < lines.size(); ++li) {
    llvm::StringRef line = lines[li].trim();
    // Provers fynd 8 (granskning 2026-12-04): Frama-C bryter raden efter
    // "for function" när namnet är långt; namnet står då först på nästa rad.
    constexpr llvm::StringLiteral kMissing = "Neither code nor specification for function";
    if (std::size_t at = line.find(kMissing); at != llvm::StringRef::npos) {
      llvm::StringRef name = line.substr(at + kMissing.size()).ltrim();
      if (name.empty() && li + 1 < lines.size()) name = lines[li + 1].trim();
      name = name.take_while([](char c) { return llvm::isAlnum(c) || c == '_'; });
      if (missing.insert(name.str()).second)
        failures.push_back(ProofFailure{"no body for callee " + name.str(), "", 0, name.str()});
    }
    if (line.contains("alarm generated") || line.contains("alarms generated")) generated = true;
    if (errorLine.empty() && (line.contains("Frama-C aborted") || line.contains("User Error") ||
                              line.contains("user error") || line.contains("degeneration")))
      errorLine = line.str();
  }
  if (!errorLine.empty()) return std::unexpected(ProverError{"frama-c (eva) gave no result: " + errorLine});
  if (exitCode != 0) {
    if (memoryLimitMB != 0)
      return std::unexpected(ProverError{"frama-c (eva) failed (exit " + std::to_string(exitCode) +
                                         "), possibly out of memory (limit " + std::to_string(memoryLimitMB) + " MB)"});
    return std::unexpected(ProverError{"frama-c (eva) failed (exit " + std::to_string(exitCode) + ")"});
  }
  if (!generated) return std::unexpected(ProverError{"frama-c (eva) did not finish the analysis"});

  // directory, file, line, function, property kind, status, property
  llvm::SmallVector<llvm::StringRef> rows;
  reportCsv.split(rows, '\n');
  bool header = true, any = false;
  for (llvm::StringRef row : rows) {
    if (row.trim().empty()) continue;
    llvm::SmallVector<llvm::StringRef, 7> col;
    row.split(col, '\t');
    if (header) {
      header = false;
      if (col.size() >= 6 && col[5] == "status") continue;
    }
    if (col.size() < 7) return std::unexpected(ProverError{"frama-c (eva): unexpected report line: " + row.str()});
    any = true;
    if (accepted(col[4], col[5])) continue;
    unsigned lineNo = 0;
    col[2].getAsInteger(10, lineNo);
    failures.push_back(ProofFailure{"eva: " + col[4].str() + " " + col[5].str() + ": " + col[6].trim().str(),
                                    col[1].str(), lineNo, ""});
  }
  if (!any) return std::unexpected(ProverError{"frama-c (eva) wrote no report"});
  return failures;
}

std::string EvaProver::configuration() const {
  std::call_once(configured_, [&] {
    std::string out = "frama-c " + process::versionOf(options_.framac);
    out += " -no-warn-invalid-bool -eva -main pork_harness -eva-precision " + std::to_string(options_.precision);
    out += " admit-finite";  // finiteAsAdmit
    if (options_.strict) out += " -warn-unsigned-overflow -warn-signed-downcast -warn-unsigned-downcast";
    out += "\nmemory " + std::to_string(options_.memoryLimitMB) + "\n";
    for (const auto& f : {options_.header}) {
      out += "header " + f + "\n";
      if (auto buf = llvm::MemoryBuffer::getFile(f)) out += (*buf)->getBuffer().str();
    }
    out += process::contractSources(options_.contracts, options_.includeDirs);  // PR1
    configuration_ = out;
  });
  return configuration_;
}

// SLV-2: Frama-C's default machine (x86_64) with an unsigned plain char,
// written to machdep (a .yaml file); its share directory gives the machine.
static std::expected<void, ProverError> unsignedCharMachdep(const std::string& framac, TempFile& machdep) {
  TempFile share;
  if (auto r = process::makeTemp(share, "txt"); !r) return std::unexpected(ProverError{r.error()});
  std::vector<llvm::StringRef> args{framac, "-print-share-path"};
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(share.path), std::nullopt};
  auto run = process::run("frama-c", framac, args, redirects, {60, 0});
  if (!run || *run != 0) return std::unexpected(ProverError{"frama-c -print-share-path failed"});
  auto dir = llvm::MemoryBuffer::getFile(share.path);
  if (!dir) return std::unexpected(ProverError{"cannot read frama-c's share path"});
  std::string base = (*dir)->getBuffer().trim().str() + "/machdeps/machdep_x86_64.yaml";
  auto yaml = llvm::MemoryBuffer::getFile(base);
  if (!yaml) return std::unexpected(ProverError{"cannot read " + base});
  std::string text = (*yaml)->getBuffer().str();
  const std::string from = "\nchar_is_unsigned: false\n";
  std::size_t at = text.find(from);
  if (at == std::string::npos) return std::unexpected(ProverError{"no char_is_unsigned in " + base});
  text.replace(at, from.size(), "\nchar_is_unsigned: true\n");
  if (auto r = process::makeTemp(machdep, "yaml"); !r) return std::unexpected(ProverError{r.error()});
  std::error_code ec;
  llvm::raw_fd_ostream out(machdep.path, ec);
  if (ec) return std::unexpected(ProverError{"cannot write " + machdep.path.str().str()});
  out << text;
  return {};
}

ProofResult EvaProver::prove(const std::string& program) {
  auto framac = llvm::sys::findProgramByName(options_.framac);
  if (!framac) return std::unexpected(ProverError{"frama-c not found (" + options_.framac + ")"});

  TempFile machdep;
  if (charUnsigned(program))
    if (auto m = unsignedCharMachdep(*framac, machdep); !m) return std::unexpected(m.error());
  TempFile source, output, errors, report;
  if (auto r = process::writeProgram(source, withNondetSpecs(finiteAsAdmit(program)), options_.keepDir, count_); !r)
    return std::unexpected(r.error());
  if (auto r = process::makeTemp(output, "txt"); !r) return std::unexpected(ProverError{r.error()});
  if (auto r = process::makeTemp(errors, "stderr"); !r) return std::unexpected(ProverError{r.error()});
  if (auto r = process::makeTemp(report, "csv"); !r) return std::unexpected(ProverError{r.error()});

  std::string cpp = "-cpp-extra-args=-include " + options_.header;
  for (const auto& d : options_.includeDirs) cpp += " -I" + d;
  std::string precision = std::to_string(options_.precision);
  std::vector<llvm::StringRef> args{*framac, cpp, source.path};
  if (charUnsigned(program)) {
    args.push_back("-machdep");
    args.push_back(machdep.path);
  }
  for (const auto& c : options_.contracts) args.push_back(c);
  // SLV-64: testramen antar 0/1 för varje bool i indata; Eva larmar annars
  // redan när en bool läses i det antagandet. cbmc har ingen sådan kontroll.
  for (const char* a : {"-no-warn-invalid-bool", "-eva", "-main", "pork_harness", "-eva-precision"}) args.push_back(a);
  args.push_back(precision);
  if (options_.strict)
    for (const char* a : {"-warn-unsigned-overflow", "-warn-signed-downcast", "-warn-unsigned-downcast"}) args.push_back(a);
  for (const char* a : {"-then", "-report-csv"}) args.push_back(a);
  args.push_back(report.path);

  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path),
                                                llvm::StringRef(errors.path)};
  auto run = process::run("frama-c", *framac, args, redirects, {options_.timeoutSeconds, options_.memoryLimitMB});
  if (!run) {
    ProverError e = run.error();
    e.tool = "eva";  // the prover, as the report names it
    return std::unexpected(std::move(e));
  }

  auto out = process::readOutputs(output, errors);
  if (!out) return std::unexpected(ProverError{"cannot read frama-c output"});
  auto csv = llvm::MemoryBuffer::getFile(report.path);
  return parseOutput(*out, *run, csv ? (*csv)->getBuffer() : llvm::StringRef(), options_.memoryLimitMB);
}

bool framacPrintedContract(const std::string& framac, const std::string& file, const std::string& header,
                           const std::vector<std::string>& includeDirs, const std::string& out) {
  auto program = llvm::sys::findProgramByName(framac);
  if (!program) return false;
  // The arguments EvaProver::prove gives frama-c for the same file.
  std::string cpp = "-cpp-extra-args=-include " + header;
  for (const auto& d : includeDirs) cpp += " -I" + d;
  std::vector<llvm::StringRef> args{*program, cpp, file, "-print", "-ocode", out};
  std::optional<llvm::StringRef> quiet[] = {std::nullopt, std::nullopt, std::nullopt};
  TempFile log;
  if (process::makeTemp(log, "txt")) {
    quiet[1] = llvm::StringRef(log.path);
    quiet[2] = llvm::StringRef(log.path);
  }
  auto run = process::run("frama-c", *program, args, quiet, {60, 4096, ""});
  return run && *run == 0;
}

}  // namespace pork

