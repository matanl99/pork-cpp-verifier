#include "ProverProcess.hpp"
#include "ProofBudget.hpp"

#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Format.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include <set>
#include <llvm/ADT/SmallString.h>
#include <chrono>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include <signal.h>
#include <cstring>
#include <sys/syscall.h>
#include <fcntl.h>
#include <unistd.h>

extern char** environ;

namespace pork::process {

namespace {
int registerFile(llvm::StringRef path);
void unregisterFile(int slot);
}  // namespace

namespace {

// The CPU seconds of a process from /proc/<pid>/stat: utime + stime, and
// cutime + cstime of the children it has waited for (the fields after the
// command name, which may hold spaces, start after the last ')'). Also
// its process group. Nothing where /proc cannot be read.
struct CpuSample {
  double seconds = 0;
  long group = 0;
};
std::optional<CpuSample> processCpu(long pid) {
  static const long ticks = ::sysconf(_SC_CLK_TCK);
  if (ticks <= 0) return std::nullopt;
  const std::string path = "/proc/" + std::to_string(pid) + "/stat";
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return std::nullopt;
  char buf[1024];
  const ssize_t n = ::read(fd, buf, sizeof buf - 1);
  ::close(fd);
  if (n <= 0) return std::nullopt;
  buf[n] = '\0';
  const char* rest = std::strrchr(buf, ')');
  if (rest == nullptr) return std::nullopt;
  // rest + 2: field 3 (state); the group is field 5, the times 14 to 17
  std::vector<long long> fields;
  const char* p = rest + 2;
  while (*p != '\0' && fields.size() < 16) {
    while (*p == ' ') ++p;
    char* end = nullptr;
    const long long v = std::strtoll(p, &end, 10);
    fields.push_back(end == p ? 0 : v);
    if (end == p)
      while (*p != '\0' && *p != ' ') ++p;
    else
      p = end;
  }
  if (fields.size() < 15) return std::nullopt;
  // fields[0] is the state (not a number), [2] the group, [11..14] the times
  const long long t = fields[11] + fields[12] + fields[13] + fields[14];
  return CpuSample{static_cast<double>(t) / static_cast<double>(ticks), static_cast<long>(fields[2])};
}

// The CPU seconds a run has used: with its own group (setsid), the sum
// over every live process of the group, which takes in the solvers the
// prover starts; else the prover's own. Nothing where /proc cannot be read.
std::optional<double> runCpuSeconds(long pid, bool group) {
  if (!group) {
    auto own = processCpu(pid);
    return own ? std::optional<double>(own->seconds) : std::nullopt;
  }
  std::error_code ec;
  double sum = 0;
  bool any = false;
  for (llvm::sys::fs::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
    const llvm::StringRef name = llvm::sys::path::filename(it->path());
    long other = 0;
    if (name.getAsInteger(10, other)) continue;
    if (auto c = processCpu(other); c && c->group == pid) {
      sum += c->seconds;
      any = true;
    }
  }
  return any ? std::optional<double>(sum) : std::nullopt;
}

}  // namespace

TempFile::~TempFile() {
  unregisterFile(slot);
  if (path.empty() || keep) return;
  llvm::sys::fs::remove(path);
}

std::expected<void, std::string> makeTemp(TempFile& t, const char* suffix) {
  if (auto ec = llvm::sys::fs::createTemporaryFile("pork-silver", suffix, t.path))
    return std::unexpected("cannot create temporary file: " + ec.message());
  // Fynd 1: också vid Ctrl-C/SIGTERM. Inte llvm::sys::RemoveFileOnSignal: den
  // lägger en egen signalstack i varje tråd som anropar, och ASan försöker
  // frigöra den som sin egen när bevisartråden avslutas.
  t.slot = registerFile(t.path);
  return {};
}

std::expected<void, ProverError> writeProgram(TempFile& source, const std::string& program,
                                              const std::string& keepDir, std::atomic<unsigned>& counter) {
  if (!keepDir.empty()) {
    source.keep = true;
    llvm::sys::fs::create_directories(keepDir);
    source.path = keepDir;
    llvm::sys::path::append(source.path, "silver_" + std::to_string(++counter) + ".c");
  } else if (auto r = makeTemp(source, "c"); !r) {
    return std::unexpected(ProverError{r.error()});
  }
  std::error_code ec;
  llvm::raw_fd_ostream os(source.path, ec);
  if (ec) return std::unexpected(ProverError{"cannot write " + source.path.str().str() + ": " + ec.message()});
  os << program;
  // Fynd 3 (granskning av cache/process 2026-12-04): ett skrivfel (full disk)
  // är ett bevisarfel, inte report_fatal_error i strömmens destruktor.
  os.flush();
  if (os.has_error()) {
    std::string why = os.error().message();
    os.clear_error();
    return std::unexpected(ProverError{"cannot write " + source.path.str().str() + ": " + why});
  }
  return {};
}

namespace {
// A token of this run of pork, the same for all its proofs, different in
// another run.
const std::string& runToken() {
  static const std::string token = [] {
    auto now = std::chrono::system_clock::now().time_since_epoch().count();
    return std::to_string(::getpid()) + "-" + std::to_string(now);
  }();
  return token;
}
}  // namespace

namespace {
// The text as the preprocessor reads its directives: the trigraphs ??= and
// ??/ (`#` and `\`), line splices joined, comments replaced by a space
// (not in string and character literals), and the digraph %: as `#` at the
// start of a line. `#/**/include MODEL` is then `# include MODEL`.
std::string directiveText(const std::string& raw) {
  std::string t;
  t.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    if (raw.compare(i, 3, "?\?=") == 0) {
      t += '#';
      i += 2;
    } else if (raw.compare(i, 3, "?\?/") == 0) {
      t += '\\';
      i += 2;
    } else {
      t += raw[i];
    }
  }
  std::string joined;
  joined.reserve(t.size());
  for (std::size_t i = 0; i < t.size(); ++i) {
    if (t[i] == '\\') {
      std::size_t j = i + 1;
      if (j < t.size() && t[j] == '\r') ++j;
      if (j < t.size() && t[j] == '\n') {
        i = j;
        continue;
      }
    }
    joined += t[i];
  }
  std::string out;
  out.reserve(joined.size());
  char quote = 0;
  for (std::size_t i = 0; i < joined.size(); ++i) {
    char ch = joined[i];
    if (quote != 0) {
      out += ch;
      if (ch == '\\' && i + 1 < joined.size()) out += joined[++i];
      else if (ch == quote || ch == '\n') quote = 0;
      continue;
    }
    if (ch == '"' || ch == '\'') {
      quote = ch;
      out += ch;
    } else if (ch == '/' && i + 1 < joined.size() && joined[i + 1] == '*') {
      std::size_t end = joined.find("*/", i + 2);
      out += ' ';
      i = end == std::string::npos ? joined.size() : end + 1;
    } else if (ch == '/' && i + 1 < joined.size() && joined[i + 1] == '/') {
      std::size_t end = joined.find('\n', i);
      i = (end == std::string::npos ? joined.size() : end) - 1;
    } else {
      out += ch;
    }
  }
  return out;
}
}  // namespace

