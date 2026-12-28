#include "LoanSummaries.hpp"

#include <gtest/gtest.h>

namespace pork {
namespace {

using Cat = LoanSummaries::Category;

LoanSummaries builtin() {
  auto s = loadLoanSummaries();
  EXPECT_TRUE(s.has_value()) << (s ? "" : s.error());
  return s ? *s : LoanSummaries{};
}

std::optional<LoanRule> find(const LoanSummaries& s, Cat c, std::string qualified, std::string name,
                             std::vector<bool> it = {}, bool isConst = false) {
  std::vector<LoanSummaries::Param> ps;
  for (bool b : it) ps.push_back(b ? LoanSummaries::Param::iterator : LoanSummaries::Param::other);
  return s.find({c, std::move(qualified), std::move(name), std::move(ps), isConst});
}

TEST(LoanSummariesTest, BuiltinFileParses) { EXPECT_GT(builtin().size(), 100u); }

TEST(LoanSummariesTest, QualifiedNameBeatsName) {
  LoanSummaries s = builtin();
  EXPECT_EQ(find(s, Cat::owner, "std::map::operator[]", "operator[]")->effect, LoanEffect::insert);
  EXPECT_EQ(find(s, Cat::owner, "std::unordered_map::operator[]", "operator[]")->effect, LoanEffect::insert);
  EXPECT_EQ(find(s, Cat::owner, "std::vector::operator[]", "operator[]")->effect, LoanEffect::access);
}

TEST(LoanSummariesTest, NodeContainersKeepElementsOnInsert) {
  LoanSummaries s = builtin();
  EXPECT_EQ(find(s, Cat::owner, "std::map::insert", "insert", {false})->effect, LoanEffect::insert);
  EXPECT_EQ(find(s, Cat::owner, "std::list::push_back", "push_back", {false})->effect, LoanEffect::insert);
  // Omallokering/rehash: standardeffekten (vector::push_back har bara copies).
  EXPECT_EQ(find(s, Cat::owner, "std::vector::push_back", "push_back", {false})->effect, LoanEffect::standard);
  EXPECT_TRUE(find(s, Cat::owner, "std::vector::push_back", "push_back", {false})->copies);
  EXPECT_FALSE(find(s, Cat::owner, "std::list::push_back", "push_back", {false})->invalidatesIterators);
}

// STN-95: deque i ändarna och unordered vid rehash: elementen ligger kvar,
// iteratorerna blir ogiltiga.
TEST(LoanSummariesTest, InsertionThatInvalidatesOnlyIterators) {
  LoanSummaries s = builtin();
  for (const char* q : {"std::deque::push_back", "std::deque::emplace_front", "std::unordered_map::insert",
                        "std::unordered_set::emplace", "std::unordered_map::operator[]", "std::unordered_map::rehash"}) {
    std::string name = std::string(q).substr(std::string(q).rfind("::") + 2);
    auto r = find(s, Cat::owner, q, name, {false});
    ASSERT_TRUE(r) << q;
    EXPECT_EQ(r->effect, LoanEffect::insert) << q;
    EXPECT_TRUE(r->invalidatesIterators) << q;
  }
  // Mitt i en deque, och skrivning av ett befintligt element: vanlig rad.
  EXPECT_FALSE(find(s, Cat::owner, "std::deque::insert", "insert", {true})->invalidatesIterators);
  // insert_or_assign writes an existing element: writeAccess, not insert.
  auto ioa = find(s, Cat::owner, "std::unordered_map::insert_or_assign", "insert_or_assign", {false});
  ASSERT_TRUE(ioa);
  EXPECT_EQ(ioa->effect, LoanEffect::writeAccess);
  EXPECT_FALSE(ioa->invalidatesIterators);
  EXPECT_EQ(s.parse("owner f : default invalidatesIterators\n", "f").error(),
            "f:1: invalidatesIterators needs the effect insert");
}

// fill skriver varje element i sitt intervall utan att läsa dem; sort gör inte det.
TEST(LoanSummariesTest, FillFillsItsInterval) {
  LoanSummaries s = builtin();
  auto fill = find(s, Cat::free, "std::fill", "fill", {true, true, false});
  ASSERT_TRUE(fill);
  EXPECT_TRUE(fill->fills);
  EXPECT_EQ(fill->intervals, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}}));
  auto sort = find(s, Cat::free, "std::sort", "sort", {true, true});
  ASSERT_TRUE(sort);
  EXPECT_FALSE(sort->fills);
}

