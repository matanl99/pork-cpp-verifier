#include "ShieldClasses.hpp"

#include <gtest/gtest.h>

using namespace pork::shield;

namespace {

using Names = std::set<std::string>;

// A graph from (symbol, section, code) and (section, references).
CodeGraph graph(std::initializer_list<std::tuple<std::string, std::string, bool>> symbols,
                std::initializer_list<std::pair<std::string, Names>> relocations) {
  CodeGraph g;
  for (const auto& [name, section, code] : symbols) g.symbols[name] = {section, code};
  for (const auto& [section, names] : relocations) g.relocations[section] = names;
  return g;
}

// A function in its own section, as the builder compiles one.
std::tuple<std::string, std::string, bool> fn(const std::string& name) { return {name, ".text." + name, true}; }

const std::string kPushBack = "_ZNSt6vectorIiSaIiEE9push_backERKi";
const std::string kRealloc = "_ZNSt6vectorIiSaIiEE17_M_realloc_appendIJRKiEEEvDpOT_";

}  // namespace

TEST(ShieldClasses, StdNames) {
  EXPECT_TRUE(stdName("_ZSt4sortIPiEvT_S1_"));
  EXPECT_TRUE(stdName(kPushBack));
  EXPECT_TRUE(stdName("_ZNKSt6vectorIiSaIiEE4sizeEv"));
  EXPECT_TRUE(stdName("_ZN9__gnu_cxx13new_allocatorIiE8allocateEmPKv"));
  EXPECT_TRUE(stdName("_ZZNSt6vectorIiSaIiEE4dataEvE1x"));  // a local entity of a std function
  EXPECT_FALSE(stdName("_ZN3Box3getEv"));
  EXPECT_FALSE(stdName("_Z4makei"));
  EXPECT_FALSE(stdName("strlen"));
}