std::string contractSources(const std::vector<std::string>& contracts, const std::vector<std::string>& includeDirs) {
  std::string out;
  std::set<std::string> seen;
  std::vector<std::string> todo = contracts;
  for (const auto& d : includeDirs) {
    out += "include " + d + "\n";
    std::string h = d + "/pork_contracts.h";
    if (llvm::sys::fs::exists(h)) todo.push_back(h);
  }
  for (std::size_t k = 0; k < todo.size(); ++k) {
    const std::string file = todo[k];
    if (!seen.insert(file).second) continue;
    auto buf = llvm::MemoryBuffer::getFile(file);
    if (!buf) {
      out += "unreadable " + file + "\n";
      continue;
    }
    std::string text = (*buf)->getBuffer().str();
    out += "file " + file + "\n" + text + "\n";
    llvm::SmallString<256> dir(file);
    llvm::sys::path::remove_filename(dir);
    const std::string lines = directiveText(text);
    std::size_t pos = 0;
    while (pos < lines.size()) {
      std::size_t end = lines.find('\n', pos);
      if (end == std::string::npos) end = lines.size();
      llvm::StringRef line = llvm::StringRef(lines).slice(pos, end).trim();
      pos = end + 1;
      if (!line.consume_front("#") && !line.consume_front("%:")) continue;
      line = line.ltrim();
      llvm::StringRef directive = line;
      if (!line.consume_front("include") && !line.consume_front("import")) continue;
      // A file named by a macro (`#include MODEL`) or found by
      // `#include_next`: which file the preprocessor reads is not known here,
      // so a change of it would not change the key. The key is then this
      // run's own, and no earlier answer is used for the proof.
      auto unknown = [&] { out += "unknown include " + file + ": " + directive.str() + " (run " + runToken() + ")\n"; };
      if (line.consume_front("_next")) {
        unknown();
        continue;
      }
      if (!line.empty() && (std::isalnum(static_cast<unsigned char>(line[0])) || line[0] == '_')) continue;
      line = line.ltrim();
      if (line.empty()) continue;
      if (line[0] != '"' && line[0] != '<') {
        unknown();
        continue;
      }
      char close = line[0] == '"' ? '"' : '>';
      std::size_t stop = line.find(close, 1);
      if (stop == llvm::StringRef::npos) continue;
      std::string name = line.slice(1, stop).str();
      std::vector<std::string> places;
      if (close == '"') places.push_back(std::string(dir.empty() ? "." : dir.str()) + "/" + name);
      for (const auto& d : includeDirs) places.push_back(d + "/" + name);
      for (const auto& c : places)
        if (llvm::sys::fs::exists(c)) {
          todo.push_back(c);
          break;
        }
    }
  }
  return out;
}