// STN-168: emplace i en map konstruerar ett par; insert gör det inte.
TEST(LoanSummariesTest, PairArguments) {
  LoanSummaries s = builtin();
  EXPECT_TRUE(find(s, Cat::owner, "std::map::emplace", "emplace", {false})->pairArguments);
  EXPECT_TRUE(find(s, Cat::owner, "std::unordered_map::try_emplace", "try_emplace", {false})->pairArguments);
  EXPECT_FALSE(find(s, Cat::owner, "std::map::insert", "insert", {false})->pairArguments);
  EXPECT_FALSE(find(s, Cat::owner, "std::set::emplace", "emplace", {false})->pairArguments);
  EXPECT_EQ(s.parse("owner f : insert pairArguments\n", "f").error(), "f:1: pairArguments needs insertsArguments");
  EXPECT_TRUE(find(s, Cat::owner, "std::map::emplace", "emplace", {false})->nodeArguments);
  EXPECT_TRUE(find(s, Cat::owner, "std::unordered_multimap::emplace", "emplace", {false})->nodeArguments);
  EXPECT_FALSE(find(s, Cat::owner, "std::map::insert_or_assign", "insert_or_assign", {false})->nodeArguments);
  EXPECT_EQ(s.parse("owner f : insert nodeArguments\n", "f").error(), "f:1: nodeArguments needs insertsArguments");
}

// get<I>(t&&) ger en referens in i t; flytten sker där resultatet används.
TEST(LoanSummariesTest, ExchangeExchanges) {
  LoanSummaries s = builtin();
  auto exchange = find(s, Cat::free, "std::exchange", "exchange", {});
  ASSERT_TRUE(exchange);
  EXPECT_TRUE(exchange->exchanges);
  EXPECT_FALSE(exchange->swaps);
  EXPECT_FALSE(exchange->copiesIn);
  EXPECT_EQ(exchange->effect, LoanEffect::standard);
}

TEST(LoanSummariesTest, GetForwards) {
  LoanSummaries s = builtin();
  auto get = find(s, Cat::free, "std::get", "get", {});
  ASSERT_TRUE(get);
  EXPECT_TRUE(get->forwards);
  EXPECT_EQ(get->effect, LoanEffect::access);
  auto getIf = find(s, Cat::free, "std::get_if", "get_if", {});
  ASSERT_TRUE(getIf);
  EXPECT_FALSE(getIf->forwards);
}

TEST(LoanSummariesTest, ShapeSelectsOverload) {
  LoanSummaries s = builtin();
  auto one = find(s, Cat::owner, "std::map::erase", "erase", {true});
  ASSERT_TRUE(one);
  EXPECT_TRUE(one->consumes);
  EXPECT_TRUE(one->position);
  auto pair = find(s, Cat::owner, "std::vector::erase", "erase", {true, true});
  ASSERT_TRUE(pair);
  EXPECT_TRUE(pair->range);
  EXPECT_FALSE(pair->consumes);
  EXPECT_FALSE(find(s, Cat::owner, "std::map::erase", "erase", {false}));  // erase(key)
  // insert(p, i, j): bara positionen får peka in i behållaren.
  auto hint = find(s, Cat::owner, "std::vector::insert", "insert", {true, true, true});
  ASSERT_TRUE(hint);
  EXPECT_TRUE(hint->position);
  EXPECT_FALSE(hint->range);
  auto mapHint = find(s, Cat::owner, "std::map::insert", "insert", {true, false});
  EXPECT_EQ(mapHint->effect, LoanEffect::insert);
  EXPECT_TRUE(mapHint->position);
}

