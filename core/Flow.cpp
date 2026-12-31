#include <bit>
#include <cstdint>
#include "Flow.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>

namespace pork {

namespace {

// Det ett värde beror på: platser (ingångsvärden, anropsresultat) och, för
// BRZ-7, markörer för satser och villkor. Markörerna är en bitmängd: i en
// funktion med tusentals satser bär varje värde många av dem, och som
// strängar blev sammanslagningen kvadratisk i tid och minne.
struct Deps {
  std::set<std::string> names;
  std::vector<std::uint64_t> marks;  // saknade ord är noll

  void insert(const std::string& n) { names.insert(n); }
  // Returnerar om något tillkom.
  bool insert(const Deps& o) {
    std::size_t before = names.size();
    names.insert(o.names.begin(), o.names.end());
    bool changed = names.size() != before;
    if (marks.size() < o.marks.size()) marks.resize(o.marks.size(), 0);
    for (std::size_t i = 0; i < o.marks.size(); ++i) {
      std::uint64_t m = marks[i] | o.marks[i];
      changed |= m != marks[i];
      marks[i] = m;
    }
    return changed;
  }
  void mark(std::size_t id) {
    if (marks.size() <= id / 64) marks.resize(id / 64 + 1, 0);
    marks[id / 64] |= std::uint64_t{1} << (id % 64);
  }
  bool marked(std::size_t id) const { return id / 64 < marks.size() && (marks[id / 64] >> (id % 64) & 1); }
  bool operator==(const Deps& o) const {
    if (names != o.names) return false;
    for (std::size_t i = 0; i < std::max(marks.size(), o.marks.size()); ++i)
      if ((i < marks.size() ? marks[i] : 0) != (i < o.marks.size() ? o.marks[i] : 0)) return false;
    return true;
  }
};

bool within(const std::string& p, const std::string& a) {  // p ligger i a (eller är a)
  return p == a || (p.size() > a.size() && p.starts_with(a) && (p[a.size()] == '.' || p[a.size()] == '['));
}

// Platserna i `vals` som ligger i p (p själv och p.x, p[*] ...): ett
// sammanhängande intervall i den sorterade mappen, från lower_bound(p) så länge
// nyckeln börjar med p (p2 och pa börjar också med p men ligger inte i p).
template <class Map, class F>
void forEachWithin(Map& vals, const std::string& p, F&& f) {
  for (auto it = vals.lower_bound(p); it != vals.end() && it->first.starts_with(p);) {
    auto next = std::next(it);
    if (within(it->first, p)) f(it);
    it = next;
  }
}

std::string rootOf(const std::string& p) {
  return p.substr(0, std::min(p.find('.'), p.find('[')));
}

// Ett tillstånd på en väg: platsernas innehåll (som mängder av ingångsvärden),
// vad som kan ha skrivits och vad som säkert har skrivits.
struct State {
  bool reached = false;
  std::map<std::string, Deps> vals;
  std::set<std::string> written;
  std::set<std::string> always;
  // BRZ-2: what decided that the calls that may throw so far did not
  // (their arguments, and what led to them): a later write happens only
  // then, as a write after `if (c) throw` depends on c.
  Deps passed;
  bool operator==(const State&) const = default;
};

class Analysis {
 public:
  Analysis(const FlowGraph& g, const std::map<std::string, FlowSummary>& callees, bool markers = false)
      : g_(g), callees_(callees), inputs_(g.params.begin(), g.params.end()), markers_(markers) {
    // Markör-id: satserna block för block, sedan ett villkor per block.
    for (const FlowBlock& b : g_.blocks) {
      stmtBase_.push_back(markerCount_);
      markerCount_ += b.stmts.size();
    }
    condBase_ = markerCount_;
    if (markers && !g.noThrow)
      for (std::size_t i = 0; i < g.params.size() && i < g.outputs.size(); ++i)
        if (g.outputs[i]) outputRoots_.insert(g.params[i]);
  }

  // BRZ-7: markörerna ("§b.i" för sats i i block b, "§cb" för villkoret i b)
  // som inte når någon utdata, som anteckningar. Körs med markers = true.
  std::vector<FlowNote> noEffect() const { return noEffect_; }