std::optional<std::string> readOutputs(const TempFile& out, const TempFile& err) {
  auto o = llvm::MemoryBuffer::getFile(out.path);
  if (!o) return std::nullopt;
  std::string text = (*o)->getBuffer().str();
  if (auto e = llvm::MemoryBuffer::getFile(err.path); e && !(*e)->getBuffer().empty()) {
    if (!text.empty() && text.back() != '\n') text += '\n';
    text += (*e)->getBuffer().str();
  }
  return text;
}

std::string versionOf(const std::string& program) {
  // Fynd 8 (granskning av cache/process 2026-12-04): en okänd version får
  // aldrig ge samma nyckel som en annan version. Då en nyckel som bara gäller
  // den här körningen: inget svar återanvänds mellan körningar.
  auto unknown = [&] {
    static const std::string run = std::to_string(::getpid()) + "-" +
                                   std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    return "unknown version of " + program + " (not cached between runs: " + run + ")";
  };
  auto path = llvm::sys::findProgramByName(program);
  if (!path) return unknown();
  llvm::SmallString<128> out;
  if (llvm::sys::fs::createTemporaryFile("pork-version", "txt", out)) return unknown();
  std::optional<llvm::StringRef> redirects[] = {llvm::StringRef(""), llvm::StringRef(out), llvm::StringRef(out)};
  int rc = llvm::sys::ExecuteAndWait(*path, {*path, "--version"}, std::nullopt, redirects, /*SecondsToWait=*/10);
  std::string v;
  if (auto buf = llvm::MemoryBuffer::getFile(out)) v = (*buf)->getBuffer().trim().split('\n').first.trim().str();
  llvm::sys::fs::remove(out);
  if (rc != 0 || v.empty()) return unknown();
  return v;
}

namespace {
thread_local const std::atomic<bool>* cancelFlag = nullptr;

bool cancelled() { return cancelFlag != nullptr && cancelFlag->load(); }
}  // namespace

CancelScope::CancelScope(const std::atomic<bool>& flag) : previous_(cancelFlag) { cancelFlag = &flag; }
CancelScope::~CancelScope() { cancelFlag = previous_; }

