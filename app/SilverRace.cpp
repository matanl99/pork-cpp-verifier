#include "SilverRace.hpp"

#include "ProverProcess.hpp"
#include "ProofBudget.hpp"
#include "Reasons.hpp"
#include "Silver.hpp"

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
  std::map<std::string, ProofResult> answers;

  ProofResult run(const std::string& p) {
    std::lock_guard lock(mutex);
    if (stop) return std::unexpected(ProverError{"portfolio cancelled"});
    auto [it, first] = answers.try_emplace(p);
    if (first) it->second = prover.prove(p);
    return it->second;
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

  std::string source() const {
    if (fallback) return "fallback";
    return usedSolver ? "cbmc:" + solver : "prechecks";
  }
};

struct Race {
  const RaceOptions& options;
  IProver& prechecks;
  const FactsMap& facts;
  const FactsMap& wide;
  const Verdicts& base;
  const std::map<std::string, bool>& chars;
  std::map<std::pair<std::string, unsigned>, std::unique_ptr<Engine>> engines;

  Engine& engine(const std::string& solver, unsigned growth) {
    auto& e = engines[{solver, growth}];
    if (!e) {
      auto cbmc = options.cbmc;
      cbmc.rounds = std::max(cbmc.unwind, options.bound + growth) + 1;
      cbmc.solver = solver;
      e = std::make_unique<Engine>(std::move(cbmc), options.cache);
      // Resolve versions before starting the shared clock.
      (void)e->cache.configuration();
    }
    return *e;
  }

  Answer round(const FunctionFacts& f, unsigned stage, const std::vector<std::string>& solvers,
               ProofBudget* budget) {
    const unsigned seconds = stage == 1 ? options.firstSeconds : options.retrySeconds;
    std::vector<Answer> answers;
    std::vector<Engine*> participants;
    for (const auto& solver : solvers) {
      unsigned growth = stage == 1 ? options.growth : options.retryGrowth;
      answers.push_back({base.at(f.usr), solver, growth});
      participants.push_back(&engine(solver, growth));
      std::cerr << "pork: silver: " << f.name << " stage=" << stage << " cbmc:" << solver
                << " growth=" << growth << " budget=" << seconds << "s\n";
    }

    std::atomic<bool> stop = false;
    Checks common{prechecks, budget, stop, {}, {}};
    std::mutex mutex;
    std::condition_variable done;
    std::size_t remaining = answers.size();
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
        silver(model, verdicts, participant, 1, root, root, {}, chars, 0, /*safetyFirst=*/true);
        a.verdict = std::move(verdicts.at(f.usr));
        a.usedSolver = participant.usedSolver;
        a.fallback = participant.fallback;
        std::lock_guard lock(mutex);
        if (!first && (finding(a.verdict) || a.verdict.kind == Verdict::Kind::silver)) {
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
    bool expired = false;
    {
      std::vector<std::jthread> workers;
      try {
        for (std::size_t i = 0; i < answers.size(); ++i) workers.emplace_back(attempt, i);
      } catch (...) {
        stop = true;
        throw;
      }
      std::unique_lock lock(mutex);
      if (!done.wait_until(lock, deadline, [&] { return !remaining || stop.load(); })) {
        expired = true;
        stop = true;
      }
    }
    if (error) std::rethrow_exception(error);
    // Never hide a concrete finding already reported by another participant.
    for (auto& a : answers)
      if (finding(a.verdict)) return std::move(a);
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

SilverPortfolio silverRace(RaceOptions options, IProver& prechecks) {
  return [opts = std::move(options), &prechecks](const FactsMap& facts, Verdicts& verdicts,
                                                 const SilverSelection& wanted, const SilverSelection& selected,
                                                 const std::map<std::string, bool>& chars) {
    (void)prechecks.configuration();
    auto wide = facts;
    for (auto& [id, f] : wide)
      if (f.retryC) f.c = *f.retryC;
    const auto base = verdicts;
    Race race{opts, prechecks, facts, wide, base, chars, {}};
    for (const auto& [id, f] : facts) {
      if (!wanted(f) || base.at(id).kind != Verdict::Kind::stone || f.isConsteval || !f.contractFor.empty()) continue;
      if (selected && !selected(f)) {
        verdicts.at(id).reason = "not proved in this run (not chosen by --silver-function)";
        continue;
      }
      ProofBudget clock(opts.budget);
      auto* budget = opts.budget ? &clock : nullptr;
      auto a = race.round(f, 1, opts.solvers, budget);
      if (a.verdict.kind != Verdict::Kind::silver && !finding(a.verdict)) {
        bool exhausted;
        {
          ProofBudget::Scope scope(budget);
          exhausted = ProofBudget::expired();
          if (exhausted) {
            a.verdict.reason = "prover failed: " + ProofBudget::exhausted().message;
            a.verdict.limitHit = true;
          }
        }
        if (!exhausted) a = race.round(f, 2, opts.solvers, budget);
      }
      if (a.verdict.kind == Verdict::Kind::silver || finding(a.verdict))
        std::cerr << "pork: silver: " << f.name << " winner=" << a.source()
                  << " growth=" << a.growth << "\n";
      verdicts.at(id) = std::move(a.verdict);
    }
    for (const auto& [key, e] : race.engines) {
      auto total = e->cache.hits() + e->cache.misses();
      if (total)
        std::cerr << "pork: silver: cbmc:" << key.first << " growth=" << key.second << " "
                  << e->cache.hits() << " of " << total << " from cache\n";
    }
  };
}
}  // namespace pork
