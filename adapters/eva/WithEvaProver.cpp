#include "WithEvaProver.hpp"
#include "ProofBudget.hpp"

#include "ProverProcess.hpp"

#include <optional>
#include <thread>

namespace pork {

namespace {
bool proved(const ProofResult& r) { return r && r->empty(); }
}  // namespace

ProofResult WithEvaProver::runEva(const std::string& program) {
  ++evaRuns_;
  return eva_.prove(program);
}

ProofResult WithEvaProver::prove(const std::string& program) {
  if (program.starts_with("#define PORK_REACH_") || program.contains(kGoldMarker) || program.contains(kUniqueMarker)) return other_.prove(program);
  ++programs_;
  switch (order_) {
    case EvaOrder::First: return first(program);
    case EvaOrder::After: return after(program);
    case EvaOrder::Race: return race(program);
  }
  return other_.prove(program);
}

ProofResult WithEvaProver::first(const std::string& program) {
  ProofResult e = runEva(program);
  if (proved(e)) {
    ++provedByEva_;
    return e;
  }
  return other_.prove(program);
}

ProofResult WithEvaProver::after(const std::string& program) {
  ProofResult o = other_.prove(program);
  if (o) return o;  // bevisat eller fynd: den andras svar gäller
  ProofResult e = runEva(program);
  if (proved(e)) {
    ++provedByEva_;
    return e;
  }
  return o;
}

// Eva i en egen tråd, den andra i den här. Ett Eva-bevis avbryter den andra
// (process::CancelScope); ett svar från den andra avbryter Eva. Ger den andra
// inget svar (timeout, minne, fel) väntar vi in Eva.
ProofResult WithEvaProver::race(const std::string& program) {
  std::atomic<bool> stopEva = false, stopOther = false;
  std::optional<ProofResult> e;
  std::thread evaThread([&, budget = ProofBudget::current()] {
    ProofBudget::Scope clock(budget);
    process::CancelScope scope(stopEva);
    ProofResult r = runEva(program);
    if (proved(r)) stopOther = true;
    e = std::move(r);
  });
  // Fynd 10 (granskning av bevisarna 2026-12-04): kastar den andra, stoppa
  // och vänta in Eva-tråden innan undantaget går vidare (annars terminate).
  struct JoinEva {
    std::atomic<bool>& stop;
    std::thread& thread;
    ~JoinEva() {
      if (!thread.joinable()) return;
      stop = true;
      thread.join();
    }
  } joinEva{stopEva, evaThread};
  ProofResult o = [&] {
    process::CancelScope scope(stopOther);
    return other_.prove(program);
  }();
  if (o) stopEva = true;  // den andras svar gäller (även om Eva hann bevisa)
  evaThread.join();
  if (o) return o;
  if (proved(*e)) {
    ++provedByEva_;
    return *e;
  }
  return o;
}

std::string WithEvaProver::configuration() const {
  // Båda påverkar svaret: ett Eva-bevis ersätter den andras uteblivna svar.
  // Ordningen ändrar inte domen men ingår ändå (en cache per ordning, enkelt att mäta).
  const char* order = order_ == EvaOrder::First ? "first" : order_ == EvaOrder::After ? "after" : "race";
  return std::string("with-eva ") + order + "\n" + eva_.configuration() + "\nother\n" + other_.configuration();
}

}  // namespace pork