  FlowSummary run() {
    const std::size_t n = g_.blocks.size();
    postDominators();
    std::vector<Deps> ctl(n), condDeps(n);
    std::vector<State> out(n);
    for (int round = 0; round < 100; ++round) {
      Deps ret;
      out.assign(n, State{});
      throwStates_.clear();
      throwDecides_.clear();
      raisedDeps_.clear();
      std::deque<unsigned> work{g_.entry};
      std::vector<State> in(n);
      in[g_.entry].reached = true;
      while (!work.empty()) {
        unsigned b = work.front();
        work.pop_front();
        State s = in[b];
        transfer(s, g_.blocks[b], ctl[b], ret);
        if (s == out[b] && out[b].reached) continue;
        out[b] = s;
        for (unsigned succ : g_.blocks[b].succs) {
          State merged = merge(in[succ], s);
          if (!(merged == in[succ]) || !out[succ].reached) {
            in[succ] = std::move(merged);
            if (std::find(work.begin(), work.end(), succ) == work.end()) work.push_back(succ);
          }
        }
      }
      // Styrberoenden: villkoren som en block beror på, transitivt.
      std::vector<Deps> nextCond(n), nextCtl(n);
      for (unsigned b = 0; b < n; ++b)
        if (out[b].reached) {
          nextCond[b] = resolve(out[b], g_.blocks[b].cond);
          if (markers_ && g_.blocks[b].succs.size() > 1) nextCond[b].mark(condMarker(b));
        }
      for (bool changed = true; changed;) {
        changed = false;
        for (unsigned b = 0; b < n; ++b)
          for (unsigned a : cd_[b]) {
            changed |= nextCtl[b].insert(nextCond[a]);
            if (a != b) changed |= nextCtl[b].insert(nextCtl[a]);
          }
      }
      if (nextCtl == ctl) {
        // BRZ-2, BRZ-7: a caller that catches an exception sees the outputs
        // as they are where it is thrown, by a throw of the function or by a
        // call of a function of the program that may throw. Those places are
        // exits too: the outputs' flow is that of all exits.
        // In a noexcept function such an exception ends the program
        // instead: the only exit a caller sees is the normal one.
        State exits = in[g_.exit];
        bool throws = !throwStates_.empty();
        for (unsigned b = 0; b < n; ++b)
          if (out[b].reached && b != g_.exit && g_.blocks[b].succs.empty()) {
            if (!g_.noThrow) exits = merge(exits, out[b]);
            throws = true;
          }
        if (!g_.noThrow)
          for (const State& t : throwStates_) exits = merge(exits, t);
        FlowSummary s = summary(exits, ret);
        s.mayThrow = throws && !g_.noThrow;
        if (s.mayThrow) {
          // what decides each throw: the conditions that lead to it and the
          // calls before it that may throw, and each call that may throw
          Deps decides;
          for (const Deps& d : throwDecides_) decides.insert(d);
          for (unsigned b = 0; b < n; ++b)
            if (out[b].reached && b != g_.exit && g_.blocks[b].succs.empty()) {
              decides.insert(ctl[b]);
              decides.insert(out[b].passed);
            }
          s.throwDeps = std::move(decides.names);
        }
        // Ett kast: ett block som nås men inte leder någonstans (inte utgången).
        for (unsigned b = 0; b < n; ++b)
          if (out[b].reached && b != g_.exit && g_.blocks[b].succs.empty()) {
            s.external = true;
            s.outside = true;
            sink_.insert(ctl[b]);
            // En anropare som fångar undantaget ser utdata som de är vid kastet.
            for (std::size_t i = 0; i < g_.params.size(); ++i)
              if (i < g_.outputs.size() && g_.outputs[i])
                for (const std::string& p : out[b].written)
                  if (rootOf(p) == g_.params[i]) {
                    sink_.insert(read(out[b], p));
                  }
          }
        if (sinkExternal_) s.external = true;
        if (outside_) s.outside = true;
        s.port = port_;
        if (markers_) collectNoEffect(out, outputs(exits), ret);
        return s;
      }
      ctl = std::move(nextCtl);
      condDeps = std::move(nextCond);
    }
    FlowSummary s;
    s.why = "flow did not converge";
    return s;
  }

 private:
  // Innehållet i p: närmaste skrivna omslutande plats, annars ingångsvärdet
  // (lokaler har inget), plus det som skrivits inuti p.
  Deps read(const State& s, const std::string& p) const {
    Deps d;
    // Den närmaste omslutande platsen: p själv eller det längsta prefixet av p
    // som slutar före en '.' eller '['.
    auto best = s.vals.find(p);
    for (std::size_t i = p.size(); best == s.vals.end() && i-- > 0;)
      if (p[i] == '.' || p[i] == '[') best = s.vals.find(p.substr(0, i));
    if (best != s.vals.end()) d = best->second;
    else if (inputs_.contains(rootOf(p))) d.insert(p);
    forEachWithin(s.vals, p, [&](auto it) {
      if (it->first != p) d.insert(it->second);
    });
    // Konstanta index (u[1]) och okända (u[*]) kan vara samma element.
    if (p.find('[') != std::string::npos) {
      const std::string root = rootOf(p);
      for (auto it = s.vals.lower_bound(root); it != s.vals.end() && it->first.starts_with(root); ++it)
        if (rootOf(it->first) == root && sameElementMaybe(it->first, p)) d.insert(it->second);
    }
    return d;
  }

  // Två vägar som kan överlappa när ett konstant index och [*] kan vara samma
  // element: lika delar, eller [k] mot [*]; den ena får vara ett prefix.
  static bool sameElementMaybe(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& p) {
      std::vector<std::string> out;
      std::size_t start = 0;
      for (std::size_t i = 1; i <= p.size(); ++i)
        if (i == p.size() || p[i] == '.' || p[i] == '[') {
          out.push_back(p.substr(start, i - start));
          start = i;
        }
      return out;
    };
    std::vector<std::string> x = parts(a), y = parts(b);
    bool indexed = false;
    for (std::size_t i = 0; i < std::min(x.size(), y.size()); ++i) {
      if (x[i] == y[i]) continue;
      if (x[i].starts_with("[") && y[i].starts_with("[") && (x[i] == "[*]" || y[i] == "[*]")) {
        indexed = true;
        continue;
      }
      return false;
    }
    return indexed || x.size() != y.size() || a == b;
  }

  Deps resolve(const State& s, const FlowValues& vs) const {
    Deps d;
    for (const FlowValue& v : vs) {
      if (v.kind == FlowValue::Kind::place && v.place.starts_with(kRaisedPrefix)) {
        // SLV-249: what decided, at the call, whether it throws.
        if (auto it = raisedDeps_.find(static_cast<unsigned>(std::stoul(v.place.substr(std::string_view(kRaisedPrefix).size()))));
            it != raisedDeps_.end())
          d.insert(it->second);
        continue;
      }
      d.insert(read(s, v.kind == FlowValue::Kind::place ? v.place : "#" + std::to_string(v.call)));
    }
    return d;
  }

  // replace: det gamla innehållet ersätts; sure: skrivningen sker säkert.
  // Ett element (v[*]) skrivs alltid svagt: de andra elementen finns kvar.
  void write(State& s, const std::string& p, Deps d, bool replace, bool sure) const {
    if (p.find("[*]") != std::string::npos) {
      d.insert(read(s, p));
      replace = false;
      sure = false;
    }
    if (replace) forEachWithin(s.vals, p, [&](auto it) { s.vals.erase(it); });
    s.vals[p] = std::move(d);
    s.written.insert(p);
    if (sure) s.always.insert(p);
  }

