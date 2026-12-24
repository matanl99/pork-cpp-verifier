#include "CachingProver.hpp"
#include "ProofBudget.hpp"

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/raw_ostream.h>

#include <chrono>
#include <optional>

namespace pork {

namespace {

// Höj om filformatet eller tolkningen ändras: gamla filer läses då inte.
// 2: status ERROR räknades som bevisat. 3: tidsgränsen ur nyckeln, sparas med timeouten.
// 4: lösaren gav upp vid konfliktgränsen (SLV-90), sparas med gränsen.
// 5: minnesgränsen ur nyckeln, slut på minne sparas med gränsen (SLV-99).
// 6: distinguish prover unwinding assertions from checked loop counters.
constexpr int kFormat = 6;

struct Entry {
  ProofResult result;
  double seconds = 0;
  unsigned timeoutLimit = 0;  // för en timeout: gränsen den slog i
};

// Gav lösaren upp vid konfliktgränsen (SLV-90)?
bool gaveUp(const ProofResult& r) { return !r && r.error().gaveUpAt != 0; }

// Tog minnet slut (SLV-99)?
bool ranOutOfMemory(const ProofResult& r) { return !r && r.error().outOfMemoryAt != 0; }

llvm::json::Value toJson(const ProofResult& r, double seconds, unsigned timeoutLimit) {
  llvm::json::Object o{{"format", kFormat}, {"seconds", seconds}};
  if (r) {
    llvm::json::Array failures;
    for (const ProofFailure& f : *r)
      failures.push_back(llvm::json::Object{{"description", f.description},
                                            {"file", f.file},
                                            {"line", static_cast<int64_t>(f.line)},
                                            {"missingFunction", f.missingFunction},
                                            {"modelInputs", f.modelInputs},
                                            {"proverUnwind", f.proverUnwind}});
    o["failures"] = std::move(failures);
  } else if (gaveUp(r)) {
    o["gaveUp"] = r.error().message;
    o["conflictLimit"] = static_cast<int64_t>(r.error().gaveUpAt);
  } else if (ranOutOfMemory(r)) {
    o["outOfMemory"] = r.error().message;
    o["memoryLimit"] = static_cast<int64_t>(r.error().outOfMemoryAt);
  } else {
    o["timeout"] = r.error().message;
    o["timeoutLimit"] = static_cast<int64_t>(timeoutLimit);
  }
  if (!r && !r.error().tool.empty()) o["tool"] = r.error().tool;
  return o;
}

std::optional<Entry> fromJson(llvm::StringRef text) {
  auto v = llvm::json::parse(text);
  if (!v) {
    llvm::consumeError(v.takeError());
    return std::nullopt;
  }
  const llvm::json::Object* o = v->getAsObject();
  if (o == nullptr || o->getInteger("format") != kFormat) return std::nullopt;
  Entry e;
  e.seconds = o->getNumber("seconds").value_or(0);
  // The tool, when the entry names it (entries written before have none).
  std::string tool = o->getString("tool").value_or("").str();
  if (auto t = o->getString("timeout")) {
    ProverError err{t->str(), true};
    e.timeoutLimit = static_cast<unsigned>(o->getInteger("timeoutLimit").value_or(0));
    err.tool = tool;
    err.timeoutSeconds = e.timeoutLimit;
    e.result = std::unexpected(std::move(err));
    return e;
  }
  if (auto t = o->getString("outOfMemory")) {
    unsigned limit = static_cast<unsigned>(o->getInteger("memoryLimit").value_or(0));
    if (limit == 0) return std::nullopt;
    ProverError err{t->str(), false, 0, limit};
    err.tool = tool;
    e.result = std::unexpected(std::move(err));
    return e;
  }
  if (auto t = o->getString("gaveUp")) {
    unsigned limit = static_cast<unsigned>(o->getInteger("conflictLimit").value_or(0));
    if (limit == 0) return std::nullopt;
    ProverError err{t->str(), false, limit};
    err.tool = tool;
    e.result = std::unexpected(std::move(err));
    return e;
  }
  const llvm::json::Array* failures = o->getArray("failures");
  if (failures == nullptr) return std::nullopt;
  std::vector<ProofFailure> out;
  for (const llvm::json::Value& fv : *failures) {
    const llvm::json::Object* f = fv.getAsObject();
    if (f == nullptr) return std::nullopt;
    ProofFailure pf;
    pf.description = f->getString("description").value_or("").str();
    pf.file = f->getString("file").value_or("").str();
    pf.line = static_cast<unsigned>(f->getInteger("line").value_or(0));
    pf.missingFunction = f->getString("missingFunction").value_or("").str();
    pf.modelInputs = f->getString("modelInputs").value_or("").str();
    pf.proverUnwind = f->getBoolean("proverUnwind").value_or(false);
    out.push_back(std::move(pf));
  }
  e.result = std::move(out);
  return e;
}

// Täcker en sparad timeout (gränsen `saved`) en körning med gränsen `current`?
// 0 = ingen gräns. Bara om den nya gränsen inte är större.
bool timeoutStillApplies(unsigned saved, unsigned current) {
  return saved != 0 && current != 0 && current <= saved;
}

// Täcker ett sparat "gav upp" (gränsen `saved`) en körning med konfliktgränsen
// `current`? Samma regel som för timeouts.
bool conflictLimitStillApplies(unsigned saved, unsigned current) {
  return saved != 0 && current != 0 && current <= saved;
}

// Täcker ett sparat "slut på minne" (gränsen `saved` i MB) en körning med
// minnesgränsen `current`? Samma regel (SLV-99).
bool memoryLimitStillApplies(unsigned saved, unsigned current) {
  return saved != 0 && current != 0 && current <= saved;
}

}  // namespace

std::string CachingProver::key(const std::string& program) const {
  llvm::SHA256 sha;
  std::string config = inner_.configuration();
  sha.update(config);
  sha.update(llvm::StringRef("\0", 1));  // skiljetecken: konfiguration | program
  sha.update(program);
  std::array<uint8_t, 32> digest = sha.final();
  return llvm::toHex(digest, /*LowerCase=*/true);
}

std::optional<ProofResult> CachingProver::saved(const std::string& program) {
  if (options_.proveAgain) return std::nullopt;  // nothing is read
  llvm::SmallString<256> path(options_.dir);
  std::string k = key(program);
  llvm::sys::path::append(path, k.substr(0, 2), k + ".json");
  auto buf = llvm::MemoryBuffer::getFile(path);
  if (!buf) return std::nullopt;
  auto e = fromJson((*buf)->getBuffer());
  if (!e) return std::nullopt;
  ++hits_;
  if (e->result) return e->result;
  ProverError err = e->result.error();
  if (err.timedOut) ++timeouts_;
  if (err.outOfMemoryAt != 0) ++outOfMemory_;
  err.message += " (cached)";
  return std::unexpected(err);
}

ProofResult CachingProver::prove(const std::string& program) {
  llvm::SmallString<256> path(options_.dir);
  std::string k = key(program);
  llvm::sys::path::append(path, k.substr(0, 2), k + ".json");

  if (auto buf = llvm::MemoryBuffer::getFile(path); buf && !options_.proveAgain) {
    auto e = fromJson((*buf)->getBuffer());
    bool reuse = false;
    if (e && e->result)
      reuse = true;
    else if (e && gaveUp(e->result))
      reuse = conflictLimitStillApplies(e->result.error().gaveUpAt, inner_.conflictLimit());
    else if (e && ranOutOfMemory(e->result))
      reuse = !options_.retryTimeouts &&
              memoryLimitStillApplies(e->result.error().outOfMemoryAt, inner_.memoryLimitMB());
    else if (e)
      reuse = !options_.retryTimeouts && timeoutStillApplies(e->timeoutLimit, inner_.timeoutSeconds());
    if (reuse) {
      ++hits_;
      if (gaveUp(e->result) || ranOutOfMemory(e->result)) {
        if (ranOutOfMemory(e->result)) ++outOfMemory_;
        ProverError err = e->result.error();
        err.message += " (cached)";
        return std::unexpected(err);
      }
      if (!e->result) {
        ++timeouts_;
        ProverError err = e->result.error();
        err.message += " (cached)";
        return std::unexpected(std::move(err));
      }
      return e->result;
    }
  }

  ++misses_;
  auto start = std::chrono::steady_clock::now();
  ProofResult r = inner_.prove(program);
  // A shared budget says nothing about the time needed by this query alone.
  if (!r && ProofBudget::expired()) return r;
  // Ett svar med en anmärkning (lösaren kraschade, minisat svarade)
  // gäller körningen och sparas inte.
  if (!inner_.noteFor(program).empty()) return r;
  double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  if (!r && !r.error().timedOut && !gaveUp(r) && !ranOutOfMemory(r)) return r;  // körningsfel sparas inte
  // Fynd 2 (granskning av cache/process 2026-12-04): under en konfliktgräns
  // kan lösaren ha gett upp efter fynden (SLV-90), så listan kan vara
  // ofullständig: sparas inte. Bevisat (tom lista) och "gav upp" sparas.
  if (r && !r->empty() && inner_.conflictLimit() != 0) return r;
  if (!r && r.error().timedOut) ++timeouts_;
  if (ranOutOfMemory(r)) ++outOfMemory_;
  // A run that reads nothing saves only what holds whatever the limits and
  // the load: a timeout from it would otherwise come back as "(cached)".
  if (options_.proveAgain && !r) return r;

  // Fynd 4 (granskning av cache/process 2026-12-04): en samtidig körning kan
  // ha sparat något bättre under tiden. Ett svar (bevisat eller fynd) vinner
  // över timeout och "gav upp", och en högre gräns över en lägre.
  if (auto buf = llvm::MemoryBuffer::getFile(path))
    if (auto old = fromJson((*buf)->getBuffer())) {
      if (old->result && !r) return r;
      if (!old->result && !r) {
        if (gaveUp(old->result) && gaveUp(r) && old->result.error().gaveUpAt >= r.error().gaveUpAt) return r;
        if (ranOutOfMemory(old->result) && ranOutOfMemory(r) &&
            old->result.error().outOfMemoryAt >= r.error().outOfMemoryAt)
          return r;
        bool oldTimeout = !gaveUp(old->result) && !ranOutOfMemory(old->result);
        bool newTimeout = !gaveUp(r) && !ranOutOfMemory(r);
        if (oldTimeout && newTimeout && (old->timeoutLimit == 0 || old->timeoutLimit >= inner_.timeoutSeconds()))
          return r;
      }
    }

  // Skriv till en temporärfil i samma katalog och flytta den på plats.
  // Misslyckas det är svaret ändå rätt; det sparas bara inte.
  if (llvm::sys::fs::create_directories(llvm::sys::path::parent_path(path))) return r;
  llvm::SmallString<256> temp;
  int fd = -1;
  if (llvm::sys::fs::createUniqueFile(path + ".tmp-%%%%%%%%", fd, temp)) return r;
  bool written;
  {
    llvm::raw_fd_ostream os(fd, /*shouldClose=*/true);
    os << toJson(r, seconds, inner_.timeoutSeconds());
    os.flush();
    written = !os.has_error();
    os.clear_error();  // fynd 3: aldrig report_fatal_error i destruktorn
  }
  if (!written || llvm::sys::fs::rename(temp, path))
    (void)llvm::sys::fs::remove(temp);
  else if (r)
    ++stored_;
  return r;
}

}  // namespace pork