// STN-204: an execution policy first shifts the iterators by one; the
// binary transform without a policy, as many parameters, keeps its own line.
TEST(LoanSummariesTest, PolicyShapeSelectsParallelOverload) {
  LoanSummaries s = builtin();
  using P = LoanSummaries::Param;
  auto par = s.find({Cat::free, "std::transform", "transform", {P::policy, P::iterator, P::iterator, P::iterator, P::other}, false});
  ASSERT_TRUE(par);
  EXPECT_EQ(par->intervals, (std::vector<std::pair<unsigned, unsigned>>{{1, 2}}));
  auto binary = s.find({Cat::free, "std::transform", "transform", {P::iterator, P::iterator, P::iterator, P::iterator, P::other}, false});
  ASSERT_TRUE(binary);
  EXPECT_EQ(binary->intervals, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}}));
  auto each = s.find({Cat::free, "std::for_each", "for_each", {P::policy, P::iterator, P::iterator, P::other}, false});
  ASSERT_TRUE(each);
  EXPECT_EQ(each->intervals, (std::vector<std::pair<unsigned, unsigned>>{{1, 2}}));
}

// STN-77: the binary std::transform reads both inputs only: first1 and
// first2 (and last1 and first2) may point into one object.
TEST(LoanSummariesTest, BinaryTransformInputsAreBothInput) {
  LoanSummaries s = builtin();
  using P = LoanSummaries::Param;
  auto r = s.find({Cat::free, "std::transform", "transform", {P::iterator, P::iterator, P::iterator, P::iterator, P::other}, false});
  ASSERT_TRUE(r);
  EXPECT_EQ(r->bothInput, (std::vector<std::pair<unsigned, unsigned>>{{0, 2}, {1, 2}}));
  auto par = s.find({Cat::free, "std::transform", "transform", {P::policy, P::iterator, P::iterator, P::iterator, P::iterator, P::other}, false});
  ASSERT_TRUE(par);
  EXPECT_EQ(par->bothInput, (std::vector<std::pair<unsigned, unsigned>>{{1, 3}, {2, 3}}));
  auto unary = s.find({Cat::free, "std::transform", "transform", {P::iterator, P::iterator, P::iterator, P::other}, false});
  ASSERT_TRUE(unary);
  EXPECT_TRUE(unary->bothInput.empty());
}

// STN-77: a line for the overload without a policy would put its roles one
// position too early (interval(0,1) on the policy and first): it does not
// match the policy overload, whose roles are then unknown.
TEST(LoanSummariesTest, LineWithoutPolicyDoesNotMatchPolicyOverload) {
  LoanSummaries s = builtin();
  using P = LoanSummaries::Param;
  EXPECT_FALSE(s.find({Cat::free, "std::sort", "sort", {P::policy, P::iterator, P::iterator}, false}));
  auto plain = s.find({Cat::free, "std::sort", "sort", {P::iterator, P::iterator}, false});
  ASSERT_TRUE(plain);
  EXPECT_EQ(plain->intervals, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}}));
}

// Granskning 2026-12-04: C4 positionsrader bara för sekvensbehållare, C5
// identity bara för std::move(x) med en parameter (`any`).
TEST(LoanSummariesTest, PositionAndIdentityOnlyForTheirOverloads) {
  LoanSummaries s = builtin();
  // optional::emplace has its own line (writeAccess), without a position.
  auto optionalEmplace = find(s, Cat::owner, "std::optional::emplace", "emplace", {true, true});
  ASSERT_TRUE(optionalEmplace);
  EXPECT_FALSE(optionalEmplace->position);
  EXPECT_EQ(optionalEmplace->effect, LoanEffect::writeAccess);
  // It also resets (STN-101).
  EXPECT_TRUE(optionalEmplace->resets);
  EXPECT_TRUE(find(s, Cat::owner, "std::vector::emplace", "emplace", {true, false})->position);
  EXPECT_TRUE(find(s, Cat::owner, "std::basic_string::insert", "insert", {true, false})->position);
  EXPECT_EQ(find(s, Cat::free, "std::move", "move", {false})->effect, LoanEffect::identity);
  EXPECT_EQ(find(s, Cat::free, "std::move", "move", {true})->effect, LoanEffect::identity);
  EXPECT_FALSE(find(s, Cat::free, "std::move", "move", {false, false, true}));
  EXPECT_EQ(find(s, Cat::free, "std::move", "move", {true, true, true})->effect, LoanEffect::standard);
}

