#include "LoanSummaries.hpp"
#include "ReadFile.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

namespace pork {

namespace {

std::vector<std::string> words(std::string_view line) {
  std::vector<std::string> out;
  std::istringstream in{std::string(line)};
  for (std::string w; in >> w;) out.push_back(w);
  return out;
}

using Param = LoanSummaries::Param;

bool hasRange(const std::vector<Param>& ps) { return std::ranges::find(ps, Param::range) != ps.end(); }

bool matches(const LoanSummaries::Shape& shape, const std::vector<Param>& ps) {
  if (hasRange(ps) && !hasRange(shape.params)) return false;
  // STN-77, STN-204: an overload with an execution policy first has its
  // iterators one position later; a line without `policy` first, written
  // for the overload without it, would give its roles to the wrong
  // arguments. Only a line for the policy form matches it.
  if (!ps.empty() && ps.front() == Param::policy && (shape.params.empty() || shape.params.front() != Param::policy))
    return false;
  if (ps.size() < shape.params.size() || (!shape.more && ps.size() != shape.params.size())) return false;
  return std::equal(shape.params.begin(), shape.params.end(), ps.begin(),
                    [](Param s, Param p) { return s == Param::any || s == p; });
}

// Mer specifik först: exakt form före öppen, sedan fler parametrar.
bool moreSpecific(const LoanSummaries::Shape& a, const LoanSummaries::Shape& b) {
  if (a.more != b.more) return !a.more;
  return a.params.size() > b.params.size();
}

// `erase(iterator)` -> ("erase", {{iterator}, false}); `f(range,...)` -> ("f", {{range}, true}).
// `operator()` har ingen form.
std::expected<std::pair<std::string, LoanSummaries::Shape>, std::string> splitShape(const std::string& w) {
  if (w.ends_with("operator()")) return std::pair{w, LoanSummaries::Shape{}};
  // The parentheses of a call operator's name are not those of a shape.
  std::size_t from = w.find("operator()");
  from = from == std::string::npos ? 0 : from + 10;
  auto open = w.find('(', from);
  if (open == std::string::npos) {
    if (w.find(')', from) != std::string::npos)
      return std::unexpected("unknown parameter shape in '" + w + "' (')' without '(')");
    return std::pair{w, LoanSummaries::Shape{}};
  }
  if (open == 0 || !w.ends_with(")") || w.find_first_of("()", open + 1) != w.size() - 1)
    return std::unexpected("unknown parameter shape in '" + w + "' (a name and one pair of parentheses)");
  LoanSummaries::Shape shape{{}, false};
  std::string items = w.substr(open + 1, w.size() - open - 2);
  // C10 (granskning 2026-12-04): getline släpper ett avslutande tomt fält.
  if (items.empty() || items.ends_with(','))
    return std::unexpected("unknown parameter shape in '" + w + "' (empty parameter)");
  std::istringstream in(items);
  std::vector<std::string> parts;
  for (std::string part; std::getline(in, part, ',');) parts.push_back(part);
  for (std::size_t k = 0; k < parts.size(); ++k) {
    if ((parts[k] == "iterator" || parts[k] == "range" || parts[k] == "any" || parts[k] == "policy") && !shape.more) {
      shape.params.push_back(parts[k] == "range"    ? Param::range
                             : parts[k] == "any"    ? Param::any
                             : parts[k] == "policy" ? Param::policy
                                                    : Param::iterator);
    } else if (parts[k] == "..." && k + 1 == parts.size() && !shape.params.empty()) {
      shape.more = true;
    } else {
      return std::unexpected("unknown parameter shape in '" + w + "' (iterator, range, any, policy, ..., ending with '...')");
    }
  }
  if (shape.params.empty()) return std::unexpected("unknown parameter shape in '" + w + "'");
  return std::pair{w.substr(0, open), shape};
}

}  // namespace

std::optional<LoanRule> LoanSummaries::find(const Query& q) const {
  std::vector<std::string> names = {q.qualified, q.name};
  if (q.isConst) names.push_back("<const>");
  if (q.isConstructor) names.push_back("<ctor>");
  for (const std::string& n : names) {
    if (n.empty()) continue;
    const LoanRule* best = nullptr;
    Shape bestShape;
    for (auto it = rules_.lower_bound({q.category, n, Shape{{}, false}});
         it != rules_.end() && std::get<0>(it->first) == q.category && std::get<1>(it->first) == n; ++it) {
      const Shape& s = std::get<2>(it->first);
      if (!matches(s, q.params)) continue;
      if (best == nullptr || moreSpecific(s, bestShape)) {
        best = &it->second;
        bestShape = s;
      }
    }
    if (best != nullptr) return *best;
  }
  return std::nullopt;
}

std::optional<LoanEffect> loanEffectNamed(std::string_view word) {
  static const std::map<std::string, LoanEffect, std::less<>> effects = {
      {"default", LoanEffect::standard}, {"reads", LoanEffect::reads},       {"access", LoanEffect::access},
      {"self", LoanEffect::self},        {"writeAccess", LoanEffect::writeAccess},
      {"identity", LoanEffect::identity}, {"insert", LoanEffect::insert}};
  auto it = effects.find(word);
  if (it == effects.end()) return std::nullopt;
  return it->second;
}

std::expected<void, std::string> LoanSummaries::parse(std::string_view text, const std::string& source) {
  static const std::map<std::string, Category> categories = {
      {"owner", Category::owner}, {"pointer", Category::pointer}, {"free", Category::free}};
  std::set<Key> seen;
  std::set<std::string> seenCalls;
  std::istringstream in{std::string(text)};
  unsigned lineNo = 0;
  for (std::string line; std::getline(in, line);) {
    ++lineNo;
    if (auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
    std::vector<std::string> w = words(line);
    if (w.empty()) continue;
    std::string where = source + ":" + std::to_string(lineNo);
    auto fail = [&](const std::string& why) { return std::unexpected(where + ": " + why); };

    if (w[0] == "calls") {  // STN-79
      if (w.size() == 1) return fail("no names after 'calls'");
      for (auto n = w.begin() + 1; n != w.end(); ++n) {
        if (*n == ":" || n->find('(') != std::string::npos) return fail("'calls' takes only qualified names");
        if (!seenCalls.insert(*n).second) return fail("'" + *n + "' is listed twice for calls");
        calls_.insert(*n);
      }
      continue;
    }
    if (w[0] == "orders") {  // STN-177
      if (w.size() == 1) return fail("no names after 'orders'");
      for (auto n = w.begin() + 1; n != w.end(); ++n) {
        if (*n == ":" || n->find('(') != std::string::npos) return fail("'orders' takes only qualified names");
        if (!orders_.insert(*n).second) return fail("'" + *n + "' is listed twice for orders");
      }
      continue;
    }
    if (w[0] == "reads") {  // STN-189
      if (w.size() == 1) return fail("no names after 'reads'");
      for (auto n = w.begin() + 1; n != w.end(); ++n) {
        if (*n == ":" || n->find('(') != std::string::npos) return fail("'reads' takes only qualified names");
        if (!reads_.insert(*n).second) return fail("'" + *n + "' is listed twice for reads");
      }
      continue;
    }
    auto cat = categories.find(w[0]);
    if (cat == categories.end()) return fail("unknown category '" + w[0] + "' (owner, pointer, free, calls, orders, reads)");
    auto colon = std::find(w.begin(), w.end(), ":");
    if (colon == w.end()) return fail("missing ':' before the effect");
    if (colon == w.begin() + 1) return fail("no names before ':'");
    if (colon + 1 == w.end()) return fail("no effect after ':'");
    std::optional<LoanEffect> eff = loanEffectNamed(*(colon + 1));
    if (!eff) return fail("unknown effect '" + *(colon + 1) + "'");
    LoanRule rule{*eff, false, false, false, false, where, {}, false, std::nullopt};
    for (auto m = colon + 2; m != w.end(); ++m) {
      if (*m == "position") rule.position = true;
      else if (*m == "range") rule.range = true;
      else if (*m == "consumes") rule.consumes = true;
      else if (*m == "forwards") rule.forwards = true;
      else if (*m == "copies") rule.copies = true;
      else if (*m == "nonEmpty") rule.nonEmpty = true;
      else if (*m == "resultNonEmpty") rule.resultNonEmpty = true;
      else if (*m == "resultNullIfEmpty") rule.resultNullIfEmpty = true;
      else if (*m == "keepsElements") rule.keepsElements = true;
      else if (*m == "insertsArguments") rule.insertsArguments = true;
      else if (*m == "pairArguments") rule.pairArguments = true;
      else if (*m == "nodeArguments") rule.nodeArguments = true;
      else if (*m == "swaps") rule.swaps = true;
      else if (*m == "exchanges") rule.exchanges = true;
      else if (*m == "copiesIn") rule.copiesIn = true;
      else if (*m == "keepsValues") rule.keepsValues = true;
      else if (*m == "invalidatesIterators") rule.invalidatesIterators = true;
      else if (*m == "resets") rule.resets = true;
      else if (*m == "holdsWhole") rule.holdsWhole = true;
      else if (*m == "resultInEach") rule.resultInEach = true;
      else if (*m == "fills") rule.fills = true;
      else if (unsigned i = 0, j = 0; std::sscanf(m->c_str(), "interval(%u,%u)", &i, &j) == 2 &&
                                      *m == "interval(" + std::to_string(i) + "," + std::to_string(j) + ")" && i < j)
        rule.intervals.emplace_back(i, j);
      else if (unsigned i = 0, j = 0; std::sscanf(m->c_str(), "sameAs(%u,%u)", &i, &j) == 2 &&
                                      *m == "sameAs(" + std::to_string(i) + "," + std::to_string(j) + ")" && i < j)
        rule.sameAs.emplace_back(i, j);
      else if (unsigned i = 0, j = 0; std::sscanf(m->c_str(), "bothInput(%u,%u)", &i, &j) == 2 &&
                                      *m == "bothInput(" + std::to_string(i) + "," + std::to_string(j) + ")" && i < j)
        rule.bothInput.emplace_back(i, j);
      else if (unsigned i = 0, j = 0; std::sscanf(m->c_str(), "positionIn(%u,%u)", &i, &j) == 2 &&
                                      *m == "positionIn(" + std::to_string(i) + "," + std::to_string(j) + ")" && i < j)
        rule.positionIn.emplace_back(i, j);
      else if (unsigned i = 0, j = 0; std::sscanf(m->c_str(), "beginOf(%u,%u)", &i, &j) == 2 &&
                                      *m == "beginOf(" + std::to_string(i) + "," + std::to_string(j) + ")" && i < j)
        rule.beginOf.emplace_back(i, j);
      else if (unsigned i = 0, j = 0; std::sscanf(m->c_str(), "before(%u,%u)", &i, &j) == 2 &&
                                      *m == "before(" + std::to_string(i) + "," + std::to_string(j) + ")" && i < j)
        rule.before.emplace_back(i, j);
      else if (unsigned i = 0, j = 0; std::sscanf(m->c_str(), "after(%u,%u)", &i, &j) == 2 &&
                                      *m == "after(" + std::to_string(i) + "," + std::to_string(j) + ")" && i < j)
        rule.after.emplace_back(i, j);
      else if (unsigned k = 0, i = 0; std::sscanf(m->c_str(), "reach(%u,%u)", &k, &i) == 2 &&
                                      *m == "reach(" + std::to_string(k) + "," + std::to_string(i) + ")" && k != i)
        rule.reach.emplace_back(k, i);
      else if (unsigned k = 0, i = 0; std::sscanf(m->c_str(), "reachAtMost(%u,%u)", &k, &i) == 2 &&
                                      *m == "reachAtMost(" + std::to_string(k) + "," + std::to_string(i) + ")" &&
                                      k != i)
        rule.reachAtMost.emplace_back(k, i);
      else if (unsigned k = 0, i = 0; std::sscanf(m->c_str(), "reachBack(%u,%u)", &k, &i) == 2 &&
                                      *m == "reachBack(" + std::to_string(k) + "," + std::to_string(i) + ")" && k != i)
        rule.reachBack.emplace_back(k, i);
      else if (unsigned k = 0, n = 0; std::sscanf(m->c_str(), "reachCount(%u,%u)", &k, &n) == 2 &&
                                      *m == "reachCount(" + std::to_string(k) + "," + std::to_string(n) + ")" && k != n)
        rule.reachCount.emplace_back(k, n);
      else if (unsigned k = 0; std::sscanf(m->c_str(), "reachOne(%u)", &k) == 1 &&
                               *m == "reachOne(" + std::to_string(k) + ")")
        rule.reachOne.push_back(k);
      else if (unsigned k = 0, i = 0, j = 0; std::sscanf(m->c_str(), "reachSum(%u,%u,%u)", &k, &i, &j) == 3 &&
                                             *m == "reachSum(" + std::to_string(k) + "," + std::to_string(i) + "," +
                                                       std::to_string(j) + ")" &&
                                             k != i && k != j && i < j)
        rule.reachSum.push_back({k, i, j});
      else if (unsigned k = 0, i = 0, j = 0; std::sscanf(m->c_str(), "reachMin(%u,%u,%u)", &k, &i, &j) == 3 &&
                                             *m == "reachMin(" + std::to_string(k) + "," + std::to_string(i) + "," +
                                                       std::to_string(j) + ")" &&
                                             k != i && k != j && i < j)
        rule.reachMin.push_back({k, i, j});
      else if (unsigned i = 0; std::sscanf(m->c_str(), "resultIn(%u)", &i) == 1 &&
                               *m == "resultIn(" + std::to_string(i) + ")")
        rule.resultIn = i;
      else return fail("unknown modifier '" + *m +
                       "' (position, range, consumes, forwards, copies, interval(i,j) with i < j, sameAs(i,j), bothInput(i,j) with i < j, positionIn(i,j) and beginOf(i,j) with i < j, before(i,j) and after(i,j) with i < j, reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k), reachAtMost(k,i), reachSum(k,i,j) and reachMin(k,i,j) with i < j, resultIn(i), resultInEach, "
                       "nonEmpty, resultNonEmpty, resultNullIfEmpty, keepsElements, insertsArguments, pairArguments, nodeArguments, swaps, exchanges, copiesIn, keepsValues, invalidatesIterators, resets, holdsWhole, fills)");
    }
    if (rule.pairArguments && !rule.insertsArguments) return fail("pairArguments needs insertsArguments");
    if (rule.nodeArguments && !rule.insertsArguments) return fail("nodeArguments needs insertsArguments");
    if (rule.invalidatesIterators && rule.effect != LoanEffect::insert)
      return fail("invalidatesIterators needs the effect insert");
    // C9 (granskning 2026-12-04): en modifierare som ändrar eller flyttar
    // något betyder inget för en effekt som inte skriver.
    bool writes = rule.effect != LoanEffect::reads && rule.effect != LoanEffect::access &&
                  rule.effect != LoanEffect::identity && rule.effect != LoanEffect::self;
    if (!writes)
      for (auto m = colon + 2; m != w.end(); ++m)
        if (*m == "position" || *m == "range" || *m == "consumes" || *m == "resets" || *m == "copies" ||
            *m == "insertsArguments" || *m == "keepsElements" || *m == "keepsValues" || *m == "swaps" ||
            *m == "exchanges" || *m == "copiesIn")
          return fail(*m + " needs an effect that writes (default, writeAccess, insert)");
    // Största parameterindex som en modifierare nämner.
    std::optional<unsigned> highest = rule.resultIn;
    auto note = [&](unsigned j) { highest = std::max(highest.value_or(0), j); };
    for (const auto& v : {rule.intervals, rule.sameAs, rule.positionIn, rule.beginOf, rule.before, rule.after})
      for (const auto& [i, j] : v) note(j);
    for (const auto& v : {rule.reach, rule.reachBack, rule.reachCount, rule.reachAtMost})
      for (const auto& [k, i] : v) note(std::max(k, i));
    for (unsigned k : rule.reachOne) note(k);
    for (const auto& v : {rule.reachSum, rule.reachMin})
      for (const auto& r : v) note(std::max(r.k, r.j));
    for (auto n = w.begin() + 1; n != colon; ++n) {
      auto split = splitShape(*n);
      if (!split) return fail(split.error());
      const Shape& shape = split->second;
      if (highest && !shape.more && !shape.params.empty() && *highest >= shape.params.size())
        return fail("parameter " + std::to_string(*highest) + " is beyond the " +
                    std::to_string(shape.params.size()) + " parameters of '" + *n + "'");
      Key key{cat->second, split->first, split->second};
      if (!seen.insert(key).second) return fail("'" + *n + "' is listed twice for " + w[0]);
      rules_[key] = rule;
    }
  }
  return {};
}

std::expected<LoanSummaries, std::string> loadLoanSummaries(const std::string& extraFile) {
  LoanSummaries s;
  if (auto r = s.parse(stdLoanSummariesText(), "summaries/std.txt"); !r) return std::unexpected(r.error());
  if (extraFile.empty()) return s;
  auto text = readTextFile(extraFile);
  if (!text) return std::unexpected("cannot read summaries file " + extraFile + ": " + text.error());
  if (auto r = s.parse(*text, extraFile); !r) return std::unexpected(r.error());
  return s;
}

}  // namespace pork
