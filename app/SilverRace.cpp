#include "SilverRace.hpp"

#include "ProverProcess.hpp"
#include "ProofBudget.hpp"
#include "Reasons.hpp"
#include "Silver.hpp"

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <thread>

namespace pork {
namespace {

using Verdicts = std::map<std::string, Verdict>;

// Shared only for the current function and round. A different growth
// produces different programs, including the bodies of inlined functions.
struct Checks {
  IProver& prover;
  ProofBudget* budget;
  const std::atomic<bool>& stop;
  std::mutex mutex;
  struct Entry {
    std::once_flag once;
    ProofResult answer;
  };
  std::map<std::string, Entry> answers;

  ProofResult run(const std::string& p) {
    // A cached winner can need a different model than its competitors.
    // Wait only on the same program. Map nodes live until all workers join.
    Entry& entry = [&]() -> Entry& {
      std::lock_guard lock(mutex);
      return answers[p];
    }();
    std::call_once(entry.once, [&] {
      if (stop) entry.answer = std::unexpected(ProverError{"portfolio cancelled"});
      else entry.answer = prover.prove(p);
    });
    return entry.answer;
  }
};

class Participant final : public IProver {
 public:
  Participant(CachingProver& solver, Checks& common) : solver_(solver), common_(common) {}
  ProofResult prove(const std::string& p) override {
    ProofBudget::Scope scope(common_.budget);
    if (ProofBudget::expired()) return std::unexpected(ProofBudget::exhausted());
    if (common_.stop) return std::unexpected(ProverError{"portfolio cancelled"});
    if (auto saved = solver_.saved(p); saved && *saved) {
      usedSolver = true;
      return *saved;
    }
    auto r = common_.run(p);
    if (r || !r.error().notRun) return r;
    usedSolver = true;
    auto answer = solver_.prove(p);
    if (!solver_.noteFor(p).empty()) fallback = true;
    return answer;
  }
  std::string configuration() const override { return solver_.configuration(); }
  std::string noteFor(const std::string& p) const override {
    auto note = common_.prover.noteFor(p);
    return note.empty() ? solver_.noteFor(p) : note;
  }
  // The shared prover and the solver unroll alike; take the larger.
  unsigned proofRounds(const std::string& p) const override {
    unsigned a = common_.prover.proofRounds(p), b = solver_.proofRounds(p);
    return a == 0 || b == 0 ? 0 : std::max(a, b);
  }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& p) override {
    ProofBudget::Scope scope(common_.budget);
    if (common_.stop || ProofBudget::expired()) return std::nullopt;
    return solver_.checks(p);
  }
  bool usedSolver = false, fallback = false;

 private:
  CachingProver& solver_;
  Checks& common_;
};

// Rebuild unselected verdicts from validated queries only. Even retries
// inside Silver cannot start a solver through this adapter.
class CacheOnly final : public IProver {
 public:
  CacheOnly(IProver& solver, IProver& shared) : solver_(solver), shared_(shared) {}
  std::optional<ProofResult> saved(const std::string& p) override {
    auto answer = solver_.saved(p);
    if (answer && *answer) return answer;
    if (auto shared = shared_.saved(p)) return shared;
    return answer;  // A saved timeout can lead to a cached restricted proof.
  }
  ProofResult prove(const std::string& p) override {
    if (auto answer = saved(p)) return *answer;
    ProverError missing{"not proved in this run"};
    missing.notRun = true;
    return std::unexpected(missing);
  }
  std::string configuration() const override { return {}; }

 private:
  IProver& solver_;
  IProver& shared_;
};

struct Engine {
  CbmcProver cbmc;
  CachingProver cache;
  Engine(CbmcProver::Options opts, const CachingProver::Options& cacheOptions)
      : cbmc(std::move(opts)), cache(cbmc, cacheOptions) {}
};

bool finding(const Verdict& v) {
  if (v.kind == Verdict::Kind::silver || v.reason.empty() || v.limitHit) return false;
  auto kind = notSilverKind(v.reason);
  return kind == "error" || kind == "contradiction";
}

struct Answer {
  Verdict verdict;
  std::string solver;
  unsigned growth;
  bool usedSolver = false, fallback = false;
  // Set only by a complete standalone proof: the name of that participant.
  std::string standalone{};

