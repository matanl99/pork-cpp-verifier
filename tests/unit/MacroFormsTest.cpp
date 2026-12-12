// STN-182: the forms of a macro that give the same program in every branch.
#include "../../adapters/clang/MacroForms.hpp"  // plain text, no clang
#include <gtest/gtest.h>

namespace mf = pork::macro_forms;

namespace {

mf::Shape shape(std::initializer_list<const char*> defs) {
  std::vector<std::optional<mf::Definition>> ds;
  for (const char* d : defs) ds.push_back(mf::parse(d));
  return mf::shapeOf(ds);
}

}  // namespace

TEST(MacroForms, ParsesObjectAndFunctionLike) {
  auto o = mf::parse("X inline __attribute__((always_inline))");
  ASSERT_TRUE(o);
  EXPECT_EQ(o->name, "X");
  EXPECT_FALSE(o->params);
  auto f = mf::parse("L(x) __builtin_expect(!!(x), 1)");
  ASSERT_TRUE(f);
  ASSERT_TRUE(f->params);
  EXPECT_EQ(*f->params, std::vector<std::string>{"x"});
  // A space before the parenthesis: object-like, the body starts with it.
  auto g = mf::parse("L (x) (x)");
  ASSERT_TRUE(g);
  EXPECT_FALSE(g->params);
  EXPECT_FALSE(mf::parse("S(x) #x"));     // stringizing
  EXPECT_FALSE(mf::parse("P(a, b) a##b"));  // pasting
}

TEST(MacroForms, AttributesOnly) {
  EXPECT_EQ(shape({"X inline __attribute__((always_inline))", "X inline"}).form, mf::Form::attributes);
  EXPECT_EQ(shape({"X", "X"}).form, mf::Form::attributes);
  EXPECT_EQ(shape({"X __attribute__((visibility(\"default\")))", "X __declspec(dllexport)"}).form,
            mf::Form::attributes);
  EXPECT_EQ(shape({"X [[nodiscard]] [[deprecated(\"old\")]]", "X"}).form, mf::Form::attributes);
  EXPECT_EQ(shape({"X [[gnu::always_inline, gnu::hot]]", "X __forceinline"}).form, mf::Form::attributes);
  EXPECT_EQ(shape({"X [[clang::lifetimebound]]", "X"}).form, mf::Form::attributes);
  EXPECT_EQ(shape({"X __attribute__((__always_inline__)) /* why */", "X // none"}).form, mf::Form::attributes);
  auto c = shape({"X constexpr", "X"});
  EXPECT_EQ(c.form, mf::Form::attributes);
  EXPECT_TRUE(c.constexprInSome);
  EXPECT_FALSE(shape({"X inline", "X"}).constexprInSome);
}

TEST(MacroForms, AttributesThatChangeMeaningReject) {
  for (const char* bad :
       {"X [[noreturn]]", "X __attribute__((nonnull))", "X __attribute__((returns_nonnull))",
        "X __attribute__((pure))", "X __attribute__((const))", "X __attribute__((malloc))",
        "X __attribute__((alloc_size(1)))", "X [[assume(true)]]", "X [[gnu::no_unique_address]]",
        "X __attribute__((packed))", "X __attribute__((aligned(16)))", "X [[gnu::pure]]",
        "X __declspec(noreturn)", "X static", "X 64", "X __attribute__((visibility(V)))"})
    EXPECT_EQ(shape({bad, "X"}).form, mf::Form::other) << bad;
}

TEST(MacroForms, NoUniqueAddressIsLayoutOnly) {
  auto l = shape({"X [[no_unique_address]]", "X"});
  EXPECT_EQ(l.form, mf::Form::attributes);
  EXPECT_TRUE(l.layoutInSome);
  EXPECT_FALSE(l.constexprInSome);
  EXPECT_TRUE(shape({"X [[msvc::no_unique_address]]", "X [[no_unique_address]]"}).layoutInSome);
  EXPECT_FALSE(shape({"X inline", "X"}).layoutInSome);
  // Not where the caller does not ask (code before a declaration).
  auto d = mf::parse("X [[no_unique_address]]");
  bool c = false;
  EXPECT_FALSE(mf::attributesOnly(*d, c));
}

TEST(MacroForms, EveryBranchCounts) {
  EXPECT_EQ(shape({"X", "X __attribute__((nonnull))"}).form, mf::Form::other);
  EXPECT_EQ(shape({"X 64", "X 32"}).form, mf::Form::other);
  // Mixed kinds.
  EXPECT_EQ(shape({"X inline", "X(x) (x)"}).form, mf::Form::other);
  // A branch that cannot be read.
  std::vector<std::optional<mf::Definition>> ds{mf::parse("X inline"), std::nullopt};
  EXPECT_EQ(mf::shapeOf(ds).form, mf::Form::other);
  EXPECT_EQ(mf::shapeOf({}).form, mf::Form::other);
}

TEST(MacroForms, ConditionHints) {
  EXPECT_EQ(shape({"L(x) __builtin_expect(!!(x), 1)", "L(x) (x)"}).form, mf::Form::hint);
  EXPECT_EQ(shape({"L(x) __builtin_expect(static_cast<bool>(x), 0)", "L(x) !!(x)"}).form, mf::Form::hint);
  EXPECT_EQ(shape({"L(x) __builtin_expect((bool)(x), true)", "L(x) (bool)(x)"}).form, mf::Form::hint);
  EXPECT_EQ(shape({"L(e) __builtin_expect(!!(e), 1L)", "L(e) ((e))"}).form, mf::Form::hint);
  // Inside __builtin_expect the call's parentheses enclose the argument.
  EXPECT_EQ(shape({"L(x) __builtin_expect(!!x, 1)", "L(x) (x)"}).form, mf::Form::hint);
}

TEST(MacroForms, HintParameterOutsideParenthesesRejects) {
  // `L(a || b) && c` is `a || (b && c)` with these: not the same condition.
  EXPECT_EQ(shape({"L(x) __builtin_expect(!!(x), 1)", "L(x) x"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) (x)", "L(x) !!x"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) (x)", "L(x) (bool)x"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) (x)", "L(x) ((bool)x)"}).form, mf::Form::other);
}

TEST(MacroForms, OtherHintsReject) {
  // Not converted to bool: __builtin_expect(0.5, 1) is 0.
  EXPECT_EQ(shape({"L(x) __builtin_expect((x), 1)", "L(x) (x)"}).form, mf::Form::other);
  // Another expression, another argument, a constant that is not one.
  EXPECT_EQ(shape({"L(x) __builtin_expect(!!(x + 1), 1)", "L(x) (x)"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x, y) __builtin_expect(!!(x), 1)", "L(x, y) (x)"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) __builtin_expect(!!(x), k)", "L(x) (x)"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) __builtin_expect(!!(x), 1, 2)", "L(x) (x)"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) (x) + 0", "L(x) (x)"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) (x) == (x)", "L(x) (x)"}).form, mf::Form::other);
  EXPECT_EQ(shape({"L(x) !(x)", "L(x) (x)"}).form, mf::Form::other);
}