// Binär ranges::transform har två intervall; std::transform med fyra
// iteratorer (first2 ensam) och den unära har ett (pork_examples_2/05).
TEST(LoanSummariesTest, LongerShapeIsMoreSpecific) {
  LoanSummaries s = builtin();
  auto ranges2 = find(s, Cat::free, "std::ranges::transform", "transform", {true, true, true, true, true, false});
  ASSERT_TRUE(ranges2);
  EXPECT_EQ(ranges2->intervals, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}, {2, 3}}));
  auto std2 = find(s, Cat::free, "std::transform", "transform", {true, true, true, true, false});
  ASSERT_TRUE(std2);
  EXPECT_EQ(std2->intervals, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}}));
  auto unary = find(s, Cat::free, "std::ranges::transform", "transform", {true, true, true, false, false});
  ASSERT_TRUE(unary);
  EXPECT_EQ(unary->intervals, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}}));
}

TEST(LoanSummariesTest, ConstFallbackOnlyForConstMethods) {
  LoanSummaries s = builtin();
  EXPECT_EQ(find(s, Cat::pointer, "std::span::size", "size", {}, true)->effect, LoanEffect::reads);
  EXPECT_FALSE(find(s, Cat::pointer, "std::span::size", "size", {}, false));
}

TEST(LoanSummariesTest, LaterFileOverrides) {
  LoanSummaries s = builtin();
  ASSERT_TRUE(s.parse("owner std::vector::push_back : reads\n", "extra"));
  EXPECT_EQ(find(s, Cat::owner, "std::vector::push_back", "push_back", {false})->effect, LoanEffect::reads);
  EXPECT_EQ(find(s, Cat::owner, "std::vector::push_back", "push_back", {false})->origin, "extra:1");
}

TEST(LoanSummariesTest, Intervals) {
  LoanSummaries s;
  ASSERT_TRUE(s.parse("free rotate : default interval(0,1) interval(1,2) interval(0,2)\n", "f"));
  auto r = find(s, Cat::free, "std::rotate", "rotate", {true, true, true});
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(r->intervals, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}, {1, 2}, {0, 2}}));
}

TEST(LoanSummariesTest, ResultInEach) {
  // [mismatch]: the result is a position in each range, both forms.
  auto m = find(builtin(), Cat::free, "std::mismatch", "mismatch", {true, true, true, true});
  ASSERT_TRUE(m.has_value());
  EXPECT_TRUE(m->resultInEach);
  auto find_ = find(builtin(), Cat::free, "std::find", "find", {true, true, false});
  ASSERT_TRUE(find_.has_value());
  EXPECT_FALSE(find_->resultInEach);
  // [alg.swap]: std::ranges::swap_ranges gives {in1, in2}, one in each range;
  // std::swap_ranges gives a position in the second range only.
  auto rs = find(builtin(), Cat::free, "std::ranges::__swap_ranges_fn::operator()", "swap_ranges",
                 {true, true, true, true});
  ASSERT_TRUE(rs.has_value());
  EXPECT_TRUE(rs->resultInEach);
  auto s = find(builtin(), Cat::free, "std::swap_ranges", "swap_ranges", {true, true, true});
  ASSERT_TRUE(s.has_value());
  EXPECT_FALSE(s->resultInEach);
  EXPECT_EQ(s->resultIn, std::optional<unsigned>{2});
}

TEST(LoanSummariesTest, ResultIn) {
  // [alg.remove]: resultatet är en position i intervallet (STN-85).
  auto r = find(builtin(), Cat::free, "std::remove_if", "remove_if", {true, true, false});
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(r->resultIn, std::optional<unsigned>(0));
  auto sort = find(builtin(), Cat::free, "std::sort", "sort", {true, true});
  ASSERT_TRUE(sort.has_value());
  EXPECT_FALSE(sort->resultIn.has_value());
  LoanSummaries s;
  EXPECT_EQ(s.parse("free f : default resultIn(x)\n", "f").error(),
            "f:1: unknown modifier 'resultIn(x)' (position, range, consumes, forwards, copies, interval(i,j) with i < j, sameAs(i,j), bothInput(i,j) with i < j, positionIn(i,j) and beginOf(i,j) with i < j, before(i,j) and after(i,j) with i < j, reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k), reachAtMost(k,i), reachSum(k,i,j) and reachMin(k,i,j) with i < j, resultIn(i), resultInEach, nonEmpty, resultNonEmpty, resultNullIfEmpty, keepsElements, insertsArguments, pairArguments, nodeArguments, swaps, exchanges, copiesIn, keepsValues, invalidatesIterators, resets, holdsWhole, fills)");
  EXPECT_EQ(s.parse("free f : default resultIn(1)y\n", "f").error(),
            "f:1: unknown modifier 'resultIn(1)y' (position, range, consumes, forwards, copies, interval(i,j) with i < j, sameAs(i,j), bothInput(i,j) with i < j, positionIn(i,j) and beginOf(i,j) with i < j, before(i,j) and after(i,j) with i < j, reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k), reachAtMost(k,i), reachSum(k,i,j) and reachMin(k,i,j) with i < j, resultIn(i), resultInEach, nonEmpty, resultNonEmpty, resultNullIfEmpty, keepsElements, insertsArguments, pairArguments, nodeArguments, swaps, exchanges, copiesIn, keepsValues, invalidatesIterators, resets, holdsWhole, fills)");
}