  // `u = t` med en hel plats som högerled kopierar del för del: u.y
  // får t.y:s beroenden, inte allt i t. Annars når en skrivning till t.y
  // u.x när bara u.x läses (BRZ-7 ser verkan där ingen finns).
  template <class With>
  bool copyPlace(State& s, const FlowStmt& st, With& with) const {
    if (!st.partwise || st.values.size() != 1 || st.values[0].kind != FlowValue::Kind::place) return false;
    const std::string& from = st.values[0].place;
    const std::string& to = st.target;
    if (from == to || from.find('[') != std::string::npos || to.find('[') != std::string::npos) return false;
    if (within(from, to) || within(to, from)) return false;
    // Det omslutande värdet (delar utan egen post) och delarnas egna poster.
    Deps base;
    if (auto it = s.vals.find(from); it != s.vals.end()) base = it->second;
    else {
      Deps whole = read(s, from);
      std::vector<std::pair<std::string, Deps>> parts;
      forEachWithin(s.vals, from, [&](auto it) { parts.emplace_back(it->first, it->second); });
      if (!parts.empty()) return false;  // ingen egen post men delar: som förut
      base = std::move(whole);
    }
    std::vector<std::pair<std::string, Deps>> parts;
    bool element = false;
    forEachWithin(s.vals, from, [&](auto it) {
      if (it->first != from) parts.emplace_back(to + it->first.substr(from.size()), it->second);
      element = element || it->first.find('[', from.size()) != std::string::npos;
    });
    if (element) return false;  // element (u[1]) bara i lokala platser
    write(s, to, with(std::move(base)), true, true);
    for (auto& [p, d] : parts) write(s, p, with(std::move(d)), false, true);
    return true;
  }

  std::size_t stmtMarker(std::size_t b, std::size_t i) const { return stmtBase_[b] + i; }
  std::size_t condMarker(std::size_t b) const { return condBase_ + b; }

  // Satser som når en utdata: returvärdet, utdataparametrarna vid utgången,
  // anrop av kod med verkan utanför (sink_), villkoren för ett kast.
  void collectNoEffect(const std::vector<State>& out, const std::vector<std::pair<std::string, Deps>>& outs,
                       const Deps& ret) {
    Deps effective = sink_;
    effective.insert(ret);
    for (const auto& o : outs) effective.insert(o.second);
    for (unsigned b = 0; b < g_.blocks.size(); ++b) {
      if (!out[b].reached) continue;
      const FlowBlock& blk = g_.blocks[b];
      for (std::size_t i = 0; i < blk.stmts.size(); ++i) {
        if (blk.stmts[i].part) continue;  // räknas med satsen den hör till
        const FlowStmt& st = blk.stmts[i];
        if (st.note.what.empty() || st.kind == FlowStmt::Kind::ret || fromEffectfulCall(st)) continue;
        auto reaches = [&](const Deps& deps) {
          if (deps.marked(stmtMarker(b, i))) return true;
          for (std::size_t j = i + 1; j < blk.stmts.size() && blk.stmts[j].part; ++j)
            if (deps.marked(stmtMarker(b, j))) return true;
          return false;
        };
        if (!reaches(effective)) {
          FlowNote note = st.note;
          // A local may contribute to an output without itself outliving the function.
          note.visibleOnThrow = outputRoots_.contains(rootOf(st.target)) && reaches(visibleOnThrow_);
          noEffect_.push_back(std::move(note));
        }
      }
      if (!blk.condNote.what.empty() && (blk.succs.size() > 1 || blk.condChoosesNothing) &&
          !effective.marked(condMarker(b)))
        noEffect_.push_back(blk.condNote);
    }
  }

  // BRZ-7, F4 (beslut 2026-12-04): en initiering av ett anrops resultat
  // (`Loud l(a);`, `int y = ext(a);`) där anropet har verkan utanför (extern
  // kod, port, okänd kod) är ingen sats utan verkan: bara variabeln är
  // oanvänd. Utan verkan utanför (en konstruktor som bara sätter fält) står
  // varningen kvar.
  bool fromEffectfulCall(const FlowStmt& st) const {
    if (st.kind != FlowStmt::Kind::assign) return false;
    return std::ranges::any_of(st.values, [&](const FlowValue& v) {
      return v.kind == FlowValue::Kind::call && effectful_.contains(v.call);
    });
  }