namespace {

// Fynd 1 (granskning av cache/process 2026-12-04): bevisarna körs i en egen
// session (setsid) och får inte terminalens SIGINT. Dör pork (Ctrl-C,
// SIGTERM, SIGHUP) ska grupperna dödas och deras TMPDIR tömmas, annars räknar
// en lösare vidare med upp till --silver-memory och lämnar CNF-filer kvar.
// Hanteraren använder bara asynkront signalsäkra anrop: kill, open,
// getdents64, unlinkat, rmdir.
constexpr std::size_t kSlots = 256;
struct Slot {
  std::atomic<pid_t> group{0};
  char dir[512] = {};
};
Slot slots[kSlots];

void emptyDirectory(const char* dir) {
  int fd = ::open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return;
  alignas(8) char buf[4096];
  for (;;) {
    long n = ::syscall(SYS_getdents64, fd, buf, sizeof buf);
    if (n <= 0) break;
    for (long off = 0; off < n;) {
      const char* rec = buf + off;
      unsigned short reclen;
      std::memcpy(&reclen, rec + 16, sizeof reclen);
      const char* entry = rec + 19;
      if (std::strcmp(entry, ".") != 0 && std::strcmp(entry, "..") != 0) ::unlinkat(fd, entry, 0);
      off += reclen;
    }
  }
  ::close(fd);
  ::rmdir(dir);
}

// porks egna temporärfiler (programmet till bevisaren, utdata).
struct FileSlot {
  std::atomic<int> used{0};  // 0 ledig, -1 reserverad, 1 sökväg skriven
  char path[512] = {};
};
FileSlot fileSlots[kSlots * 4];

struct sigaction previousActions[3];
constexpr int kSignals[3] = {SIGINT, SIGTERM, SIGHUP};

void onTerminate(int sig) {
  for (Slot& s : slots)
    if (pid_t g = s.group.load(); g > 0) ::kill(-g, SIGKILL);
  for (Slot& s : slots)
    if (s.group.load() != 0 && s.dir[0] != 0) emptyDirectory(s.dir);
  for (FileSlot& f : fileSlots)
    if (f.used.load() == 1) ::unlink(f.path);
  for (std::size_t k = 0; k < 3; ++k)
    if (kSignals[k] == sig) ::sigaction(sig, &previousActions[k], nullptr);
  ::raise(sig);  // den tidigare hanteringen (LLVM:s städning, eller avslut)
}

void installTerminateHandler() {
  static std::once_flag once;
  std::call_once(once, [] {
    for (std::size_t k = 0; k < 3; ++k) {
      struct sigaction sa = {};
      sa.sa_handler = onTerminate;
      sigemptyset(&sa.sa_mask);
      ::sigaction(kSignals[k], &sa, &previousActions[k]);
    }
  });
}

int registerFile(llvm::StringRef path) {
  installTerminateHandler();
  for (std::size_t i = 0; i < std::size(fileSlots); ++i) {
    FileSlot& f = fileSlots[i];
    int expected = 0;
    if (!f.used.compare_exchange_strong(expected, -1)) continue;
    std::size_t n = std::min(path.size(), sizeof f.path - 1);
    std::memcpy(f.path, path.data(), n);
    f.path[n] = 0;
    f.used.store(1);
    return static_cast<int>(i);
  }
  return -1;  // fullt: filen tas bara bort på vanligt sätt
}

void unregisterFile(int slot) {
  if (slot >= 0) fileSlots[slot].used.store(0);
}

// En plats i registret så länge en bevisare körs.
struct Registered {
  Slot* slot = nullptr;
  Registered(pid_t group, llvm::StringRef dir) {
    if (group <= 0) return;  // utan egen grupp (inget setsid) finns inget att döda som grupp
    for (Slot& s : slots) {
      pid_t expected = 0;
      // Reservera med -1 (hanteraren dödar bara > 0) tills katalogen är skriven.
      if (!s.group.compare_exchange_strong(expected, -1)) continue;
      std::size_t n = std::min(dir.size(), sizeof s.dir - 1);
      std::memcpy(s.dir, dir.data(), n);
      s.dir[n] = 0;
      s.group.store(group);
      slot = &s;
      return;
    }
  }
  ~Registered() {
    if (slot != nullptr) slot->group.store(0);
  }
};

}  // namespace