  Verdicts dependencies{};

  bool hasFinding() const {
    return finding(verdict) || std::ranges::any_of(dependencies, [](const auto& entry) {
      return finding(entry.second);
    });
  }

  std::string source() const {
    if (!standalone.empty()) return standalone;
    if (fallback) return "fallback";
    return usedSolver ? "cbmc:" + solver : "prechecks";
  }
};

// A preference never supplies a proof. Only a configured participant
// and one of the two current model sizes can be selected by this file.
struct Preference {
  std::string solver;
  unsigned growth;
};

class WinnerFile {
 public:
  WinnerFile(const RaceOptions& options, const FunctionFacts& f) : options_(options), path_(options.cache.dir) {
    llvm::SHA256 sha;
    sha.update(f.path.empty() ? f.file : f.path);
    sha.update(llvm::StringRef("\0", 1));
    sha.update(f.usr);
    auto digest = sha.final();
    llvm::sys::path::append(path_, "winners", llvm::toHex(digest, true) + ".txt");
  }

  std::optional<Preference> read() const {
    if (options_.cache.proveAgain) return {};
    auto file = llvm::MemoryBuffer::getFile(path_, false, false);
    if (!file) return {};
    for (const auto& solver : options_.solvers)
      for (unsigned growth : {options_.growth, options_.retryGrowth})
        if ((*file)->getBuffer() == encode(solver, growth)) return Preference{solver, growth};
    return {};
  }

  bool save(const Answer& a) const {
    if (llvm::sys::fs::create_directories(llvm::sys::path::parent_path(path_))) return false;
    llvm::SmallString<256> tmp;
    int fd = -1;
    if (llvm::sys::fs::createUniqueFile(path_ + ".tmp-%%%%%%%%", fd, tmp)) return false;
    bool ok;
    {
      llvm::raw_fd_ostream os(fd, true);
      os << encode(a.solver, a.growth);
      os.close();
      ok = !os.has_error();
      os.clear_error();
    }
    if (ok && !llvm::sys::fs::rename(tmp, path_)) return true;
    (void)llvm::sys::fs::remove(tmp);
    return false;
  }

 private:
  static std::string encode(const std::string& solver, unsigned growth) {
    return "v1 cbmc:" + solver + " growth=" + std::to_string(growth) + "\n";
  }
  const RaceOptions& options_;
  llvm::SmallString<256> path_;
};

struct Race {
  const RaceOptions& options;
  IProver& prechecks;
  const FactsMap& facts;
  const FactsMap& wide;
  const Verdicts& base;
  const std::map<std::string, bool>& chars;
  struct Key {
    std::string solver;
    unsigned growth, timeout;
    auto operator<=>(const Key&) const = default;
  };
  std::map<Key, std::unique_ptr<Engine>> engines;

  Engine& engine(const std::string& solver, unsigned growth, bool bounded = false) {
    unsigned timeout = options.cbmc.timeoutSeconds;
    // Leave time in round two for a domain witness and a restricted proof.
    // The full query still runs first and any finding still wins.
    if (bounded) timeout = std::min(timeout, std::max(1u, options.retrySeconds / 2));
    auto& e = engines[{solver, growth, timeout}];
    if (!e) {
      auto cbmc = options.cbmc;
      cbmc.rounds = std::max(cbmc.unwind, options.bound + growth) + 1;
      cbmc.solver = solver;
      cbmc.timeoutSeconds = timeout;
      e = std::make_unique<Engine>(std::move(cbmc), options.cache);
      // Resolve versions before starting the shared clock.
      (void)e->cache.configuration();
    }
    return *e;
  }