// STN-191: how far an iterator argument reaches, read from std.txt and
// parsed from a line.
TEST(LoanSummariesTest, Reach) {
  using Pairs = std::vector<std::pair<unsigned, unsigned>>;
  auto copy = find(builtin(), Cat::free, "std::copy", "copy", {true, true, true});
  ASSERT_TRUE(copy.has_value());
  EXPECT_EQ(copy->reach, (Pairs{{2, 0}}));
  auto back = find(builtin(), Cat::free, "std::copy_backward", "copy_backward", {true, true, true});
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(back->reachBack, (Pairs{{2, 0}}));
  auto copyN = find(builtin(), Cat::free, "std::copy_n", "copy_n", {true, false, true});
  ASSERT_TRUE(copyN.has_value());
  EXPECT_EQ(copyN->reachCount, (Pairs{{0, 1}, {2, 1}}));
  auto swap = find(builtin(), Cat::free, "std::iter_swap", "iter_swap", {true, true});
  ASSERT_TRUE(swap.has_value());
  EXPECT_EQ(swap->reachOne, (std::vector<unsigned>{0, 1}));
  LoanSummaries s;
  ASSERT_TRUE(s.parse("free f(iterator,iterator,iterator) : default interval(0,1) reach(2,0)\n", "f").has_value());
  EXPECT_FALSE(s.parse("free f : default reach(1,1)\n", "f").has_value());
  EXPECT_FALSE(s.parse("free f(iterator,any) : default reachCount(0,2)\n", "f").has_value());
  // The filtering copies write at most the range: an upper bound only.
  for (const char* name : {"copy_if", "remove_copy", "remove_copy_if", "unique_copy"}) {
    auto filtered = find(builtin(), Cat::free, std::string("std::") + name, name,
                         {true, true, true, std::string(name) != "unique_copy"});
    ASSERT_TRUE(filtered.has_value()) << name;
    EXPECT_EQ(filtered->reachAtMost, (Pairs{{2, 0}})) << name;
    EXPECT_TRUE(filtered->reach.empty()) << name;
  }
  ASSERT_TRUE(s.parse("free f(iterator,iterator,iterator) : default interval(0,1) reachAtMost(2,0)\n", "f"));
  EXPECT_FALSE(s.parse("free f : default reachAtMost(1,1)\n", "f").has_value());
  EXPECT_FALSE(s.parse("free f(iterator,any) : default reachAtMost(0,2)\n", "f").has_value());
}

// STN-191: an output that reaches as far as two ranges together (merge) or
// as the shorter of them (set_intersection).
TEST(LoanSummariesTest, ReachTwo) {
  using Two = std::vector<LoanRule::ReachTwo>;
  auto merge = find(builtin(), Cat::free, "std::merge", "merge", {true, true, true, true, true});
  ASSERT_TRUE(merge.has_value());
  EXPECT_EQ(merge->reachSum, (Two{{4, 0, 2}}));
  auto meet = find(builtin(), Cat::free, "std::set_intersection", "set_intersection", {true, true, true, true, true});
  ASSERT_TRUE(meet.has_value());
  EXPECT_EQ(meet->reachMin, (Two{{4, 0, 2}}));
  LoanSummaries s;
  ASSERT_TRUE(s.parse("free f(iterator,iterator,iterator,iterator,any) : default reachSum(4,0,2) reachMin(4,0,2)\n", "f")
                  .has_value());
  EXPECT_FALSE(s.parse("free f : default reachSum(2,1,0)\n", "f").has_value());
  EXPECT_FALSE(s.parse("free f : default reachMin(0,0,1)\n", "f").has_value());
  EXPECT_FALSE(s.parse("free f(iterator,iterator,any) : default reachSum(3,0,1)\n", "f").has_value());
}