TEST(ShieldClasses, LibraryFunctionIsAnEntry) {
  auto g = graph({fn("_Z1fv")}, {{".text._Z1fv", {"strlen"}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.product.at("_Z1fv").entries, Names{"strlen"});
  EXPECT_TRUE(c.product.at("_Z1fv").outside.empty());
  EXPECT_TRUE(c.implementation.empty());
  EXPECT_TRUE(c.unreached.empty());
}

TEST(ShieldClasses, ProductFunctionsLanguageSupportAndDataNamesStopTheWalk) {
  // Another product function (in another object), operator new, the
  // exception runtime and a virtual table of the library: no entries.
  auto g = graph({fn("_Z1fv")}, {{".text._Z1fv", {"_Z1gv", "_Znwm", "__cxa_throw", "memcpy", "_ZTVSt9exception"}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv", "_Z1gv"});
  EXPECT_EQ(c.product.at("_Z1fv"), Reach{});
}

TEST(ShieldClasses, VirtualTableReachedThroughData) {
  // f names S's virtual table, which names S::get, an inline function of
  // the object: project code outside the inventory, reached.
  auto g = graph({fn("_Z1fv"), {"_ZTV1S", ".data.rel.ro._ZTV1S", false}, fn("_ZNK1S3getEv")},
                 {{".text._Z1fv", {"_ZTV1S"}}, {".data.rel.ro._ZTV1S", {"_ZNK1S3getEv", "_ZTI1S"}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.product.at("_Z1fv").outside, Names{"_ZNK1S3getEv"});
  EXPECT_TRUE(c.product.at("_Z1fv").entries.empty());
  EXPECT_TRUE(c.reached.contains("_ZNK1S3getEv"));
  EXPECT_TRUE(c.unreached.empty());
}

TEST(ShieldClasses, ProjectVirtualTablesAreRoots) {
  // Impl's table names its implicit virtual destructor, which no function
  // calls: reached code, with a walk of its own, not unreached.
  auto g = graph({fn("_ZNK4Impl3getEv"), {"_ZTV4Impl", ".data.rel.ro._ZTV4Impl", false}, fn("_ZN4ImplD2Ev")},
                 {{".data.rel.ro._ZTV4Impl", {"_ZNK4Impl3getEv", "_ZN4ImplD2Ev", "_ZTI4Impl"}}});
  auto c = classifyObject(g, {"_ZNK4Impl3getEv"}, {"_ZNK4Impl3getEv"});
  EXPECT_TRUE(c.reached.contains("_ZN4ImplD2Ev"));
  EXPECT_TRUE(c.unreached.empty());
  EXPECT_TRUE(c.tablesWithLibraryCode.empty());
}

TEST(ShieldClasses, ProjectVirtualTableNamingLibraryCodeIsReported) {
  // An entry the object does not define is library code no analysed call
  // names; a std type's table is the library's and not walked.
  auto g = graph({fn("_Z1fv"), {"_ZTV4Impl", ".data.rel.ro._ZTV4Impl", false},
                  {"_ZTVSt9exception", ".data.rel.ro._ZTVSt9exception", false}},
                 {{".data.rel.ro._ZTV4Impl", {"__cxa_pure_virtual", "_ZN4Base3runEv"}},
                  {".data.rel.ro._ZTVSt9exception", {"_ZNKSt9exception4whatEv"}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.tablesWithLibraryCode, (std::map<std::string, Names>{{"_ZTV4Impl", {"_ZN4Base3runEv"}}}));
}

TEST(ShieldClasses, StdCodeIsFollowedAndWhatItReachesIsImplementation) {
  // f calls the instance of vector::push_back the object defines; that
  // calls another std instance and malloc. f's entry is push_back; the
  // rest is std code that covered std code reaches.
  auto g = graph({fn("_Z1fv"), fn(kPushBack), fn(kRealloc)},
                 {{".text._Z1fv", {kPushBack}}, {".text." + kPushBack, {kRealloc}}, {".text." + kRealloc, {"malloc"}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  const auto& f = c.product.at("_Z1fv");
  EXPECT_EQ(f.entries, Names{kPushBack});
  EXPECT_EQ(f.stdCode, (Names{kPushBack, kRealloc}));
  EXPECT_EQ(c.implementation, (Names{kRealloc, "malloc"}));
}

TEST(ShieldClasses, ProjectSpecializationInStdIsStdCodeForTheAnalysisToSettle) {
  // std::less<Mine>::operator(), defined by the project: by its name it is
  // std code, and only the analysis tells it is the project's.
  const std::string less = "_ZNKSt4lessI4MineEclERKS0_S3_";
  auto g = graph({fn("_Z1fv"), fn(less)}, {{".text._Z1fv", {less}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.product.at("_Z1fv").stdCode, Names{less});
  EXPECT_EQ(c.product.at("_Z1fv").entries, Names{less});
  EXPECT_TRUE(c.reached.contains(less));
}

TEST(ShieldClasses, LambdaReachedFromStdCodeIsTheProjects) {
  // std::for_each, instantiated in the object, calls f's lambda: code of
  // the project (not in std's namespaces), reached through std code.
  const std::string forEach = "_ZSt8for_eachIPiZ1fvE3$_0ET0_T_S3_S2_";
  const std::string lambda = "_ZZ1fvENK3$_0clEi";
  auto g = graph({fn("_Z1fv"), fn(forEach), fn(lambda)},
                 {{".text._Z1fv", {forEach}}, {".text." + forEach, {lambda}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.product.at("_Z1fv").outside, Names{lambda});
  EXPECT_TRUE(c.reached.contains(lambda));
}

TEST(ShieldClasses, LocalSymbolNamedByItsSection) {
  // A relocation against a local function names its section.
  auto g = graph({fn("_Z1fv"), fn("_ZL4helpv")}, {{".text._Z1fv", {".text._ZL4helpv"}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.product.at("_Z1fv").outside, Names{"_ZL4helpv"});
}

TEST(ShieldClasses, ReachedCodeIsWalkedToAFixpoint) {
  // f reaches an inline constructor, which calls an inline helper, which
  // calls strlen: each has its own walk.
  auto g = graph({fn("_Z1fv"), fn("_ZN1SC2Ev"), fn("_ZN1S4initEv")},
                 {{".text._Z1fv", {"_ZN1SC2Ev"}}, {".text._ZN1SC2Ev", {"_ZN1S4initEv"}},
                  {".text._ZN1S4initEv", {"strlen"}}});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.product.at("_Z1fv").outside, Names{"_ZN1SC2Ev"});
  EXPECT_EQ(c.reached.at("_ZN1SC2Ev").outside, Names{"_ZN1S4initEv"});
  EXPECT_EQ(c.reached.at("_ZN1S4initEv").entries, Names{"strlen"});
}

TEST(ShieldClasses, WeakCopyInTwoObjects) {
  // Two objects each have a copy of one inline function: each object's
  // walk reaches its own copy, and Run::match keeps one row.
  auto one = graph({fn("_Z1fv"), fn("_ZNK1S3getEv")}, {{".text._Z1fv", {"_ZNK1S3getEv"}}});
  auto two = graph({fn("_Z1gv"), fn("_ZNK1S3getEv")}, {{".text._Z1gv", {"_ZNK1S3getEv"}}});
  const Names own{"_Z1fv", "_Z1gv"};
  EXPECT_EQ(classifyObject(one, {"_Z1fv"}, own).product.at("_Z1fv").outside, Names{"_ZNK1S3getEv"});
  EXPECT_EQ(classifyObject(two, {"_Z1gv"}, own).product.at("_Z1gv").outside, Names{"_ZNK1S3getEv"});
}

TEST(ShieldClasses, CodeNoProductFunctionReachesIsNamed) {
  // A static initializer's code no product function reaches; the
  // language's own helpers do not count.
  auto g = graph({fn("_Z1fv"), fn("_GLOBAL__sub_I_a.cpp"), fn("__clang_call_terminate")}, {});
  auto c = classifyObject(g, {"_Z1fv"}, {"_Z1fv"});
  EXPECT_EQ(c.unreached, std::vector<std::string>{"_GLOBAL__sub_I_a.cpp"});
}