std::string proofLabel(std::string_view program) {
  // The kind from the defines Silver puts before the translated text.
  std::string kind;
  for (std::size_t at = 0; program.substr(at).starts_with("#define PORK_");) {
    std::string_view line = program.substr(at, program.find('\n', at) - at);
    for (auto [define, word] : {std::pair{"#define PORK_REACH_", "reach "}, {"#define PORK_UNROLL", "unrolled "},
                                {"#define PORK_CALLEES_UNROLLED", "unrolled "}, {"#define PORK_VECTOR_B", "model-B "},
                                {"#define PORK_SLICE_", "slice "}, {"#define PORK_BOUND ", "wide "}, {"#define PORK_TRY_PRE", "try-pre "}})
      if (line.starts_with(define) && kind.find(word) == std::string::npos) kind += word;
    if (program.find('\n', at) == std::string_view::npos) break;
    at = program.find('\n', at) + 1;
  }
  std::size_t h = program.rfind("void pork_harness(void)");
  if (h == std::string_view::npos) return {};
  std::string_view body = program.substr(h);
  for (std::string_view tail : {"__entry(", "__sat(", "__lsp(", "__gold(", "("}) {
    std::size_t at = body.find(tail, std::string_view("void pork_harness(void)").size());
    if (at == std::string_view::npos) continue;
    std::size_t b = at;
    while (b > 0 && (std::isalnum(static_cast<unsigned char>(body[b - 1])) || body[b - 1] == '_')) --b;
    if (b == at) continue;
    std::string fn(body.substr(b, at - b));
    if (fn.starts_with("__VERIFIER") || fn.starts_with("__CPROVER")) continue;
    if (tail == "__gold(") return "gold " + kind + fn;
    return (tail == std::string_view("__sat(") ? "self-test " : kind) + fn;
  }
  return {};
}