TEST(LoanSummariesTest, SameAs) {
  // [alg.transform]: result får vara first1 (unär) eller first1/first2 (binär).
  using Pairs = std::vector<std::pair<unsigned, unsigned>>;
  auto unary = find(builtin(), Cat::free, "std::transform", "transform", {true, true, true, false});
  ASSERT_TRUE(unary.has_value());
  EXPECT_EQ(unary->sameAs, (Pairs{{0, 2}}));
  auto binary = find(builtin(), Cat::free, "std::transform", "transform", {true, true, true, true, false});
  ASSERT_TRUE(binary.has_value());
  EXPECT_EQ(binary->sameAs, (Pairs{{0, 3}, {2, 3}}));
  auto copy = find(builtin(), Cat::free, "std::copy", "copy", {true, true, true});
  ASSERT_TRUE(copy.has_value());
  EXPECT_TRUE(copy->sameAs.empty());
  LoanSummaries s;
  EXPECT_FALSE(s.parse("free f : default sameAs(2,0)\n", "f").has_value());
  EXPECT_FALSE(s.parse("free f : default sameAs(0,0)\n", "f").has_value());
}

TEST(LoanSummariesTest, CopyResultInDestination) {
  // [alg.copy], [alg.transform]: "Returns: result + N", only for the exact
  // std:: iterator forms.
  LoanSummaries s = builtin();
  auto copy = find(s, Cat::free, "std::copy", "copy", {true, true, true});
  ASSERT_TRUE(copy.has_value());
  EXPECT_EQ(copy->resultIn, 2U);
  EXPECT_EQ(copy->before, (std::vector<std::pair<unsigned, unsigned>>{{0, 2}}));
  auto binary = find(s, Cat::free, "std::transform", "transform", {true, true, true, true, false});
  ASSERT_TRUE(binary.has_value());
  EXPECT_EQ(binary->resultIn, 3U);
  // An execution policy first: the result is argument 3, not 2.
  auto policy = find(s, Cat::free, "std::copy", "copy", {false, true, true, true});
  EXPECT_FALSE(policy.has_value() && policy->resultIn.has_value());
  // std::ranges::copy(first, last, result) returns {in, out}.
  auto ranges = find(s, Cat::free, "std::ranges::copy", "copy", {true, true, true});
  ASSERT_TRUE(ranges.has_value());
  EXPECT_FALSE(ranges->resultIn.has_value());
  // std::move(x) on one iterator stays the identity.
  EXPECT_EQ(find(s, Cat::free, "std::move", "move", {true})->effect, LoanEffect::identity);
}

TEST(LoanSummariesTest, BeforeAfter) {
  // [alg.copy]: result får ligga före first (copy) eller efter last (copy_backward).
  using Pairs = std::vector<std::pair<unsigned, unsigned>>;
  auto copy = find(builtin(), Cat::free, "std::copy", "copy", {true, true, true});
  ASSERT_TRUE(copy.has_value());
  EXPECT_EQ(copy->before, (Pairs{{0, 2}}));
  EXPECT_TRUE(copy->after.empty());
  auto backward = find(builtin(), Cat::free, "std::copy_backward", "copy_backward", {true, true, true});
  ASSERT_TRUE(backward.has_value());
  EXPECT_EQ(backward->after, (Pairs{{1, 2}}));
  auto copyIf = find(builtin(), Cat::free, "std::copy_if", "copy_if", {true, true, true, false});
  ASSERT_TRUE(copyIf.has_value());
  EXPECT_TRUE(copyIf->before.empty() && copyIf->after.empty());
  LoanSummaries s;
  EXPECT_FALSE(s.parse("free f : default before(2,0)\n", "f").has_value());
  EXPECT_FALSE(s.parse("free f : default after(1,1)\n", "f").has_value());
}

