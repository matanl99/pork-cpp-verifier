// Den korta formen av antagandena (core/Assumptions.hpp): gruppering per
// klass, standardens alias, vad som stryks och ordningen.
#include "Assumptions.hpp"

#include <gtest/gtest.h>

namespace {

using pork::Assumption;
using pork::Assumptions;
using Names = std::vector<std::string>;

TEST(Assumptions, MembersOfOneClassBecomeOneEntry) {
  Assumptions a{Assumption("std::vector::back", "std::vector"), Assumption("std::vector::empty", "std::vector"),
                          "type std::vector"};
  EXPECT_EQ(pork::shortAssumptions(a), (Names{"std::vector"}));
  EXPECT_EQ(pork::fullAssumptions(a), (Names{"std::vector::back", "std::vector::empty", "type std::vector"}));
}

TEST(Assumptions, AliasesForStringAndWideString) {
  Assumptions a{Assumption("std::basic_string::size", "std::string"),
                          Assumption("std::basic_string::size", "std::wstring"),
                          Assumption("type std::basic_string", "std::string")};
  EXPECT_EQ(pork::shortAssumptions(a), (Names{"std::string", "std::wstring"}));
  // Den fullständiga formen som i trust-filerna, varje namn en gång.
  EXPECT_EQ(pork::fullAssumptions(a), (Names{"std::basic_string::size", "type std::basic_string"}));
}

// STN-258: what a trusted function declares follows its name in both forms,
// and keeps it out of a class in the short form.
TEST(Assumptions, ADeclaredClaimFollowsTheName) {
  Assumptions a{Assumption("Channel::send", "", "reads its arguments, keeps no loan"),
                "trusted field Channel::handle_"};
  EXPECT_EQ(pork::fullAssumptions(a),
            (Names{"Channel::send (reads its arguments, keeps no loan)", "trusted field Channel::handle_"}));
  EXPECT_EQ(pork::shortAssumptions(a),
            (Names{"trusted field Channel::handle_", "Channel::send (reads its arguments, keeps no loan)"}));
  EXPECT_TRUE(a.contains("Channel::send"));
  EXPECT_TRUE(pork::trustedField(*a.find("trusted field Channel::handle_")));
}

TEST(Assumptions, StandardAliasTable) {
  EXPECT_EQ(pork::standardAlias("std::basic_string", "char"), "std::string");
  EXPECT_EQ(pork::standardAlias("std::basic_string", "wchar_t"), "std::wstring");
  EXPECT_EQ(pork::standardAlias("std::basic_string", "char8_t"), "std::u8string");
  EXPECT_EQ(pork::standardAlias("std::basic_string", "char16_t"), "std::u16string");
  EXPECT_EQ(pork::standardAlias("std::basic_string", "char32_t"), "std::u32string");
  EXPECT_EQ(pork::standardAlias("std::basic_string_view", "char"), "std::string_view");
  EXPECT_EQ(pork::standardAlias("std::basic_string_view", "char16_t"), "std::u16string_view");
  EXPECT_EQ(pork::standardAlias("std::basic_ostream", "char"), "std::ostream");
  EXPECT_EQ(pork::standardAlias("std::basic_ostream", "wchar_t"), "std::wostream");
  EXPECT_EQ(pork::standardAlias("std::basic_ostream", "char16_t"), "");  // inget alias i standarden
  EXPECT_EQ(pork::standardAlias("std::vector", "char"), "");
}

TEST(Assumptions, AllocatorAndTraitsOnlyLeaveWithAnOwner) {
  // Utan ägare står de kvar.
  EXPECT_EQ(pork::shortAssumptions({"type std::allocator", "type std::char_traits"}),
            (Names{"std::allocator", "std::char_traits"}));
  // En behållare äger allokatorn men inte teckendragen.
  EXPECT_EQ(pork::shortAssumptions({"type std::allocator", "type std::char_traits", "type std::vector"}),
            (Names{"std::char_traits", "std::vector"}));
  // En sträng äger båda; std::allocator::allocator är en medlem av allokatorn.
  EXPECT_EQ(pork::shortAssumptions({Assumption("std::allocator::allocator", "std::allocator"), "type std::char_traits",
                                    Assumption("type std::basic_string", "std::string")}),
            (Names{"std::string"}));
  // En vy äger teckendragen men ingen allokator.
  EXPECT_EQ(pork::shortAssumptions({"type std::allocator", "type std::char_traits",
                                    Assumption("type std::basic_string_view", "std::string_view")}),
            (Names{"std::allocator", "std::string_view"}));
  // Mallnamnet utan alias räknas också (std::pmr::string m.fl.).
  EXPECT_EQ(pork::shortAssumptions({"type std::allocator", "type std::basic_string"}), (Names{"std::basic_string"}));
}

TEST(Assumptions, OtherKindsFirstAndUnchanged) {
  Assumptions a{"output std::cout",
                          "throws std::out_of_range",
                          "iec559 float",
                          "filesystem: no race",
                          "dispatch Shape::area",
                          "arguments std::vector::push_back",
                          "std::vector size <= 16",
                          "std::operator+",
                          Assumption("std::vector::size", "std::vector"),
                          "operator new"};
  EXPECT_EQ(pork::shortAssumptions(a),
            (Names{"arguments std::vector::push_back", "dispatch Shape::area", "filesystem: no race", "iec559 float",
                   "output std::cout", "std::vector size <= 16", "throws std::out_of_range", "operator new",
                   "std::operator+", "std::vector"}));
}

TEST(Assumptions, FreeFunctionsKeepTheirNames) {
  EXPECT_EQ(pork::shortAssumptions({"std::sort", "std::operator+", "hypot", Assumption("std::array::operator[]", "std::array")}),
            (Names{"hypot", "std::array", "std::operator+", "std::sort"}));
}

}  // namespace