Outcome runProcess(llvm::StringRef name, llvm::StringRef program, llvm::ArrayRef<llvm::StringRef> args,
                   llvm::ArrayRef<std::optional<llvm::StringRef>> redirects, Limits limits) {
  if (cancelled()) return {Ending::cancelled, 0, name.str() + " cancelled"};
  if (ProofBudget::expired()) return {Ending::budgetExhausted, 0, ProofBudget::exhausted().message};
  // Fynd 6: en ärvd ignorerad SIGCHLD låter kärnan skörda barnen, och varje
  // körning ser ut som en krasch (ECHILD). Standardhanteringen, en gång.
  static std::once_flag sigchld;
  std::call_once(sigchld, [] { ::signal(SIGCHLD, SIG_DFL); });
  // En egen katalog för bevisarens och lösarnas temporärfiler (TMPDIR), som
  // tas bort när run lämnas, hur körningen än slutade. cbmc tar annars inte
  // bort lösarfilerna (external-sat*.cnf, smt2_dec_problem_*) när den dödas
  // vid tidsgränsen, och de kan vara flera GB styck.
  struct TempDir {
    llvm::SmallString<128> path;
    ~TempDir() {
      if (!path.empty()) llvm::sys::fs::remove_directories(path);
    }
  } tmp;
  llvm::SmallString<128> model;
  llvm::sys::path::system_temp_directory(true, model);
  llvm::sys::path::append(model, "pork-" + name);
  if (auto ec = llvm::sys::fs::createUniqueDirectory(model, tmp.path))
    return {Ending::notStarted, 0, "cannot create a temporary directory for " + name.str() + ": " + ec.message()};
  std::vector<std::string> envStore;
  for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
    llvm::StringRef kv(*e);
    if (kv.starts_with("TMPDIR=") || kv.starts_with("TMP=") || kv.starts_with("TEMP=")) continue;
    envStore.emplace_back(kv);
  }
  for (const char* key : {"TMPDIR=", "TMP=", "TEMP="}) envStore.push_back(key + tmp.path.str().str());
  std::vector<llvm::StringRef> env(envStore.begin(), envStore.end());

  // Inga core-filer: en lösare som når minnesgränsen (cadical: bad_alloc ->
  // SIGABRT) lämnar annars en core på hundratals MB per gång. prlimit och
  // setsid (båda util-linux) execar nästa program i samma process, så pid är
  // fortfarande bevisarens och gruppen dess.
  static const llvm::ErrorOr<std::string> prlimit = llvm::sys::findProgramByName("prlimit");
  static const llvm::ErrorOr<std::string> setsid = llvm::sys::findProgramByName("setsid");
  // Fynd 5: utan setsid dödas bara bevisaren vid tidsgränsen, inte lösaren.
  static std::once_flag noSetsid;
  if (!setsid)
    std::call_once(noSetsid, [] {
      llvm::errs() << "pork: setsid (util-linux) not found: a solver started by the prover may outlive a timeout\n";
    });
  installTerminateHandler();
  std::vector<llvm::StringRef> argv;
  llvm::StringRef exe = program;
  // The memory limit goes to prlimit when there is one, so that only the
  // programs it starts have it. ExecuteNoWait sets it in the forked copy of
  // pork before execve, where that copy still allocates: in a sanitizer
  // build, whose shadow memory is far above any limit, a new mapping there
  // fails and the child ends with the sanitizer's "out of memory" instead
  // of starting the prover.
  unsigned forkLimitMB = limits.memoryLimitMB;
  std::string dataLimit, rssLimit;
  if (prlimit) {
    exe = *prlimit;
    argv.push_back(*prlimit);
    argv.push_back("--core=0");
    if (limits.memoryLimitMB != 0) {
      // Soft limits only, as ExecuteNoWait sets them.
      const std::string bytes = std::to_string(static_cast<unsigned long long>(limits.memoryLimitMB) * 1048576);
      dataLimit = "--data=" + bytes + ":";
      rssLimit = "--rss=" + bytes + ":";
      argv.push_back(dataLimit);
      argv.push_back(rssLimit);
      forkLimitMB = 0;
    }
  }
  if (setsid) {
    if (!prlimit) exe = *setsid;
    argv.push_back(*setsid);
  }
  argv.insert(argv.end(), args.begin(), args.end());

  std::string err;
  bool failed = false;
  llvm::sys::ProcessInfo pi =
      llvm::sys::ExecuteNoWait(exe, argv, llvm::ArrayRef<llvm::StringRef>(env), redirects, forkLimitMB, &err,
                               &failed);
  if (failed || pi.Pid == llvm::sys::ProcessInfo::InvalidPid)
    return {Ending::notStarted, 0, "cannot run " + name.str() + ": " + err};
  // setsid execar bevisaren i samma process (den är inte gruppledare), så pid = grupp.
  Registered registered(setsid ? pi.Pid : 0, tmp.path);
  // Bevisaren är redan skördad när den här körs (Wait nedan).
  auto killGroup = [&] {
    if (!setsid) return;
    ::kill(-pi.Pid, SIGKILL);
    // Fynd 9: vänta (högst 2 s) tills gruppen är tom, så att ingen lösare
    // skriver i TMPDIR medan den tas bort.
    for (int k = 0; k < 200 && ::kill(-pi.Pid, 0) == 0; ++k) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  };
  auto started = std::chrono::steady_clock::now();
  // SLV-240: the limit is CPU time, the prover's and its solvers', so that
  // a loaded machine gives the same verdict as an idle one. The wall-clock
  // deadline, four times the limit, ends a run that waits instead of
  // computing. Where /proc cannot be read, the limit is wall time. Whether
  // it can be read is pork's own entry: the prover's group is empty until
  // setsid has run in the child, so a sample may come only after a while
  // (and is skipped until then).
  const bool cpuClock = processCpu(::getpid()).has_value();
  auto deadline = started + std::chrono::seconds(limits.timeoutSeconds) * (cpuClock ? 4 : 1);
  unsigned polls = 0;
  double cpuUsed = 0;
  // PORK_PROOF_TIMES=<file>: one line per run that ends by itself (tab
  // separated: prover, label, wall and CPU seconds of the prover and the
  // solvers it waited for, peak MB, exit code), for tests that look for
  // proofs near the time limit. A run killed at the limit is logged too,
  // with exit code "timeout".
  static const char* timesLog = std::getenv("PORK_PROOF_TIMES");
  auto logTime = [&](const std::optional<llvm::sys::ProcessStatistics>& st, const std::string& outcome) {
    if (timesLog == nullptr || *timesLog == '\0') return;
    static std::mutex m;
    std::lock_guard lock(m);
    std::error_code ec;
    llvm::raw_fd_ostream os(timesLog, ec, llvm::sys::fs::OF_Append);
    if (ec) return;
    double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    double cpu = st ? std::chrono::duration<double>(st->TotalTime).count() : -1;
    os << name << '\t' << (limits.label.empty() ? "-" : limits.label) << '\t' << llvm::format("%.3f", wall) << '\t'
       << llvm::format("%.3f", cpu) << '\t' << (st ? st->PeakMemory / 1024 : 0) << '\t' << outcome << '\n';
  };
  std::optional<llvm::sys::ProcessStatistics> stats;
  while (true) {
    llvm::sys::ProcessInfo done = llvm::sys::Wait(pi, 0, &err, &stats);  // icke-blockerande
    if (done.Pid != 0) {
      logTime(stats, std::to_string(done.ReturnCode));
      killGroup();
      if (done.ReturnCode < 0) return {Ending::crashed, done.ReturnCode, name.str() + " crashed: " + err};
      return {Ending::exited, done.ReturnCode, {}};
    }
    if (cancelled()) {
      ::kill(pi.Pid, SIGKILL);
      llvm::sys::Wait(pi, std::nullopt, &err);
      killGroup();
      return {Ending::cancelled, 0, name.str() + " cancelled"};
    }
    const bool exhausted = ProofBudget::expired();
    // /proc every fifth poll (250 ms): a scan of every process is not free.
    bool cpuOver = false;
    if (cpuClock && limits.timeoutSeconds != 0 && ++polls % 5 == 0)
      if (auto c = runCpuSeconds(pi.Pid, static_cast<bool>(setsid))) {
        cpuUsed = std::max(cpuUsed, *c);
        cpuOver = cpuUsed >= static_cast<double>(limits.timeoutSeconds);
      }
    const bool wallOver = limits.timeoutSeconds != 0 && std::chrono::steady_clock::now() >= deadline;
    if (exhausted || cpuOver || wallOver) {
      ::kill(pi.Pid, SIGKILL);
      llvm::sys::Wait(pi, std::nullopt, &err, &stats);
      logTime(stats, exhausted ? "budget" : "timeout");
      killGroup();
      if (exhausted) return {Ending::budgetExhausted, 0, ProofBudget::exhausted().message};
      if (cpuClock && !cpuOver)
        return {Ending::timedOut, 0,
                name.str() + " timed out after " + std::to_string(limits.timeoutSeconds * 4) +
                    " s of wall time without using its " + std::to_string(limits.timeoutSeconds) +
                    " s of CPU time (raise --silver-timeout)"};
      return {Ending::timedOut, 0,
              name.str() + " timed out after " + std::to_string(limits.timeoutSeconds) + " s (raise --silver-timeout)"};
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
}

std::expected<int, ProverError> run(llvm::StringRef name, llvm::StringRef program,
                                    llvm::ArrayRef<llvm::StringRef> args,
                                    llvm::ArrayRef<std::optional<llvm::StringRef>> redirects, Limits limits) {
  const unsigned timeout = limits.timeoutSeconds;
  Outcome outcome = runProcess(name, program, args, redirects, std::move(limits));
  if (outcome.ending == Ending::exited) return outcome.exitCode;
  const bool limit = outcome.ending == Ending::timedOut || outcome.ending == Ending::budgetExhausted;
  ProverError e{std::move(outcome.message), limit};
  e.tool = name.str();
  if (outcome.ending == Ending::timedOut) e.timeoutSeconds = timeout;
  if (outcome.ending == Ending::budgetExhausted && ProofBudget::current() != nullptr)
    e.budgetSeconds = ProofBudget::exhausted().budgetSeconds;
  return std::unexpected(std::move(e));
}

}  // namespace pork::process