TEST(LoanSummariesTest, RangeForm) {
  // STN-87: intervallformen av en niebloid ärver inte iteratorformens rad.
  using P = LoanSummaries::Param;
  auto query = [](std::string name, std::vector<P> ps) {
    return builtin().find({Cat::free, "", std::move(name), std::move(ps), false});
  };
  auto copy = query("copy", {P::range, P::iterator});
  ASSERT_TRUE(copy.has_value());
  EXPECT_TRUE(copy->intervals.empty());
  auto move = query("move", {P::range, P::iterator});
  ASSERT_TRUE(move.has_value());
  EXPECT_EQ(move->effect, LoanEffect::standard);
  EXPECT_EQ(query("move", {P::other})->effect, LoanEffect::identity);
  // the range form has its own line: the iterator is a position in r.
  auto rotate = query("rotate", {P::range, P::iterator});
  ASSERT_TRUE(rotate.has_value());
  EXPECT_TRUE(rotate->intervals.empty());
  EXPECT_EQ(rotate->positionIn, (std::vector<std::pair<unsigned, unsigned>>{{0, 1}}));
  EXPECT_EQ(query("transform", {P::range, P::iterator, P::other})->beginOf,
            (std::vector<std::pair<unsigned, unsigned>>{{0, 1}}));
  EXPECT_EQ(query("rotate", {P::iterator, P::iterator, P::iterator})->intervals.size(), 3u);
  // En form utan range gäller inte heller.
  LoanSummaries s;
  ASSERT_TRUE(s.parse("free f(iterator,...) : reads\nfree g : reads\nfree h(range,...) : reads\n", "f"));
  EXPECT_FALSE(s.find({Cat::free, "", "f", {P::iterator, P::range}, false}).has_value());
  EXPECT_FALSE(s.find({Cat::free, "", "g", {P::range}, false}).has_value());
  EXPECT_TRUE(s.find({Cat::free, "", "h", {P::range, P::other}, false}).has_value());
  EXPECT_FALSE(s.find({Cat::free, "", "h", {P::iterator}, false}).has_value());
}

// STN-189: `reads` marks std functions whose callables shall only read.
TEST(LoanSummariesTest, Reads) {
  LoanSummaries s;
  ASSERT_TRUE(s.parse("reads std::transform std::count_if\n", "f").has_value());
  EXPECT_TRUE(s.readsThrough("std::transform"));
  EXPECT_TRUE(s.readsThrough("std::count_if"));
  EXPECT_FALSE(s.readsThrough("std::for_each"));
  LoanSummaries t;
  EXPECT_EQ(t.parse("reads\n", "f").error(), "f:1: no names after 'reads'");
  EXPECT_EQ(t.parse("reads std::find_if std::find_if\n", "f").error(), "f:1: 'std::find_if' is listed twice for reads");
  EXPECT_EQ(t.parse("reads std::f : default\n", "f").error(), "f:1: 'reads' takes only qualified names");
}