  void transfer(State& s, const FlowBlock& b, const Deps& ctl0, Deps& ret) {
    if (!s.reached) return;
    const std::size_t bi = static_cast<std::size_t>(&b - g_.blocks.data());
    std::size_t index = 0;
    Deps ctl = ctl0;
    auto with = [&](Deps d) {
      d.insert(ctl);
      return d;
    };
    auto observe = [&] {
      if (outputRoots_.empty() || !b.unwindAfter.contains(index)) return;
      for (const auto& root : outputRoots_) visibleOnThrow_.insert(read(s, root));
    };
    for (const FlowStmt& st : b.stmts) {
      observe();
      ctl = ctl0;
      ctl.insert(s.passed);
      if (markers_) ctl.mark(stmtMarker(bi, index));
      ++index;
      switch (st.kind) {
        case FlowStmt::Kind::assign:
          if (!copyPlace(s, st, with)) write(s, st.target, with(resolve(s, st.values)), true, true);
          break;
        case FlowStmt::Kind::weak: {
          Deps d = with(resolve(s, st.values));
          d.insert(read(s, st.target));
          write(s, st.target, std::move(d), false, false);
          break;
        }
        case FlowStmt::Kind::ret: {
          // `return;` har ingen verkan själv: hoppar det över senare
          // skrivningar är de styrberoende av samma villkor.
          if (g_.returnsValue) ret.insert(with(resolve(s, st.values)));
          break;
        }
        case FlowStmt::Kind::call:
          if (mayThrow(st.call)) {
            Deps decides = ctl;
            auto known = st.call.usr.empty() ? callees_.end() : callees_.find(st.call.usr);
            const FlowSummary* callee = known != callees_.end() && known->second.known ? &known->second : nullptr;
            if (callee != nullptr && callee->mayThrow && callee->throwDeps &&
                callee->params.size() == st.call.args.size()) {
              // what decides that the callee throws, in the caller's terms
              for (const std::string& q : *callee->throwDeps) {
                std::string root = rootOf(q);
                auto pos = std::find(callee->params.begin(), callee->params.end(), root);
                if (pos == callee->params.end()) continue;
                decides.insert(argRead(s, st.call, static_cast<std::size_t>(pos - callee->params.begin()), q.substr(root.size())));
              }
            } else {
              // A std function (FlowCall::throws), or a callee without what
              // decides its throws: all it reads.
              for (const FlowValues& a : st.call.args) decides.insert(resolve(s, a));
              for (const std::string& r : st.call.refs)
                if (!r.empty()) decides.insert(read(s, r));
            }
            Deps thrown = decides;
            thrown.insert(s.passed);
            raisedDeps_[st.call.id].insert(thrown);
            call(s, st.call, ctl);
            throwStates_.push_back(s);
            throwDecides_.push_back(std::move(thrown));
            // In a noexcept function a throw ends the program (as a broken
            // PORK_PRE): no later write depends on it not happening.
            if (!g_.noThrow) s.passed.insert(decides);
          } else {
            // SLV-249: a handled call (`!raised#`) of code whose summary is
            // not known may still throw: its handlers depend on what it reads.
            auto known = st.call.usr.empty() ? callees_.end() : callees_.find(st.call.usr);
            if (known == callees_.end() || !known->second.known) {
              Deps reads = ctl;
              reads.insert(s.passed);
              for (const FlowValues& a : st.call.args) reads.insert(resolve(s, a));
              for (const std::string& r : st.call.refs)
                if (!r.empty()) reads.insert(read(s, r));
              raisedDeps_[st.call.id].insert(reads);
            }
            call(s, st.call, ctl);
          }
          break;
      }
    }
    observe();
  }

  // A call of a function of the program that may throw (its summary), or a
  // std function whose exception its arguments decide (FlowCall::throws).
  bool mayThrow(const FlowCall& c) const {
    if (c.throws) return true;
    auto it = c.usr.empty() ? callees_.end() : callees_.find(c.usr);
    return it != callees_.end() && it->second.known && it->second.mayThrow;
  }

  // Det den anropade läser genom argument i. Genom en skrivbar referens till
  // ett element (v[i]) beror läsningen också på indexet som valde elementet.
  Deps argRead(const State& s, const FlowCall& c, std::size_t i, const std::string& sub) const {
    if (i < c.refs.size() && !c.refs[i].empty()) {
      Deps d = read(s, c.refs[i] + sub);
      if (i < c.refIndex.size()) {
        d.insert(resolve(s, c.refIndex[i]));
      }
      return d;
    }
    // Ett argument som är en hel plats (objektet i en const-metod,
    // en värdeparameter) läses del för del: `m.get()` med return <- this.x
    // läser m.x, inte allt i m.
    if (i < c.args.size() && !sub.empty() && c.partwise.contains(static_cast<unsigned>(i)) && c.args[i].size() == 1 &&
        c.args[i][0].kind == FlowValue::Kind::place && c.args[i][0].place.find("[*]") == std::string::npos)
      return read(s, c.args[i][0].place + sub);
    return i < c.args.size() ? resolve(s, c.args[i]) : Deps{};
  }