  // Replay a batch per solver and model, never a mix of solver results
  // from different growth settings. A winner file alone proves nothing.
  void restore(Verdicts& out, const SilverSelection& wanted, const SilverSelection& selected) {
    if (!selected || options.cache.proveAgain) return;
    auto missing = [&](const FunctionFacts& f) {
      const auto& v = out.at(f.usr);
      return wanted(f) && !selected(f) && v.kind == Verdict::Kind::stone && !finding(v)
             && !f.isConsteval && f.contractFor.empty();
    };
    for (unsigned growth : {options.growth, options.retryGrowth}) {
      for (const auto& solver : options.solvers) {
        if (std::ranges::none_of(facts, [&](const auto& entry) { return missing(entry.second); })) return;
        CacheOnly cache(engine(solver, growth).cache, prechecks);
        const auto& model = growth == options.growth ? facts : wide;
        auto replay = base;
        silver(model, replay, cache, 1, missing, missing, {}, chars);
        for (const auto& [id, f] : model) {
          auto& v = replay.at(id);
          if (missing(f) && (v.kind == Verdict::Kind::silver || finding(v)))
            out.at(id) = std::move(v);
        }
      }
      if (options.growth == options.retryGrowth) break;
    }
  }

  // `standalone`: the standalone participant takes part in this round. It
  // is cleared when its answer rules out a later attempt.
  Answer round(const FunctionFacts& f, unsigned stage, const std::vector<std::string>& solvers,
               ProofBudget* budget, const std::optional<Preference>& hint, bool& standalone,
               bool standaloneFirst = false) {
    const unsigned seconds = stage == 1 ? options.firstSeconds : options.retrySeconds;
    std::vector<Answer> answers;
    std::vector<Engine*> participants;
    // Kept apart from `answers`: without a proof it is never the result.
    Answer independent{base.at(f.usr), {}, 0};
    StandaloneAttempt attempted;
    auto announce = [&] {
      if (options.quiet) return;
      std::cerr << "pork: silver: " << f.name << " stage=" << stage << " " << options.standalone->name
                << " budget=" << seconds << "s\n";
    };
    // The lines and the workers follow the starting order.
    if (standalone && standaloneFirst) announce();
    for (const auto& solver : solvers) {
      const bool reversed = hint && hint->solver == solver && hint->growth == options.retryGrowth;
      unsigned growth = (stage == 1) != reversed ? options.growth : options.retryGrowth;
      answers.push_back({base.at(f.usr), solver, growth});
      const auto& root = growth == options.growth ? f : wide.at(f.usr);
      const bool bounded = stage == 2 && root.c && *root.c && !(*root.c)->proofDomain.empty();
      participants.push_back(&engine(solver, growth, bounded));
      if (!options.quiet)
        std::cerr << "pork: silver: " << f.name << " stage=" << stage << " cbmc:" << solver
                  << " growth=" << growth << " budget=" << seconds << "s\n";
    }


    if (standalone && !standaloneFirst) announce();

    std::atomic<bool> stop = false;
    Checks common{prechecks, budget, stop, {}, {}};
    std::mutex mutex;
    std::condition_variable done;
    std::size_t remaining = answers.size() + (standalone ? 1 : 0);
    Answer* first = nullptr;
    std::exception_ptr error;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    auto attempt = [&](std::size_t i) {
      try {
        process::CancelScope cancel(stop);
        auto& a = answers[i];
        const auto& model = a.growth == options.growth ? facts : wide;
        auto verdicts = base;
        Participant participant(participants[i]->cache, common);
        auto root = [&](const FunctionFacts& candidate) { return candidate.usr == f.usr; };
        // One worker keeps the process cancellation scope for all subqueries.
        std::set<std::string> attempted;
        silver(model, verdicts, participant, 1, root, root, {}, chars, 0, /*safetyFirst=*/true, &attempted);
        for (const auto& id : attempted)
          if (id != f.usr) a.dependencies.emplace(id, std::move(verdicts.at(id)));
        a.verdict = std::move(verdicts.at(f.usr));
        a.usedSolver = participant.usedSolver;
        a.fallback = participant.fallback;
        std::lock_guard lock(mutex);
        if (!first && (a.hasFinding() || a.verdict.kind == Verdict::Kind::silver)) {
          first = &a;
          stop = true;
        }
      } catch (...) {
        std::lock_guard lock(mutex);
        error = std::current_exception();
        stop = true;
      }
      std::lock_guard lock(mutex);
      --remaining;
      done.notify_one();
    };
    auto prove = [&] {
      try {
        ProofBudget::Scope scope(budget);
        process::CancelScope cancel(stop);
        if (stop || ProofBudget::expired()) attempted = {StandaloneAttempt::Outcome::stopped, "not started"};
        else attempted = options.standalone->attempt(f, seconds);
      } catch (...) {
        attempted = {StandaloneAttempt::Outcome::inconclusive, "the participant failed"};
      }
      std::lock_guard lock(mutex);
      if (attempted.outcome == StandaloneAttempt::Outcome::proved) {
        independent.verdict.kind = Verdict::Kind::silver;
        independent.verdict.reason.clear();
        independent.verdict.proverNote = attempted.detail;
        independent.standalone = options.standalone->name;
        if (!first) {
          first = &independent;
          stop = true;
        }
      }
      --remaining;
      done.notify_one();
    };
    std::string observation;
    bool expired = false;
    {
      std::vector<std::jthread> workers;
      try {
        // The observer never competes for first or participates in adjudication.
        if (options.observe) workers.emplace_back([&] {
          ProofBudget::Scope scope(budget);
          process::CancelScope cancel(stop);
          try {
            observation = options.observe(f, stage, seconds);
          } catch (...) {
            observation = "pork: esbmc-cpp observer failed";
          }
        });
        if (standalone && standaloneFirst) workers.emplace_back(prove);
        for (std::size_t i = 0; i < answers.size(); ++i) workers.emplace_back(attempt, i);
        if (standalone && !standaloneFirst) workers.emplace_back(prove);
      } catch (...) {
        stop = true;
        throw;
      }
      std::unique_lock lock(mutex);
      if (!done.wait_until(lock, deadline, [&] { return !remaining || stop.load(); })) {
        expired = true;
      }
      // Do not let a diagnostic delay a retry after all provers finish.
      stop = true;
    }
    if (!observation.empty()) std::cerr << observation << "\n";
    if (standalone && attempted.outcome != StandaloneAttempt::Outcome::proved) {
      if (!options.quiet)
        std::cerr << "pork: silver: " << f.name << " stage=" << stage << " " << options.standalone->name
                  << " no proof: " << attempted.detail << "\n";
      standalone = attempted.outcome == StandaloneAttempt::Outcome::stopped;
    }
    if (error) std::rethrow_exception(error);
    // Never hide a concrete finding already reported by another participant.
    for (auto& a : answers)
      if (a.hasFinding()) return std::move(a);
    if (first) return std::move(*first);
    auto& result = answers.front();
    if (expired) {
      result.verdict.limitHit = true;
      result.verdict.reason = "prover failed: cbmc timed out after " + std::to_string(seconds) + " s (raise --silver-timeout)";
    }
    return std::move(result);
  }
};
}  // namespace