TEST(LoanSummariesTest, Errors) {
  LoanSummaries s;
  EXPECT_EQ(s.parse("owner size reads\n", "f").error(), "f:1: missing ':' before the effect");
  EXPECT_EQ(s.parse("tree size : reads\n", "f").error(), "f:1: unknown category 'tree' (owner, pointer, free, calls, orders, reads)");
  EXPECT_EQ(s.parse("owner size : read\n", "f").error(), "f:1: unknown effect 'read'");
  EXPECT_EQ(s.parse("owner size : reads fast\n", "f").error(),
            "f:1: unknown modifier 'fast' (position, range, consumes, forwards, copies, interval(i,j) with i < j, sameAs(i,j), bothInput(i,j) with i < j, positionIn(i,j) and beginOf(i,j) with i < j, before(i,j) and after(i,j) with i < j, reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k), reachAtMost(k,i), reachSum(k,i,j) and reachMin(k,i,j) with i < j, resultIn(i), resultInEach, nonEmpty, resultNonEmpty, resultNullIfEmpty, keepsElements, insertsArguments, pairArguments, nodeArguments, swaps, exchanges, copiesIn, keepsValues, invalidatesIterators, resets, holdsWhole, fills)");
  EXPECT_EQ(s.parse("free sort : default interval(1,0)\n", "f").error(),
            "f:1: unknown modifier 'interval(1,0)' (position, range, consumes, forwards, copies, interval(i,j) with i < j, sameAs(i,j), bothInput(i,j) with i < j, positionIn(i,j) and beginOf(i,j) with i < j, before(i,j) and after(i,j) with i < j, reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k), reachAtMost(k,i), reachSum(k,i,j) and reachMin(k,i,j) with i < j, resultIn(i), resultInEach, nonEmpty, resultNonEmpty, resultNullIfEmpty, keepsElements, insertsArguments, pairArguments, nodeArguments, swaps, exchanges, copiesIn, keepsValues, invalidatesIterators, resets, holdsWhole, fills)");
  EXPECT_EQ(s.parse("free sort : default interval(0, 1)\n", "f").error(),
            "f:1: unknown modifier 'interval(0,' (position, range, consumes, forwards, copies, interval(i,j) with i < j, sameAs(i,j), bothInput(i,j) with i < j, positionIn(i,j) and beginOf(i,j) with i < j, before(i,j) and after(i,j) with i < j, reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k), reachAtMost(k,i), reachSum(k,i,j) and reachMin(k,i,j) with i < j, resultIn(i), resultInEach, nonEmpty, resultNonEmpty, resultNullIfEmpty, keepsElements, insertsArguments, pairArguments, nodeArguments, swaps, exchanges, copiesIn, keepsValues, invalidatesIterators, resets, holdsWhole, fills)");
  EXPECT_EQ(s.parse("free sort : default interval(0,1)x\n", "f").error(),
            "f:1: unknown modifier 'interval(0,1)x' (position, range, consumes, forwards, copies, interval(i,j) with i < j, sameAs(i,j), bothInput(i,j) with i < j, positionIn(i,j) and beginOf(i,j) with i < j, before(i,j) and after(i,j) with i < j, reach(k,i), reachBack(k,i), reachCount(k,n), reachOne(k), reachAtMost(k,i), reachSum(k,i,j) and reachMin(k,i,j) with i < j, resultIn(i), resultInEach, nonEmpty, resultNonEmpty, resultNullIfEmpty, keepsElements, insertsArguments, pairArguments, nodeArguments, swaps, exchanges, copiesIn, keepsValues, invalidatesIterators, resets, holdsWhole, fills)");
  EXPECT_EQ(s.parse("# c\nowner size size : reads\n", "f").error(), "f:2: 'size' is listed twice for owner");
  EXPECT_EQ(s.parse("owner erase(key) : reads\n", "f").error(),
            "f:1: unknown parameter shape in 'erase(key)' (iterator, range, any, policy, ..., ending with '...')");
  EXPECT_FALSE(s.parse("free f(...,iterator) : reads\n", "f"));
  EXPECT_TRUE(s.parse("free operator() : reads\n", "f"));
  // Granskning 2026-12-04, C9 och C10.
  EXPECT_EQ(s.parse("free foo(iterator,) : default\n", "f").error(),
            "f:1: unknown parameter shape in 'foo(iterator,)' (empty parameter)");
  EXPECT_EQ(s.parse("free bar : reads position\n", "f").error(),
            "f:1: position needs an effect that writes (default, writeAccess, insert)");
  EXPECT_EQ(s.parse("free bar : access consumes\n", "f").error(),
            "f:1: consumes needs an effect that writes (default, writeAccess, insert)");
  EXPECT_EQ(s.parse("free zip(iterator) : self resultIn(1)\n", "f").error(),
            "f:1: parameter 1 is beyond the 1 parameters of 'zip(iterator)'");
  EXPECT_EQ(s.parse("free cp(iterator,iterator) : default interval(1,2)\n", "f").error(),
            "f:1: parameter 2 is beyond the 2 parameters of 'cp(iterator,iterator)'");
  EXPECT_TRUE(s.parse("free cp2(iterator,...) : default interval(1,2)\n", "f"));
  // A shape without its closing parenthesis, or with parentheses out of
  // place, is an error, not a function name that never matches.
  EXPECT_EQ(s.parse("free std::sort(iterator,iterator : reads\n", "f").error(),
            "f:1: unknown parameter shape in 'std::sort(iterator,iterator' (a name and one pair of parentheses)");
  EXPECT_EQ(s.parse("free sort)iterator : reads\n", "f").error(),
            "f:1: unknown parameter shape in 'sort)iterator' (')' without '(')");
  EXPECT_EQ(s.parse("free sort(iterator)(range) : reads\n", "f").error(),
            "f:1: unknown parameter shape in 'sort(iterator)(range)' (a name and one pair of parentheses)");
  EXPECT_TRUE(s.parse("free std::less::operator() : reads\n", "f"));
}

}  // namespace
}  // namespace pork