TEST(Assumptions, KindsSeparateTrustInputBoundAndDerived) {
  using pork::AssumptionKind;
  using pork::assumptionKind;
  EXPECT_EQ(assumptionKind("std::vector::at"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind(Assumption("type std::basic_string", "std::string").text), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("operator new"), AssumptionKind::trusted);
  // STN-177: the predicate of std::unique and the like.
  EXPECT_EQ(assumptionKind("equivalence relation 'same'"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("std::chrono::day::operator unsigned int"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("dispatch Sink::put"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("trusted field Channel::handle_"), AssumptionKind::trusted);  // STN-257
  EXPECT_EQ(assumptionKind("std::format result unknown"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("std::exchange; requires non-empty 'o.r_'"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("input std::cin"), AssumptionKind::io);
  EXPECT_EQ(assumptionKind("output std::ofstream"), AssumptionKind::io);
  EXPECT_EQ(assumptionKind("filesystem: no race"), AssumptionKind::io);
  EXPECT_EQ(assumptionKind("std::vector size <= 16"), AssumptionKind::bound);
  EXPECT_EQ(assumptionKind("std::span size <= 16 for 'src'"), AssumptionKind::bound);
  EXPECT_EQ(assumptionKind("const char* parameter a C string of size <= 16"), AssumptionKind::bound);
  EXPECT_EQ(assumptionKind("std::span size <= PTRDIFF_MAX / element size"), AssumptionKind::derived);
  EXPECT_EQ(assumptionKind("loop at line 128: 64 iterations"), AssumptionKind::derived);
  EXPECT_EQ(assumptionKind("loop at line 5: at most 1000 iterations"), AssumptionKind::derived);
  EXPECT_EQ(assumptionKind("something new and odd"), AssumptionKind::unknown);
  EXPECT_EQ(pork::kindName(AssumptionKind::bound), "bound");
  // SLV-21: the contract of a trusted function from a --contracts file.
  EXPECT_EQ(assumptionKind("the contract of half"), AssumptionKind::contract);
  EXPECT_EQ(assumptionKind("the contract of geo::Meter::read"), AssumptionKind::contract);
  EXPECT_EQ(assumptionKind("the contract of something odd"), AssumptionKind::unknown);
  EXPECT_EQ(pork::kindName(AssumptionKind::contract), "contract");
}

TEST(Assumptions, OperatorNamesAreFunctionNames) {
  EXPECT_TRUE(pork::isFunctionName("chan::Channel::operator int"));
  EXPECT_TRUE(pork::isFunctionName("operator delete[]"));
  EXPECT_TRUE(pork::isFunctionName("C::operator<=>"));
  EXPECT_TRUE(pork::isFunctionName("lib::f<int, long>"));
  EXPECT_TRUE(pork::isFunctionName("chan::Channel::count"));
  EXPECT_FALSE(pork::isFunctionName("trusted field chan::Channel::h_"));
  EXPECT_FALSE(pork::isFunctionName("type std::vector"));
  EXPECT_FALSE(pork::isFunctionName(""));
}

// An assumption is one object: its kind is decided once, when it is made,
// and it says where it comes from. Where it came from does not make two
// assumptions of one text: the first stands.
TEST(Assumptions, OneObjectWithItsKindAndSource) {
  using pork::AssumptionKind;
  using pork::AssumptionSource;
  const Assumption bound("std::vector size <= 16");
  EXPECT_EQ(bound.kind, AssumptionKind::bound);
  EXPECT_EQ(bound.source, AssumptionSource::analysis);
  const Assumption listed("std::vector::size", "std::vector");
  EXPECT_EQ(listed.kind, AssumptionKind::trusted);
  EXPECT_EQ(listed.source, AssumptionSource::trustList);
  const auto contract = Assumption::contractOf("half");
  EXPECT_EQ(contract.text, "the contract of half");
  EXPECT_EQ(contract.kind, AssumptionKind::contract);
  EXPECT_EQ(contract.source, AssumptionSource::contract);
  const auto body = Assumption::trusted("raw_peek", {}, {}, AssumptionSource::attribute);
  EXPECT_EQ(body.kind, AssumptionKind::trusted);
  EXPECT_EQ(body.source, AssumptionSource::attribute);
  EXPECT_EQ(Assumption("receipt libgeo.a").from(AssumptionSource::receipt).source, AssumptionSource::receipt);
  Assumptions set{body, Assumption("raw_peek")};
  ASSERT_EQ(set.size(), 1u);
  EXPECT_EQ(set.begin()->source, AssumptionSource::attribute);
  EXPECT_EQ(pork::sourceName(AssumptionSource::trustList), "trust list");
}
