// Den korta formen av antagandena (core/Assumptions.hpp): gruppering per
// klass, standardens alias, vad som stryks och ordningen.
#include "Assumptions.hpp"

#include <gtest/gtest.h>

namespace {

using pork::withGroup;
using Names = std::vector<std::string>;

TEST(Assumptions, MembersOfOneClassBecomeOneEntry) {
  std::set<std::string> a{withGroup("std::vector::back", "std::vector"), withGroup("std::vector::empty", "std::vector"),
                          "type std::vector"};
  EXPECT_EQ(pork::shortAssumptions(a), (Names{"std::vector"}));
  EXPECT_EQ(pork::fullAssumptions(a), (Names{"std::vector::back", "std::vector::empty", "type std::vector"}));
}

TEST(Assumptions, AliasesForStringAndWideString) {
  std::set<std::string> a{withGroup("std::basic_string::size", "std::string"),
                          withGroup("std::basic_string::size", "std::wstring"),
                          withGroup("type std::basic_string", "std::string")};
  EXPECT_EQ(pork::shortAssumptions(a), (Names{"std::string", "std::wstring"}));
  // Den fullständiga formen som i trust-filerna, varje namn en gång.
  EXPECT_EQ(pork::fullAssumptions(a), (Names{"std::basic_string::size", "type std::basic_string"}));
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
  EXPECT_EQ(pork::shortAssumptions({withGroup("std::allocator::allocator", "std::allocator"), "type std::char_traits",
                                    withGroup("type std::basic_string", "std::string")}),
            (Names{"std::string"}));
  // En vy äger teckendragen men ingen allokator.
  EXPECT_EQ(pork::shortAssumptions({"type std::allocator", "type std::char_traits",
                                    withGroup("type std::basic_string_view", "std::string_view")}),
            (Names{"std::allocator", "std::string_view"}));
  // Mallnamnet utan alias räknas också (std::pmr::string m.fl.).
  EXPECT_EQ(pork::shortAssumptions({"type std::allocator", "type std::basic_string"}), (Names{"std::basic_string"}));
}

TEST(Assumptions, OtherKindsFirstAndUnchanged) {
  std::set<std::string> a{"output std::cout",
                          "throws std::out_of_range",
                          "iec559 float",
                          "filesystem: no race",
                          "dispatch Shape::area",
                          "arguments std::vector::push_back",
                          "std::vector size <= 16",
                          "std::operator+",
                          withGroup("std::vector::size", "std::vector"),
                          "operator new"};
  EXPECT_EQ(pork::shortAssumptions(a),
            (Names{"arguments std::vector::push_back", "dispatch Shape::area", "filesystem: no race", "iec559 float",
                   "output std::cout", "std::vector size <= 16", "throws std::out_of_range", "operator new",
                   "std::operator+", "std::vector"}));
}

TEST(Assumptions, FreeFunctionsKeepTheirNames) {
  EXPECT_EQ(pork::shortAssumptions({"std::sort", "std::operator+", "hypot", withGroup("std::array::operator[]", "std::array")}),
            (Names{"hypot", "std::array", "std::operator+", "std::sort"}));
}

}  // namespace

TEST(Assumptions, KindsSeparateTrustInputBoundAndDerived) {
  using pork::AssumptionKind;
  using pork::assumptionKind;
  EXPECT_EQ(assumptionKind("std::vector::at"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind(withGroup("type std::basic_string", "std::string")), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("operator new"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("std::chrono::day::operator unsigned int"), AssumptionKind::trusted);
  EXPECT_EQ(assumptionKind("dispatch Sink::put"), AssumptionKind::trusted);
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
}