  void call(State& s, const FlowCall& c, const Deps& ctl) {
    const std::string result = "#" + std::to_string(c.id);
    auto it = c.usr.empty() ? callees_.end() : callees_.find(c.usr);
    const FlowSummary* callee = it != callees_.end() && it->second.known ? &it->second : nullptr;
    // Det den anropade läser genom argument i. Genom en skrivbar referens till
    // ett element (v[i]) beror läsningen också på indexet som valde elementet.
    auto argDeps = [&](std::size_t i, const std::string& sub) { return argRead(s, c, i, sub); };
    // BRZ-2: ett anrop som når en port kan skriva allt utanför funktionen
    // (implementationen håller referenser dit). Efter anropet beror det på
    // det anropet läser, också porten; det gamla värdet kan finnas kvar.
    const bool port = c.port || (callee != nullptr && callee->port);
    if (port) port_ = true;
    Deps portDeps;
    if (port) {
      portDeps = ctl;
      for (std::size_t i = 0; i < c.args.size(); ++i) portDeps.insert(argDeps(i, ""));
      for (const FlowValues& ix : c.refIndex) portDeps.insert(resolve(s, ix));
    }
    auto outsideWrites = [&] {
      if (!port) return;
      for (std::size_t i = 0; i < g_.params.size() && i < g_.outside.size(); ++i) {
        if (!g_.outside[i]) continue;
        Deps d = portDeps;
        d.insert(read(s, g_.params[i]));
        // F1 (granskning 2026-12-04): en egen post inuti parametern (this.x
        // skrivet före anropet) läses före den omslutande, så porten ska
        // finnas med också där, liksom allt den kan läsa.
        forEachWithin(s.vals, g_.params[i], [&](auto it) {
          if (it->first != g_.params[i]) it->second.insert(d);
        });
        write(s, g_.params[i], std::move(d), false, false);
      }
    };
    // BRZ-7, F4: verkan utanför programmets objekt (betrodd egen kod, port, kast).
    const bool outside =
        port || (callee == nullptr ? !c.library : callee->params.size() != c.args.size() || callee->outside);
    if (outside) {
      outside_ = true;
      effectful_.insert(c.id);
    }
    // Kod med verkan utanför utdata (BRZ-7): det som når anropet har verkan.
    if (callee == nullptr || callee->params.size() != c.args.size() || callee->external) {
      sinkExternal_ = true;
      sink_.insert(ctl);
      for (std::size_t i = 0; i < c.args.size(); ++i) sink_.insert(argDeps(i, ""));
      for (const FlowValues& ix : c.refIndex) sink_.insert(resolve(s, ix));
    }
    if (callee == nullptr || callee->params.size() != c.args.size()) {
      // Okänd kod: allt kan bero på allt, varje skrivbar referens kan skrivas.
      Deps all = ctl;
      for (std::size_t i = 0; i < c.args.size(); ++i) all.insert(argDeps(i, ""));
      for (const FlowValues& ix : c.refIndex) all.insert(resolve(s, ix));
      write(s, result, all, true, true);
      for (const std::string& r : c.refs)
        if (!r.empty()) write(s, r, all, true, false);
      outsideWrites();
      return;
    }
    // Sammanfattningen, översatt till anroparens argument. En utdata som
    // kanske skrivs bär redan sitt ingångsvärde (det gamla innehållet).
    auto mapped = [&](const std::set<std::string>& inputs) {
      Deps d = ctl;
      for (const std::string& q : inputs) {
        std::string root = rootOf(q);
        auto pos = std::find(callee->params.begin(), callee->params.end(), root);
        if (pos == callee->params.end()) continue;
        d.insert(argDeps(static_cast<std::size_t>(pos - callee->params.begin()), q.substr(root.size())));
      }
      return d;
    };
    std::vector<std::pair<std::string, Deps>> writes;  // läs allt före skrivningarna
    for (const auto& [o, inputs] : callee->deps) {
      if (o == "return") {
        writes.emplace_back(result, mapped(inputs));
        continue;
      }
      std::string root = rootOf(o);
      auto pos = std::find(callee->params.begin(), callee->params.end(), root);
      std::size_t i = static_cast<std::size_t>(pos - callee->params.begin());
      if (pos == callee->params.end() || i >= c.refs.size() || c.refs[i].empty()) continue;
      writes.emplace_back(c.refs[i] + o.substr(root.size()), mapped(inputs));
    }
    // Indexen som valde elementen (update(i, v[i])) gäller vid bindningen,
    // före anropet: räkna dem innan någon skrivning görs.
    std::vector<Deps> index(c.refIndex.size());
    for (std::size_t i = 0; i < c.refIndex.size(); ++i) index[i] = resolve(s, c.refIndex[i]);
    for (auto& [p, d] : writes) {
      bool sure = p == result;
      for (std::size_t i = 0; i < c.refs.size() && i < index.size(); ++i)
        if (!c.refs[i].empty() && within(p, c.refs[i])) d.insert(index[i]);
      if (!sure)
        for (const std::string& a : callee->always) {
          std::string root = rootOf(a);
          auto pos = std::find(callee->params.begin(), callee->params.end(), root);
          std::size_t i = static_cast<std::size_t>(pos - callee->params.begin());
          if (pos != callee->params.end() && i < c.refs.size() && !c.refs[i].empty() &&
              within(p, c.refs[i] + a.substr(root.size())))
            sure = true;
        }
      write(s, p, std::move(d), true, sure);
    }
    if (!callee->deps.contains("return")) write(s, result, ctl, true, true);
    outsideWrites();
  }

  State merge(const State& a, const State& b) const {
    if (!a.reached) return b;
    if (!b.reached) return a;
    State m;
    m.reached = true;
    std::set<std::string> keys;
    for (const auto& kv : a.vals) keys.insert(kv.first);
    for (const auto& kv : b.vals) keys.insert(kv.first);
    for (const std::string& k : keys) {
      Deps d = read(a, k);
      d.insert(read(b, k));
      m.vals[k] = std::move(d);
    }
    std::set_union(a.written.begin(), a.written.end(), b.written.begin(), b.written.end(),
                   std::inserter(m.written, m.written.end()));
    m.passed = a.passed;
    m.passed.insert(b.passed);
    for (const std::string& p : a.always)
      if (std::ranges::any_of(b.always, [&](const std::string& q) { return within(p, q); })) m.always.insert(p);
    for (const std::string& p : b.always)
      if (std::ranges::any_of(a.always, [&](const std::string& q) { return within(p, q); })) m.always.insert(p);
    return m;
  }