SilverPortfolio silverRace(RaceOptions options, IProver& prechecks, PendingProof& gate) {
  return [opts = std::move(options), &prechecks, &gate](const FactsMap& facts, Verdicts& verdicts,
                                                 const SilverSelection& wanted, const SilverSelection& selected,
                                                 const std::map<std::string, bool>& chars,
                                                 const std::function<void(const FunctionFacts&, const ProofResult&)>&
                                                     proofDone) {
    gate.racing = true;
    (void)prechecks.configuration();
    auto wide = facts;
    for (auto& [id, f] : wide)
      if (f.retryC) f.c = *f.retryC;
    const auto base = verdicts;
    Race race{opts, prechecks, facts, wide, base, chars, {}};
    Verdicts dependencies;
    for (const auto& [id, f] : facts) {
      if (!wanted(f) || base.at(id).kind != Verdict::Kind::stone || f.isConsteval || !f.contractFor.empty()) continue;
      if (selected && !selected(f)) {
        verdicts.at(id).reason = "not proved in this run (not chosen by --silver-function)";
        continue;
      }
      ProofBudget clock(opts.budget);
      auto* budget = opts.budget ? &clock : nullptr;
      WinnerFile winner(opts, f);
      auto hint = winner.read();
      auto solvers = opts.solvers;
      if (hint) {
        auto preferred = std::ranges::find(solvers, hint->solver);
        std::rotate(solvers.begin(), preferred, preferred + 1);
        if (!opts.quiet)
          std::cerr << "pork: silver: " << f.name << " preferred=cbmc:" << hint->solver
                    << " growth=" << hint->growth << "\n";
      }
      bool standalone = opts.standalone && closedForStandaloneProof(base.at(id), f) && opts.standalone->admits(f);
      const bool first = standalone && !opts.cache.proveAgain && opts.standalone->preferred(f);
      if (first && !opts.quiet) std::cerr << "pork: silver: " << f.name << " preferred=" << opts.standalone->name << "\n";
      auto a = race.round(f, 1, solvers, budget, hint, standalone, first);
      if (a.verdict.kind != Verdict::Kind::silver && !a.hasFinding()) {
        bool exhausted;
        {
          ProofBudget::Scope scope(budget);
          exhausted = ProofBudget::expired();
          if (exhausted) {
            a.verdict.reason = "prover failed: " + ProofBudget::exhausted().message;
            a.verdict.limitHit = true;
          }
        }
        if (!exhausted) a = race.round(f, 2, solvers, budget, hint, standalone, first);
      }
      if (!opts.quiet && (a.verdict.kind == Verdict::Kind::silver || a.hasFinding()))
        std::cerr << "pork: silver: " << f.name << " winner=" << a.source()
                  << (a.standalone.empty() ? " growth=" + std::to_string(a.growth) : std::string()) << "\n";
      if (a.verdict.kind == Verdict::Kind::silver && a.usedSolver && !a.fallback && !winner.save(a))
        std::cerr << "pork: silver: could not save solver preference for " << f.name << "\n";
      // With a standalone participant, also who decided: it or a solver.
      if (opts.standalone && a.verdict.kind == Verdict::Kind::silver && !a.fallback &&
          (a.usedSolver || !a.standalone.empty()) && !opts.standalone->record(f, a.source()))
        std::cerr << "pork: silver: could not save the winner for " << f.name << "\n";
      // One proof event per function: the answer of the race, not of each
      // participant (the others are stopped). Before the dependencies'
      // verdicts are moved out below: a finding there is the race's too.
      if (proofDone) {
        if (a.verdict.kind == Verdict::Kind::silver)
          proofDone(f, ProofResult{std::vector<ProofFailure>{}});
        else if (a.hasFinding()) {
          ProofFailure failure;
          failure.description = a.verdict.reason;
          proofDone(f, ProofResult{std::vector<ProofFailure>{failure}});
        } else
          proofDone(f, ProofResult{std::unexpected(ProverError{a.verdict.reason})});
      }
      // Collect separately so source order and cache policy cannot erase
      // an actual contract result when the callee was not selected itself.
      if (selected) {
        for (auto& [usr, v] : a.dependencies) {
          if (selected(facts.at(usr))) continue;
          auto it = dependencies.find(usr);
          if (it == dependencies.end() || finding(v) ||
              (!finding(it->second) && v.kind == Verdict::Kind::silver))
            dependencies.insert_or_assign(usr, std::move(v));
        }
      }
      verdicts.at(id) = std::move(a.verdict);
    }
    for (auto& [usr, v] : dependencies) verdicts.at(usr) = std::move(v);
    race.restore(verdicts, wanted, selected);
    for (const auto& [key, e] : race.engines) {
      auto total = e->cache.hits() + e->cache.misses();
      if (total && !opts.quiet)
        std::cerr << "pork: silver: cbmc:" << key.solver << " growth=" << key.growth << " "
                  << e->cache.hits() << " of " << total << " from cache\n";
    }
  };
}
}  // namespace pork