  // Postdominatorer och styrberoenden (b beror på a när en gren från a leder
  // till b men b inte alltid följer efter a).
  //
  // The greatest fixpoint of pdom(b) = {b} ∪ ⋂ pdom(s) over b's successors
  // (only {b} without successors), from "every block": as bit sets, and
  // with the blocks nearest the exit first, so that a function of thousands
  // of branches takes a few rounds of a few words per block instead of
  // rounds of std::set. Any order reaches the same fixpoint.
  void postDominators() {
    const std::size_t n = g_.blocks.size();
    // In a noexcept function a block from which every path ends in a throw
    // ends the program (std::terminate): no branch to it is a condition
    // for what follows, as a broken PORK_PRE is none (BRZ-2). The least
    // fixpoint, so a loop that never ends is not such a block.
    std::vector<char> dying(n, 0);
    if (g_.noThrow)
      for (bool changed = true; changed;) {
        changed = false;
        for (unsigned b = 0; b < n; ++b) {
          if (dying[b] || b == g_.exit) continue;
          const std::vector<unsigned>& ss = g_.blocks[b].succs;
          if (std::ranges::all_of(ss, [&](unsigned x) { return dying[x] != 0; })) {
            dying[b] = 1;
            changed = true;
          }
        }
      }
    std::vector<std::vector<unsigned>> succsOf(n);
    for (unsigned b = 0; b < n; ++b)
      for (unsigned x : g_.blocks[b].succs)
        if (dying[b] || !dying[x]) succsOf[b].push_back(x);
    const std::size_t words = (n + 63) / 64;
    using Bits = std::vector<std::uint64_t>;
    auto has = [](const Bits& v, std::size_t i) { return (v[i / 64] >> (i % 64)) & 1u; };
    Bits all(words, ~std::uint64_t{0});
    if (n % 64 != 0 && words > 0) all.back() = (std::uint64_t{1} << (n % 64)) - 1;
    std::vector<Bits> pdom(n, all);
    if (g_.exit < n) {
      pdom[g_.exit].assign(words, 0);
      pdom[g_.exit][g_.exit / 64] |= std::uint64_t{1} << (g_.exit % 64);
    }
    // Breadth first from the exit against the edges, then the rest.
    std::vector<std::vector<unsigned>> preds(n);
    for (unsigned b = 0; b < n; ++b)
      for (unsigned s : succsOf[b]) preds[s].push_back(b);
    std::vector<unsigned> order;
    std::vector<char> queued(n, 0);
    if (g_.exit < n) {
      order.push_back(g_.exit);
      queued[g_.exit] = 1;
    }
    for (std::size_t i = 0; i < order.size(); ++i)
      for (unsigned p : preds[order[i]])
        if (!queued[p]) {
          queued[p] = 1;
          order.push_back(p);
        }
    for (unsigned b = 0; b < n; ++b)
      if (!queued[b]) order.push_back(b);
    Bits p(words);
    for (bool changed = true; changed;) {
      changed = false;
      for (unsigned b : order) {
        if (b == g_.exit) continue;
        const std::vector<unsigned>& succs = succsOf[b];
        if (succs.empty()) {
          std::fill(p.begin(), p.end(), 0);  // inga efterföljare (når inte utgången)
        } else {
          p = pdom[succs.front()];
          for (std::size_t k = 1; k < succs.size(); ++k)
            for (std::size_t w = 0; w < words; ++w) p[w] &= pdom[succs[k]][w];
        }
        p[b / 64] |= std::uint64_t{1} << (b % 64);
        if (p != pdom[b]) {
          pdom[b].swap(p);
          changed = true;
        }
      }
    }
    cd_.assign(n, {});
    // A block that ends the program still depends on the branches that
    // lead there (BRZ-7: the condition of `if (c) throw` has the effect of
    // ending it): each branch into such a region, and what that region's
    // blocks depend on, in turn.
    if (g_.noThrow) {
      std::deque<unsigned> work;
      for (unsigned a = 0; a < n; ++a)
        if (!dying[a] && g_.blocks[a].succs.size() >= 2)
          for (unsigned x : g_.blocks[a].succs)
            if (dying[x] && cd_[x].insert(a).second) work.push_back(x);
      for (unsigned a = 0; a < n; ++a)
        if (dying[a] && g_.blocks[a].succs.size() >= 2)
          for (unsigned x : g_.blocks[a].succs)
            if (cd_[x].insert(a).second) work.push_back(x);
      while (!work.empty()) {
        unsigned b = work.front();
        work.pop_front();
        for (unsigned x : g_.blocks[b].succs)
          for (unsigned a : std::set<unsigned>(cd_[b]))
            if (cd_[x].insert(a).second) work.push_back(x);
      }
    }
    for (unsigned a = 0; a < n; ++a) {
      if (succsOf[a].size() < 2) continue;
      for (unsigned s : succsOf[a])
        for (std::size_t w = 0; w < words; ++w)
          for (std::uint64_t bits = pdom[s][w]; bits != 0; bits &= bits - 1) {
            const unsigned b = static_cast<unsigned>(w * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
            if (!(has(pdom[a], b) && b != a)) cd_[b].insert(a);
          }
    }
  }

  // Utdataplatserna vid utgången och vad de beror på.
  std::vector<std::pair<std::string, Deps>> outputs(const State& exit) const {
    std::vector<std::pair<std::string, Deps>> out;
    if (!exit.reached) return out;
    for (std::size_t i = 0; i < g_.params.size(); ++i) {
      if (i >= g_.outputs.size() || !g_.outputs[i]) continue;
      for (const std::string& p : exit.written) {
        if (rootOf(p) != g_.params[i]) continue;
        // Inuti en plats som alltid skrivs: den platsens rad säger allt.
        bool covered = false;
        for (const std::string& a : exit.written)
          if (a != p && within(p, a) && exit.always.contains(a)) covered = true;
        if (!covered) out.emplace_back(p, read(exit, p));
      }
    }
    return out;
  }

  FlowSummary summary(const State& exit, const Deps& ret) const {
    FlowSummary s;
    s.known = true;
    s.params = g_.params;
    if (g_.returnsValue) s.deps["return"] = ret.names;
    for (auto& [p, d] : outputs(exit)) {
      s.deps[p] = std::move(d.names);
      if (std::ranges::any_of(exit.always, [&](const std::string& a) { return within(p, a); }))
        s.always.insert(p);
    }
    return s;
  }

  const FlowGraph& g_;
  const std::map<std::string, FlowSummary>& callees_;
  std::set<std::string> inputs_;
  std::vector<std::set<unsigned>> cd_;
  bool markers_ = false;
  std::vector<std::size_t> stmtBase_;
  std::size_t markerCount_ = 0, condBase_ = 0;
  Deps sink_;                 // når kod med verkan utanför (anrop, kast)
  std::set<unsigned> effectful_;  // anrop (FlowCall::id) med verkan utanför
  bool sinkExternal_ = false;  // ett sådant anrop finns
  bool outside_ = false;       // BRZ-7, F4: ett anrop med verkan utanför programmets objekt
  bool port_ = false;          // BRZ-2: ett anrop som når en port finns
  std::vector<FlowNote> noEffect_;
  std::set<std::string> outputRoots_;
  Deps visibleOnThrow_;
  std::vector<State> throwStates_;
  // SLV-249: per call that may throw, what decided that it throws
  std::map<unsigned, Deps> raisedDeps_;
  std::vector<Deps> throwDecides_;  // what decided each call in throwStates_ to throw  // the state after each call that may throw
};

}  // namespace

namespace {
// De anropade funktionerna och funktionens egna lambdor (som bara den
// anropar). Lambdorna räknas om varje varv, med samma anropade funktioner.
const std::map<std::string, FlowSummary>& withClosures(const FlowGraph& g,
                                                       const std::map<std::string, FlowSummary>& callees,
                                                       std::map<std::string, FlowSummary>& storage) {
  if (g.closures.empty()) return callees;
  storage = callees;
  for (const auto& c : g.closures) storage[c.usr] = summarize(c.body.front(), callees);
  return storage;
}
}  // namespace

namespace {
// The functions a graph calls, its lambdas' calls included.
void calledBy(const FlowGraph& g, std::set<std::string>& out) {
  for (const FlowBlock& b : g.blocks)
    for (const FlowStmt& st : b.stmts)
      if (st.kind == FlowStmt::Kind::call && !st.call.usr.empty()) out.insert(st.call.usr);
  for (const FlowClosure& c : g.closures)
    for (const FlowGraph& body : c.body) calledBy(body, out);
}

bool callsItself(const FlowGraph& g, const std::string& usr) {
  std::set<std::string> called;
  calledBy(g, called);
  return called.contains(usr);
}

// Tarjan's strongly connected components of the calls between the graphs,
// each after the components it calls. Iterative, so that a long chain of
// calls does not exhaust the stack.
std::vector<std::vector<std::string>> calleesFirst(const std::map<std::string, FlowGraph>& graphs) {
  std::vector<std::string> names;
  std::map<std::string, std::size_t> index;
  for (const auto& [usr, g] : graphs) {
    index.emplace(usr, names.size());
    names.push_back(usr);
  }
  std::vector<std::vector<std::size_t>> edges(names.size());
  for (std::size_t i = 0; i < names.size(); ++i) {
    std::set<std::string> called;
    calledBy(graphs.at(names[i]), called);
    for (const std::string& c : called)
      if (auto it = index.find(c); it != index.end()) edges[i].push_back(it->second);
  }
  constexpr std::size_t unseen = static_cast<std::size_t>(-1);
  std::vector<std::size_t> order(names.size(), unseen), low(names.size(), 0);
  std::vector<bool> onStack(names.size(), false);
  std::vector<std::size_t> stack;
  std::vector<std::vector<std::string>> out;
  std::size_t next = 0;
  for (std::size_t root = 0; root < names.size(); ++root) {
    if (order[root] != unseen) continue;
    std::vector<std::pair<std::size_t, std::size_t>> work{{root, 0}};  // node, next edge
    order[root] = low[root] = next++;
    stack.push_back(root);
    onStack[root] = true;
    while (!work.empty()) {
      auto& [v, e] = work.back();
      if (e < edges[v].size()) {
        std::size_t w = edges[v][e++];
        if (order[w] == unseen) {
          order[w] = low[w] = next++;
          stack.push_back(w);
          onStack[w] = true;
          work.emplace_back(w, 0);
        } else if (onStack[w]) {
          low[v] = std::min(low[v], order[w]);
        }
        continue;
      }
      std::size_t done = v;
      work.pop_back();
      if (!work.empty()) low[work.back().first] = std::min(low[work.back().first], low[done]);
      if (low[done] != order[done]) continue;
      std::vector<std::string> component;
      std::size_t w = unseen;
      do {
        w = stack.back();
        stack.pop_back();
        onStack[w] = false;
        component.push_back(names[w]);
      } while (w != done);
      std::ranges::sort(component);
      out.push_back(std::move(component));
    }
  }
  return out;
}
}  // namespace

FlowSummary summarize(const FlowGraph& g, const std::map<std::string, FlowSummary>& callees) {
  if (!g.unsupported.empty()) {
    FlowSummary s;
    s.why = g.unsupported;
    return s;
  }
  std::map<std::string, FlowSummary> storage;
  return Analysis(g, withClosures(g, callees, storage)).run();
}

std::map<std::string, FlowSummary> computeFlows(const std::map<std::string, FlowGraph>& graphs,
                                                const std::map<std::string, FlowSummary>& fixed) {
  // Från botten: varje utdata skrivs säkert och beror på inget. Beroendena
  // kan bara växa och de säkra skrivningarna bara krympa, så fixpunkten nås.
  std::map<std::string, FlowSummary> s;
  for (const auto& [usr, f] : fixed)
    if (!graphs.contains(usr)) s[usr] = f;
  auto withoutFixed = [&](std::map<std::string, FlowSummary> out) {
    for (const auto& [usr, f] : fixed)
      if (!graphs.contains(usr)) out.erase(usr);
    return out;
  };
  for (const auto& [usr, g] : graphs) {
    FlowSummary b;
    if (!g.unsupported.empty()) {
      b.why = g.unsupported;
    } else {
      b.known = true;
      b.params = g.params;
      if (g.returnsValue) b.deps["return"] = {};
      for (std::size_t i = 0; i < g.params.size(); ++i)
        if (i < g.outputs.size() && g.outputs[i]) {
          b.deps[g.params[i]] = {};
          b.always.insert(g.params[i]);
        }
    }
    s[usr] = std::move(b);
  }
  // The call graph's strongly connected components, callees first: a
  // function without recursion is summarized once, after what it calls; a
  // recursive component iterates by itself. A component that does not
  // converge is unknown, and so only it and its callers.
  for (const std::vector<std::string>& component : calleesFirst(graphs)) {
    bool converged = false;
    for (int round = 0; round < 100 && !converged; ++round) {
      bool changed = false;
      for (const std::string& usr : component) {
        const FlowGraph& g = graphs.at(usr);
        if (!g.unsupported.empty()) continue;
        FlowSummary next = summarize(g, s);
        if (!(next == s[usr])) {
          s[usr] = std::move(next);
          changed = true;
        }
      }
      // One pass suffices for a function that does not call itself: its
      // callees are final.
      converged = !changed || (component.size() == 1 && !callsItself(graphs.at(component.front()), component.front()));
    }
    if (converged) continue;
    for (const std::string& usr : component)
      if (FlowSummary& f = s[usr]; f.known) {
        f = FlowSummary{};
        f.why = "flow did not converge";
      }
  }
  return withoutFixed(std::move(s));
}

std::string describe(const FlowNote& n) { return n.what + " at line " + std::to_string(n.line); }

void findNoEffect(const std::map<std::string, FlowGraph>& graphs, std::map<std::string, FlowSummary>& flows,
                  const std::map<std::string, FlowSummary>& fixed) {
  std::map<std::string, FlowSummary> callees = flows;
  for (const auto& [usr, f] : fixed) callees.try_emplace(usr, f);
  for (const auto& [usr, g] : graphs) {
    auto it = flows.find(usr);
    if (it == flows.end() || !it->second.known || !g.unsupported.empty()) continue;
    std::map<std::string, FlowSummary> storage;
    Analysis a(g, withClosures(g, callees, storage), true);
    a.run();
    it->second.noEffect = a.noEffect();
  }
}

namespace {
// "d.value@Derived" -> "d.value"; qualified: "d.Derived::value".
std::string shown(const std::string& p, bool qualified) {
  std::string out;
  for (std::size_t i = 0; i < p.size();) {
    std::size_t at = p.find('@', i);
    if (at == std::string::npos) {
      out += p.substr(i);
      break;
    }
    std::size_t end = std::min(p.find('.', at), p.find('[', at));
    if (end == std::string::npos) end = p.size();
    std::size_t start = p.rfind('.', at);
    start = start == std::string::npos || start < i ? i : start + 1;
    out += p.substr(i, start - i);
    std::string name = p.substr(start, at - start), cls = p.substr(at + 1, end - at - 1);
    out += qualified ? cls + "::" + name : name;
    i = end;
  }
  return out;
}
}  // namespace

std::string checkRequirement(const FlowSummary& s, const FlowRequirement& r) {
  if (!r.error.empty()) return r.error;
  if (!s.known) return "flow not computed: " + s.why;
  auto inside = [](const std::string& p, const std::string& q) {
    return p == q || (p.size() > q.size() && p.starts_with(q) && (p[q.size()] == '.' || p[q.size()] == '['));
  };
  // Det utdatan och dess delar beror på. En del som ingen skrivning täcker
  // behåller sitt ingångsvärde.
  std::set<std::string> deps;
  bool whole = false;  // en skrivning som alltid sker täcker hela utdatan
  for (const auto& [o, d] : s.deps)
    if (inside(o, r.output) || inside(r.output, o)) {
      deps.insert(d.begin(), d.end());
      if (inside(r.output, o) && s.always.contains(o)) whole = true;
    }
  // Eller så skrivs varje fält (rekursivt) på varje normal returväg.
  auto covered = [&](auto& self, const std::string& p) -> bool {
    if (s.always.contains(p)) return true;
    auto it = r.parts.find(p);
    return it != r.parts.end() && !it->second.empty() &&
           std::ranges::all_of(it->second, [&](const std::string& f) { return self(self, f); });
  };
  if (!whole && r.output != "return") whole = covered(covered, r.output);
  if (!whole && r.output != "return") deps.insert(r.output);
  const std::string who = r.output == "return" ? "the result" : shown(r.output, false);
  std::vector<std::string> bad;
  for (const std::string& d : deps)
    if (std::ranges::none_of(r.allowed, [&](const std::string& a) { return inside(d, a); })) bad.push_back(d);
  if (bad.empty()) return "";
  std::string out = who + " depends on " + shown(bad.front(), false) + ", which PORK_DEPENDS does not allow";
  if (bad.size() > 1) out += " (+" + std::to_string(bad.size() - 1) + " more)";
  return out;
}

std::vector<std::string> flowLines(const FlowSummary& s) {
  std::vector<std::string> out;
  // Två olika platser som skulle se likadana ut (skuggade fält): med klass.
  std::map<std::string, std::set<std::string>> byText;
  for (const auto& [o, d] : s.deps) {
    byText[shown(o, false)].insert(o);
    for (const std::string& x : d) byText[shown(x, false)].insert(x);
  }
  auto show = [&](const std::string& p) { return shown(p, byText[shown(p, false)].size() > 1); };
  auto line = [&](const std::string& o0, const std::set<std::string>& d0) {
    std::string o = o0 == "return" ? o0 : show(o0);
    std::set<std::string> d;
    for (const std::string& x : d0) d.insert(show(x));
    std::string t = o + " <- ";
    if (d.empty()) t += "nothing";
    const char* sep = "";
    for (const std::string& x : d) {
      t += sep + x;
      sep = ", ";
    }
    return t;
  };
  if (auto it = s.deps.find("return"); it != s.deps.end()) out.push_back(line("return", it->second));
  for (const auto& [o, d] : s.deps) {
    if (o == "return") continue;
    out.push_back(line(o, d) + (s.always.contains(o) ? " (always written)" : " (maybe written)"));
  }
  for (const FlowNote& n : s.noEffect) out.push_back("no effect: " + describe(n));
  return out;
}

}  // namespace pork
