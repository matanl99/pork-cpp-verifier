#include "Assumptions.hpp"
#include "StackUsage.hpp"

#include <gtest/gtest.h>

using pork::addStackUsage;
using pork::frameOf;
using pork::FrameState;
using pork::FunctionFrame;
using pork::StackFrame;
using pork::StackFrames;

// SLV-250: the lines clang 23 writes with -fstack-usage (no column, the
// mangled name), C++ and C.
TEST(StackUsage, ReadsClangsForm) {
  StackFrames frames;
  EXPECT_FALSE(addStackUsage(frames,
                             "s.cpp:4:_Z4leafi\t264\tstatic\n"
                             "s.cpp:6:_Z3reci\t0\tstatic\n"
                             "c.c:1:f\t32\tstatic\n",
                             "s.su"));
  EXPECT_EQ(frames.at("_Z4leafi"), (StackFrame{264, true}));
  EXPECT_EQ(frames.at("_Z3reci"), (StackFrame{0, true}));
  EXPECT_EQ(frames.at("f"), (StackFrame{32, true}));
  EXPECT_EQ(frames.size(), 3U);
}

// Clang keeps a UTF-8 identifier's bytes in the mangled name.
TEST(StackUsage, ReadsUtf8Names) {
  StackFrames frames;
  EXPECT_FALSE(addStackUsage(frames, "names.cpp:2:_Z6l\xc3\xa4ngdi\t8\tstatic\n", "names.su"));
  EXPECT_EQ(frames.at("_Z6l\xc3\xa4ngdi"), (StackFrame{8, true}));
  // GCC's form stays rejected, also with such a name.
  EXPECT_TRUE(addStackUsage(frames, "names.cpp:2:5:int l\xc3\xa4ngd(int)\t16\tstatic\n", "names.su"));
}

// A function the compiler made has no line (clang 23); with another colon
// the place is no file and name.
TEST(StackUsage, ReadsCompilerMadeFunctions) {
  StackFrames frames;
  EXPECT_FALSE(addStackUsage(frames, "t.cpp:__clang_call_terminate\t8\tstatic\n", "t.su"));
  EXPECT_EQ(frames.at("__clang_call_terminate"), (StackFrame{8, true}));
  EXPECT_TRUE(addStackUsage(frames, "a.cpp:x:_Z1av\t8\tstatic\n", "a.su"));
  EXPECT_TRUE(addStackUsage(frames, ":_Z1av\t8\tstatic\n", "a.su"));
}

// An inline function or template instance in several units: the largest
// size; a line that is not static makes the frame unknown in either order.
TEST(StackUsage, LargestSizeAndDynamicDominates) {
  StackFrames frames;
  EXPECT_FALSE(addStackUsage(frames, "a.cpp:3:_Z4stepi\t8\tstatic\n", "a.su"));
  EXPECT_FALSE(addStackUsage(frames, "b.cpp:3:_Z4stepi\t24\tstatic\n", "b.su"));
  EXPECT_EQ(frames.at("_Z4stepi"), (StackFrame{24, true}));

  EXPECT_FALSE(addStackUsage(frames, "a.cpp:9:_Z1gv\t16\tdynamic\n", "a.su"));
  EXPECT_FALSE(addStackUsage(frames, "b.cpp:9:_Z1gv\t8\tstatic\n", "b.su"));
  EXPECT_FALSE(frames.at("_Z1gv").known);
  EXPECT_FALSE(addStackUsage(frames, "b.cpp:9:_Z1hv\t8\tstatic\n", "b.su"));
  EXPECT_FALSE(addStackUsage(frames, "a.cpp:9:_Z1hv\t16\tdynamic,bounded\n", "a.su"));
  EXPECT_FALSE(frames.at("_Z1hv").known);
}

// Another form stops at its line; the lines before it were added.
TEST(StackUsage, OtherFormsNameTheLine) {
  StackFrames frames;
  auto gcc = addStackUsage(frames, "\nr.cpp:3:5:_Z1hi\t16\tstatic\n", "r.su");
  ASSERT_TRUE(gcc);
  EXPECT_EQ(gcc->file, "r.su");
  EXPECT_EQ(gcc->line, 2U);
  EXPECT_NE(gcc->message.find("GCC"), std::string::npos);

  auto demangled = addStackUsage(frames, "r.cpp:1:5:int f(int)\t8\tstatic\n", "r.su");
  ASSERT_TRUE(demangled);
  EXPECT_EQ(demangled->line, 1U);

  auto ok_then_bad = addStackUsage(frames, "a.cpp:1:_Z1av\t8\tstatic\na.cpp:2:_Z1bv\tlots\tstatic\n", "a.su");
  ASSERT_TRUE(ok_then_bad);
  EXPECT_EQ(ok_then_bad->line, 2U);
  EXPECT_TRUE(frames.contains("_Z1av"));
  EXPECT_FALSE(frames.contains("_Z1bv"));

  for (const char* bad : {"a.cpp:1:_Z1av 8 static", "a.cpp:1:_Z1av\t8\tstatic\textra", "_Z1av\t8\tstatic",
                          "a.cpp:1:_Z1av\t8\tvolatile", "a.cpp:1:_Z1av\t-8\tstatic",
                          "a.cpp:1:_Z1av\t99999999999999999999999\tstatic", "a.cpp:x:_Z1av\t8\tstatic"}) {
    StackFrames none;
    auto error = addStackUsage(none, bad, "a.su");
    EXPECT_TRUE(error) << bad;
    EXPECT_TRUE(none.empty()) << bad;
  }
}

// SLV-251 (b): a function's frame over its linker names (a constructor has
// C1 and C2); a missing name is missing, not 0; an unknown one dominates.
TEST(StackUsage, FrameOfAFunction) {
  StackFrames frames;
  EXPECT_FALSE(addStackUsage(frames,
                             "a.cpp:2:_ZN1SC2Ev\t16\tstatic\n"
                             "a.cpp:2:_ZN1SC1Ev\t24\tstatic\n"
                             "a.cpp:5:_Z4zerov\t0\tstatic\n"
                             "a.cpp:7:_Z3dynv\t32\tdynamic\n",
                             "a.su"));
  EXPECT_EQ(frameOf(frames, {"_ZN1SC1Ev", "_ZN1SC2Ev"}), (FunctionFrame{FrameState::present, 24}));
  EXPECT_EQ(frameOf(frames, {"_Z4zerov"}), (FunctionFrame{FrameState::present, 0}));
  EXPECT_EQ(frameOf(frames, {"_Z6inlinev"}), (FunctionFrame{FrameState::missing, 0}));
  EXPECT_EQ(frameOf(frames, {}), (FunctionFrame{FrameState::missing, 0}));
  EXPECT_EQ(frameOf(frames, {"_Z4zerov", "_Z3dynv"}), (FunctionFrame{FrameState::unknown, 0}));
}

// SLV-251: units merge; a body from any unit defines the node, names are
// united, a declaration alone does not replace a body.
TEST(StackUsage, GraphsMergeOverUnits) {
  using pork::StackCall;
  using pork::StackGraph;
  using pork::StackNode;
  StackGraph all;
  StackGraph a;
  a["c:@F@f#"] = StackNode{"f", {"_Z1fv"}, true, {StackCall{"c:@F@g#", "a.cpp", 3, 5}}};
  a["c:@F@g#"] = StackNode{"g", {"_Z1gv"}, false, {}};
  pork::mergeStackGraph(all, std::move(a));
  StackGraph b;
  b["c:@F@g#"] = StackNode{"g", {"_Z1gv"}, true, {StackCall{"", "b.cpp", 7, 1}}};
  b["c:@F@f#"] = StackNode{"f", {"_Z1fv"}, false, {}};
  pork::mergeStackGraph(all, std::move(b));
  ASSERT_EQ(all.size(), 2U);
  EXPECT_TRUE(all.at("c:@F@f#").defined);
  ASSERT_EQ(all.at("c:@F@f#").calls.size(), 1U);
  EXPECT_EQ(all.at("c:@F@f#").calls[0].usr, "c:@F@g#");
  EXPECT_TRUE(all.at("c:@F@g#").defined);
  ASSERT_EQ(all.at("c:@F@g#").calls.size(), 1U);
  EXPECT_TRUE(all.at("c:@F@g#").calls[0].usr.empty());  // an indirect call
  EXPECT_EQ(all.at("c:@F@g#").linkNames, std::vector<std::string>{"_Z1gv"});
}

namespace {

pork::StackNode body(std::string name, std::string link, std::vector<pork::StackCall> calls = {}) {
  return pork::StackNode{std::move(name), {std::move(link)}, true, std::move(calls)};
}
pork::StackCall to(std::string usr, unsigned line = 1) { return pork::StackCall{std::move(usr), "a.cpp", line, 1}; }

}  // namespace

TEST(StackUsage, ShortLibraryFrames) {
  pork::StackGraph g;
  g["root"] = body("root", "root", {to("a"), to("b"), to("a"), to("mine")});
  g["a"] = pork::StackNode{"std::a", {"a"}, false, {}};
  pork::StackGraph unit;
  unit["a"] = body("std::a", "a");
  unit["a"].standardLibrary = true;
  pork::mergeStackGraph(g, std::move(unit));
  g["b"] = body("std::b<int, int>::get", "b");
  g["b"].standardLibrary = true;
  g["mine"] = body("std::hash<Key>::operator()", "mine");
  StackFrames frames{{"root", {32, true}}};
  pork::StackSummary summary;
  summary.inserted = 0;
  auto bound = pork::stackBounds(g, frames, {}, summary, {}, {"root"}, "my dir").at("root");
  EXPECT_EQ(bound.bytes, 168U);
  EXPECT_EQ(pork::shortAssumptions(bound.assumptions),
            (std::vector<std::string>{"compiler-inserted calls use <= 0",
                                      "my dir has every frame (2 missing std frames counted as 0)",
                                      "my dir has every frame (no frame for std::hash<Key>::operator())"}));
  EXPECT_EQ(pork::fullAssumptions(bound.assumptions),
            (std::vector<std::string>{"compiler-inserted calls use <= 0", "my dir has every frame (no frame for std::a)",
                                      "my dir has every frame (no frame for std::b<int, int>::get)",
                                      "my dir has every frame (no frame for std::hash<Key>::operator())"}));
  frames["a"] = {16, true};
  bound = pork::stackBounds(g, frames, {}, summary, {}, {"root"}, "my dir").at("root");
  EXPECT_EQ(bound.bytes, 184U);
  EXPECT_EQ(pork::shortAssumptions(bound.assumptions).at(1), "my dir has every frame (1 missing std frame counted as 0)");
}

// SLV-251, SLV-252: the examples of the spec (R = 8, Z = 128, inserted 64).
TEST(StackUsage, BoundsOfTheSpecExamples) {
  pork::StackGraph g;
  g["leaf"] = body("leaf", "_Z4leafi");
  g["mid"] = body("mid", "_Z3midi", {to("leaf")});
  g["rec"] = body("rec", "_Z3reci", {to("rec")});
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z4leafi\t264\tstatic\na.cpp:2:_Z3midi\t264\tstatic\n"
                                     "a.cpp:3:_Z3reci\t136\tstatic\n", "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "# test\ninserted 64\n", "stack.txt"));
  auto b = pork::stackBounds(g, frames, {{"rec", 13}}, summary, {}, {"leaf", "mid", "rec"}, "DIR");
  EXPECT_EQ(b.at("leaf").bytes, 392U);
  EXPECT_EQ(b.at("mid").bytes, 664U);
  EXPECT_EQ(b.at("rec").bytes, 2000U);
  EXPECT_TRUE(b.at("mid").assumptions.contains("compiler-inserted calls use <= 64"));

  // The same proof with the -O2 frame of 0: 13 * 8 + 128.
  StackFrames o2;
  ASSERT_FALSE(addStackUsage(o2, "a.cpp:3:_Z3reci\t0\tstatic\n", "a.su"));
  EXPECT_EQ(pork::stackBounds(g, o2, {{"rec", 13}}, summary, {}, {"rec"}, "DIR").at("rec").bytes, 232U);
}

// Missing frames, summaries for functions without a body, and every kind of
// unknown, with the first one in source order as the reason.
TEST(StackUsage, AssumptionsAndUnknowns) {
  pork::StackGraph g;
  g["top"] = body("top", "_Z3topv", {to("inl", 1), to("memchr", 2)});
  g["inl"] = body("inl", "_Z3inlv");
  g["memchr"] = pork::StackNode{"memchr", {"memchr"}, false, {}};
  g["ind"] = body("ind", "_Z3indv", {pork::StackCall{"", "a.cpp", 7, 3}, to("memchr", 8)});
  g["rec"] = body("rec", "_Z3recv", {to("rec")});
  g["gone"] = body("gone", "_Z4gonev");
  g["dyn"] = body("dyn", "_Z3dynv");
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames,
                             "a.cpp:1:_Z3topv\t32\tstatic\na.cpp:2:_Z3indv\t8\tstatic\n"
                             "a.cpp:3:_Z3recv\t16\tstatic\na.cpp:4:_Z3dynv\t8\tdynamic\n",
                             "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "inserted 0\nstack memchr 64\n", "stack.txt"));
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"top", "ind", "rec", "gone", "dyn"}, "DIR");
  // top: 32 + max(128, 8 + 0, 8 + (0 + 128), 8 + 64) = 168.
  EXPECT_EQ(b.at("top").bytes, 168U);
  EXPECT_TRUE(b.at("top").assumptions.contains("DIR has every frame (no frame for inl)"));
  EXPECT_TRUE(b.at("top").assumptions.contains("stack of memchr <= 64"));
  EXPECT_EQ(b.at("ind").unknown, "indirect call at a.cpp:7");
  EXPECT_TRUE(b.at("ind").assumptions.empty());
  EXPECT_EQ(b.at("rec").unknown, "recursion in rec has no proved depth");
  EXPECT_EQ(b.at("gone").unknown, "no frame for gone");
  EXPECT_EQ(b.at("dyn").unknown, "frame of dyn is not static");

  // Depth first in source order: inl (line 1) is reached before memchr.
  pork::StackSummary onlyInserted;
  ASSERT_FALSE(pork::addStackSummary(onlyInserted, "inserted 0\n", "stack.txt"));
  EXPECT_EQ(pork::stackBounds(g, frames, {}, onlyInserted, {}, {"top"}, "DIR").at("top").unknown,
            "memchr has no frame size");
  pork::StackSummary noInserted;
  ASSERT_FALSE(pork::addStackSummary(noInserted, "stack memchr 64\n", "stack.txt"));
  EXPECT_EQ(pork::stackBounds(g, frames, {}, noInserted, {}, {"top"}, "DIR").at("top").unknown,
            "no bound for compiler-inserted calls");
  EXPECT_TRUE(pork::addStackSummary(noInserted, "stack memchr\n", "stack.txt"));
}

// SLV-251: a summary line may name a function as Pork prints it (with
// spaces, for every overload); a mangled line for the same function wins.
TEST(StackUsage, SummaryByQualifiedName) {
  pork::StackGraph g;
  g["top"] = body("top", "_Z3topv", {to("new1", 1), to("new2", 2), to("fail", 3)});
  g["new1"] = pork::StackNode{"operator new", {"_Znwm"}, false, {}};
  g["new2"] = pork::StackNode{"operator new", {"_ZnwmRKSt9nothrow_t"}, false, {}};
  g["fail"] = pork::StackNode{"std::__glibcxx_assert_fail", {"_ZSt21__glibcxx_assert_failPKciS0_S0_"}, false, {}};
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z3topv\t16\tstatic\n", "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary,
                                     "inserted 0\nstack operator new   32 # every overload\n"
                                     "stack std::__glibcxx_assert_fail 256\n"
                                     "stack _ZSt21__glibcxx_assert_failPKciS0_S0_ 64\n",
                                     "stack.txt"));
  EXPECT_EQ(summary.names.at("operator new"), 32U);
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  // 16 + max(128, 8 + 32, 8 + 32, 8 + 64): the mangled line wins for fail.
  EXPECT_EQ(b.at("top").bytes, 144U);
  EXPECT_TRUE(b.at("top").assumptions.contains("stack of operator new <= 32"));
  EXPECT_TRUE(b.at("top").assumptions.contains("stack of _ZSt21__glibcxx_assert_failPKciS0_S0_ <= 64"));
  EXPECT_FALSE(b.at("top").assumptions.contains("stack of std::__glibcxx_assert_fail <= 256"));
  // operator() is a name; a signature is not.
  EXPECT_FALSE(pork::addStackSummary(summary, "stack S::operator() 8\nstack operator delete[] 8\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "stack f(int) 8\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "stack operator new\n", "stack.txt"));
}

// SLV-251: a `-nonfatal` line adds the assumption that the fatal-error path
// is not taken; a `-nohandler` line is used only when the program does not
// name std::set_new_handler; unknown keyword suffixes are refused.
TEST(StackUsage, SummaryConditions) {
  pork::StackGraph g;
  g["top"] = body("top", "_Z3topv", {to("malloc", 1), to("new", 2)});
  g["malloc"] = pork::StackNode{"malloc", {"malloc"}, false, {}};
  g["new"] = pork::StackNode{"operator new", {"_Znwm"}, false, {}};
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z3topv\t16\tstatic\n", "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary,
                                     "inserted-nonfatal 0\nstack-nonfatal malloc 200\n"
                                     "stack-nonfatal-nohandler _Znwm 240\n",
                                     "stack.txt"));
  EXPECT_TRUE(summary.insertedNonfatal);
  EXPECT_TRUE(summary.nonfatal.contains("malloc"));
  EXPECT_TRUE(summary.nohandler.contains("_Znwm"));
  EXPECT_FALSE(summary.nohandler.contains("malloc"));
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  // 16 + max(128, 8 + 0, 8 + 200, 8 + 240).
  EXPECT_EQ(b.at("top").bytes, 264U);
  EXPECT_TRUE(b.at("top").assumptions.contains(std::string(pork::kFatalPathNotTaken)));
  EXPECT_TRUE(b.at("top").assumptions.contains("stack of _Znwm <= 240"));

  // The program names std::set_new_handler: the -nohandler line is unusable.
  g["set"] = pork::StackNode{"std::set_new_handler", {"_ZSt15set_new_handlerPFvvE"}, false, {}};
  b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  EXPECT_FALSE(b.at("top").bytes);
  EXPECT_NE(b.at("top").unknown.find("known only without a new handler"), std::string::npos);

  // A later plain line for the same name drops the condition.
  ASSERT_FALSE(pork::addStackSummary(summary, "stack _Znwm 300\nstack malloc 200\n", "user.txt"));
  EXPECT_FALSE(summary.nohandler.contains("_Znwm"));
  EXPECT_FALSE(summary.nonfatal.contains("malloc"));
  b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  EXPECT_EQ(b.at("top").bytes, 16U + 8U + 300U);

  EXPECT_TRUE(pork::addStackSummary(summary, "stack-nohandler-nonfatal _Znwm 8\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "inserted-nohandler 8\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "stack-fast malloc 8\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "stacks malloc 8\n", "stack.txt"));
}

// SLV-251: a `-depth` line adds the assumption of every `depth` line, and
// is unknown without one; `depth` takes a linker name, name@version or the
// tool's <library>+0x<address>, and n >= 1.
TEST(StackUsage, SummaryCallCycleDepth) {
  pork::StackGraph g;
  g["top"] = body("top", "_Z3topv", {to("malloc", 1)});
  g["malloc"] = pork::StackNode{"malloc", {"malloc"}, false, {}};
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z3topv\t16\tstatic\n", "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "inserted 0\nstack-nonfatal-depth malloc 300\n", "stack.txt"));
  EXPECT_TRUE(summary.depthBound.contains("malloc"));
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  EXPECT_FALSE(b.at("top").bytes);
  EXPECT_NE(b.at("top").unknown.find("no depth line gives the bound"), std::string::npos);

  ASSERT_FALSE(pork::addStackSummary(summary, "depth libc.so.6+0xa7b20 1\n", "stack.txt"));
  b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  // 16 + max(128, 8 + 0, 8 + 300).
  EXPECT_EQ(b.at("top").bytes, 324U);
  EXPECT_TRUE(b.at("top").assumptions.contains("the call cycle through libc.so.6+0xa7b20 is at most 1 deep"));
  EXPECT_TRUE(b.at("top").assumptions.contains(std::string(pork::kFatalPathNotTaken)));
  EXPECT_EQ(pork::assumptionKind("the call cycle through libc.so.6+0xa7b20 is at most 1 deep"),
            pork::AssumptionKind::trusted);

  // The inserted line too.
  pork::StackSummary ins;
  ASSERT_FALSE(pork::addStackSummary(ins, "inserted-nonfatal-depth 64\n", "stack.txt"));
  b = pork::stackBounds(g, frames, {}, ins, {}, {"top"}, "DIR");
  EXPECT_FALSE(b.at("top").bytes);
  ASSERT_FALSE(pork::addStackSummary(ins, "depth tcache_init@GLIBC_2.2.5 2\nstack malloc 8\n", "stack.txt"));
  b = pork::stackBounds(g, frames, {}, ins, {}, {"top"}, "DIR");
  EXPECT_EQ(b.at("top").bytes, 16U + 128U);
  EXPECT_TRUE(b.at("top").assumptions.contains("the call cycle through tcache_init@GLIBC_2.2.5 is at most 2 deep"));

  // A routine named as on a stack line: qualified, also with spaces.
  pork::StackSummary named;
  ASSERT_FALSE(pork::addStackSummary(named,
                                     "inserted 0\nstack-depth malloc 8\ndepth tally::bump 2\n"
                                     "depth operator new 2\ndepth operator delete[] 3\n",
                                     "stack.txt"));
  EXPECT_EQ(named.depths.at("operator new"), 2U);
  b = pork::stackBounds(g, frames, {}, named, {}, {"top"}, "DIR");
  EXPECT_EQ(b.at("top").bytes, 16U + 128U);
  EXPECT_TRUE(b.at("top").assumptions.contains("the call cycle through tally::bump is at most 2 deep"));
  EXPECT_TRUE(b.at("top").assumptions.contains("the call cycle through operator new is at most 2 deep"));
  EXPECT_TRUE(b.at("top").assumptions.contains("the call cycle through operator delete[] is at most 3 deep"));

  EXPECT_TRUE(pork::addStackSummary(summary, "depth malloc 0\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "depth tally::bump 0\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "depth tally::bump(int) 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "depth libc.so.6+0x 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "depth lib c+0x10 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "depth malloc\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "depth f(int) 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "depth libc+0x 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "stack-depth-nonfatal malloc 8\n", "stack.txt"));
}

// SLV-251: a line of the user's file whose name no callee without a body
// has is noticed, in line order; a general line is known even when a
// mangled line wins; the built-in file's lines are not noticed.
TEST(StackUsage, UnusedSummaryLines) {
  pork::StackGraph g;
  g["top"] = body("top", "_Z3topv", {to("new1", 1), to("def", 2)});
  g["new1"] = pork::StackNode{"operator new", {"_Znwm"}, false, {}};
  g["def"] = body("def", "_Z3defv");
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "stack nobody::builtin 8\n", "summaries/stack.txt"));
  ASSERT_FALSE(pork::addStackSummary(summary,
                                     "inserted 0\nstack operator new 32\nstack _Znwm 16\n"
                                     "stack _Z8unlinkedv 77\nstack def 8\nstack nobody::unused 91\n",
                                     "mine.txt"));
  EXPECT_EQ(pork::unusedStackSummaryLines(g, summary, "mine.txt"),
            (std::vector<std::string>{
                "mine.txt:4: stack summary name '_Z8unlinkedv' matches no called function without a body; the line "
                "is unused",
                "mine.txt:5: stack summary name 'def' matches no called function without a body; the line is unused",
                "mine.txt:6: stack summary name 'nobody::unused' matches no called function without a body; the "
                "line is unused"}));
  EXPECT_TRUE(pork::unusedStackSummaryLines(g, summary, "other.txt").empty());
}

// A cycle of two functions is one component: each counts its own rounds;
// the call leaving it is added once. Overflow is unknown.
TEST(StackUsage, MutualRecursionAndOverflow) {
  pork::StackGraph g;
  g["f"] = body("f", "_Z1fv", {to("g", 1)});
  g["g"] = body("g", "_Z1gv", {to("f", 2), to("h", 3)});
  g["h"] = body("h", "_Z1hv");
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z1fv\t8\tstatic\na.cpp:2:_Z1gv\t24\tstatic\na.cpp:3:_Z1hv\t200\tstatic\n",
                             "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "inserted 0\n", "stack.txt"));
  // 3 * (8 + 8) + 4 * (24 + 8) + max(128, 8, 8 + 200 + 128) = 48 + 128 + 336.
  auto b = pork::stackBounds(g, frames, {{"f", 3}, {"g", 4}}, summary, {}, {"f", "g"}, "DIR");
  EXPECT_EQ(b.at("f").bytes, 512U);
  EXPECT_EQ(b.at("g").bytes, 512U);
  EXPECT_EQ(pork::stackBounds(g, frames, {{"f", 3}}, summary, {}, {"f"}, "DIR").at("f").unknown,
            "recursion in g has no proved depth");

  StackFrames huge;
  ASSERT_FALSE(addStackUsage(huge, "a.cpp:1:_Z1fv\t18446744073709551615\tstatic\n", "a.su"));
  pork::StackGraph one;
  one["f"] = body("f", "_Z1fv");
  EXPECT_EQ(pork::stackBounds(one, huge, {}, summary, {}, {"f"}, "DIR").at("f").unknown, "bound too large");
}

// Every overflow says so: a summary size plus the return address, and a
// component's sum whose terms fit.
TEST(StackUsage, OverflowKeepsItsReason) {
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "inserted 64\nstack lib 18446744073709551615\n", "stack.txt"));
  pork::StackGraph g;
  g["a"] = body("a", "_Z1av", {to("lib")});
  g["lib"] = pork::StackNode{"lib", {"lib"}, false, {}};
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z1av\t16\tstatic\n", "a.su"));
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"a"}, "DIR");
  EXPECT_EQ(b.at("a").bytes, std::nullopt);
  EXPECT_EQ(b.at("a").unknown, "bound too large");
  // The control: 16 + max(128, 72, 8 + 156) = 180.
  pork::StackSummary small;
  ASSERT_FALSE(pork::addStackSummary(small, "inserted 64\nstack lib 156\n", "stack.txt"));
  EXPECT_EQ(pork::stackBounds(g, frames, {}, small, {}, {"a"}, "DIR").at("a").bytes, 180U);

  pork::StackGraph cycle;
  cycle["a"] = body("a", "_Z1av", {to("b")});
  cycle["b"] = body("b", "_Z1bv", {to("a")});
  StackFrames halves;
  ASSERT_FALSE(addStackUsage(halves, "a.cpp:1:_Z1av\t9223372036854775807\tstatic\na.cpp:2:_Z1bv\t9223372036854775807\tstatic\n",
                             "a.su"));
  auto c = pork::stackBounds(cycle, halves, {{"a", 1}, {"b", 1}}, summary, {}, {"a", "b"}, "DIR");
  EXPECT_EQ(c.at("a").unknown, "bound too large");
  EXPECT_EQ(c.at("b").unknown, "bound too large");
}

// The first unknown starts from the reported function, whatever the order
// of the roots asked for.
TEST(StackUsage, ReasonStartsFromEachRoot) {
  pork::StackGraph g;
  g["a"] = body("a", "_Z1av", {pork::StackCall{"", "demo.cpp", 1, 3}, pork::StackCall{"b", "demo.cpp", 2, 3}});
  g["b"] = body("b", "_Z1bv", {pork::StackCall{"", "demo.cpp", 4, 3}, pork::StackCall{"a", "demo.cpp", 5, 3}});
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "demo.cpp:1:_Z1av\t16\tstatic\ndemo.cpp:4:_Z1bv\t16\tstatic\n", "demo.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "inserted 64\n", "stack.txt"));
  for (const std::vector<std::string>& roots : {std::vector<std::string>{"a", "b"}, std::vector<std::string>{"b", "a"}}) {
    auto r = pork::stackBounds(g, frames, {{"a", 1}, {"b", 1}}, summary, {}, roots, "DIR");
    EXPECT_EQ(r.at("a").unknown, "indirect call at demo.cpp:1");
    EXPECT_EQ(r.at("b").unknown, "indirect call at demo.cpp:4");
  }
}

// A # starts a comment anywhere on a line.
TEST(StackUsage, SummaryCommentsToTheEndOfTheLine) {
  pork::StackSummary summary;
  EXPECT_FALSE(pork::addStackSummary(summary, "inserted 64 # normal build\n   \n# only a comment\nstack memchr 32#libc\n",
                                     "stack.txt"));
  EXPECT_EQ(summary.inserted, 64U);
  EXPECT_EQ(summary.sizes.at("memchr"), 32U);
}

// SLV-257: the places that start a thread in a root's own body: the entry's
// bound plus the start routine's use; unknown without a `thread` line, with
// the entry's reason, for an unknown entry, and when the sum does not fit.
// A deferred task's call is unknown with its reason (SLV-257).
TEST(StackUsage, ThreadBoundsAndUnknowns) {
  pork::StackGraph g;
  g["leaf"] = body("leaf", "_Z4leafi");
  g["inl"] = body("inl", "_Z3inlv");
  g["huge"] = body("huge", "_Z4hugev");
  g["run"] = body("run", "_Z3runv");
  g["run"].threads = {pork::StackThread{"leaf", "a.cpp", 3, 1}, pork::StackThread{"inl", "a.cpp", 4, 1},
                      pork::StackThread{"", "a.cpp", 5, 1}, pork::StackThread{"huge", "a.cpp", 6, 1}};
  g["fetch"] = body("fetch", "_Z5fetchv");
  g["fetch"].calls.push_back(pork::StackCall{"", "a.cpp", 9, 1, "a deferred task may run on this stack"});
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z4leafi\t264\tstatic\na.cpp:2:_Z3runv\t40\tstatic\n"
                                     "a.cpp:7:_Z4hugev\t18446744073709550987\tstatic\na.cpp:8:_Z5fetchv\t8\tstatic\n",
                             "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "inserted 64\n", "stack.txt"));
  auto noLine = pork::stackBounds(g, frames, {}, summary, {}, {"run"}, "DIR").at("run");
  EXPECT_EQ(noLine.bytes, 168U);  // the threads are not in run's own bound
  ASSERT_EQ(noLine.threads.size(), 4U);
  EXPECT_EQ(noLine.threads[0], (pork::ThreadStack{"a.cpp:3", std::nullopt, "no bound for the thread start routine"}));

  ASSERT_FALSE(pork::addStackSummary(summary, "thread 1024\n", "stack.txt"));
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"run", "fetch"}, "DIR");
  const auto& t = b.at("run").threads;
  EXPECT_EQ(t[0], (pork::ThreadStack{"a.cpp:3", 392U + 1024U, ""}));
  EXPECT_EQ(t[1], (pork::ThreadStack{"a.cpp:4", std::nullopt, "no frame for inl"}));
  EXPECT_EQ(t[2], (pork::ThreadStack{"a.cpp:5", std::nullopt, "the thread's function is not known"}));
  EXPECT_EQ(t[3], (pork::ThreadStack{"a.cpp:6", std::nullopt, "bound too large"}));
  EXPECT_TRUE(b.at("run").assumptions.contains("the thread start routine uses <= 1024"));
  EXPECT_EQ(b.at("fetch").unknown, "a deferred task may run on this stack");

  // A caller is charged the places of what it reaches, named by function,
  // also those a thread's entry starts, each once; its own first.
  g["leaf"].threads = {pork::StackThread{"huge", "b.cpp", 2, 1}};
  g["outer"] = body("outer", "_Z5outerv", {to("run", 1), to("run", 2)});
  g["outer"].threads = {pork::StackThread{"leaf", "a.cpp", 30, 1}};
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:29:_Z5outerv\t8\tstatic\n", "a.su"));
  auto o = pork::stackBounds(g, frames, {}, summary, {}, {"outer"}, "DIR").at("outer").threads;
  ASSERT_EQ(o.size(), 6U);
  EXPECT_EQ(pork::threadPlace(o[0]), "a.cpp:30");
  EXPECT_EQ(pork::threadPlace(o[1]), "a.cpp:3 (in run)");
  EXPECT_EQ(pork::threadPlace(o[5]), "b.cpp:2 (in leaf)");
  EXPECT_EQ(o[5].unknown, "bound too large");
}

// SLV-257: an async task's place takes the `async` line, not `thread`; the
// library's part on the calling thread is the `async-caller` line.
TEST(StackUsage, AsyncTasksUseTheirOwnLines) {
  pork::StackGraph g;
  g["leaf"] = body("leaf", "_Z4leafi");
  g["run"] = body("run", "_Z3runv");
  pork::StackCall caller{"", "a.cpp", 4, 1};
  caller.asyncCaller = true;
  g["run"].calls.push_back(caller);
  pork::StackThread task{"leaf", "a.cpp", 4, 1};
  task.async = true;
  g["run"].threads = {task};
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z4leafi\t264\tstatic\na.cpp:2:_Z3runv\t40\tstatic\n", "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary, "inserted 64\nthread 1024\n", "stack.txt"));
  auto none = pork::stackBounds(g, frames, {}, summary, {}, {"run"}, "DIR").at("run");
  EXPECT_EQ(none.unknown, "no bound for the library's part of std::async");
  ASSERT_EQ(none.threads.size(), 1U);
  EXPECT_EQ(none.threads[0].unknown, "no bound for the async task start routine");

  ASSERT_FALSE(pork::addStackSummary(summary, "async 2048 # libstdc++\nasync-caller 512\n", "stack.txt"));
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"run"}, "DIR").at("run");
  EXPECT_EQ(b.bytes, 40U + 8U + 512U);
  ASSERT_EQ(b.threads.size(), 1U);
  EXPECT_EQ(b.threads[0], (pork::ThreadStack{"a.cpp:4", 392U + 2048U, ""}));
  EXPECT_TRUE(b.assumptions.contains("the async task start routine uses <= 2048"));
  EXPECT_TRUE(b.assumptions.contains("the library's part of std::async uses <= 512"));
  EXPECT_FALSE(b.assumptions.contains("the thread start routine uses <= 1024"));
}

// SLV-251: a throw runs the unwinder on top of the stack at the throw: R + I
// + U for a throw expression, R + line + U for a function the data marks
// `throws`; without an `unwind` line both are unknown.
TEST(StackUsage, ThrowsAndTheUnwinder) {
  pork::StackGraph g;
  pork::StackCall raise = to("", 2);
  raise.throwSite = true;
  g["thrower"] = body("thrower", "_Z7throwerv", {raise});
  g["caller"] = body("caller", "_Z6callerv", {to("fmt", 3)});
  g["plain"] = body("plain", "_Z5plainv", {to("fmt2", 4)});
  g["fmt"] = pork::StackNode{"std::__throw_out_of_range_fmt", {"_ZSt24__throw_out_of_range_fmtPKcz"}, false, {}};
  g["fmt2"] = pork::StackNode{"other", {"other"}, false, {}};
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames,
                             "a.cpp:1:_Z7throwerv\t16\tstatic\na.cpp:1:_Z6callerv\t16\tstatic\n"
                             "a.cpp:1:_Z5plainv\t16\tstatic\n",
                             "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary,
                                     "inserted 64\nstack std::__throw_out_of_range_fmt 96\nstack other 40\n"
                                     "throws std::__throw_out_of_range_fmt\n",
                                     "stack.txt"));
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"thrower", "caller", "plain"}, "DIR");
  EXPECT_FALSE(b.at("thrower").bytes);
  EXPECT_EQ(b.at("thrower").unknown, "no bound for the unwinder (a throw at a.cpp:2)");
  EXPECT_FALSE(b.at("caller").bytes);
  EXPECT_EQ(b.at("caller").unknown, "no bound for the unwinder (std::__throw_out_of_range_fmt may throw)");
  EXPECT_EQ(b.at("plain").bytes, 16U + 128);  // max(128, 8 + 40)

  ASSERT_FALSE(pork::addStackSummary(summary, "unwind 2048\n", "stack.txt"));
  EXPECT_EQ(summary.unwind, 2048U);
  b = pork::stackBounds(g, frames, {}, summary, {}, {"thrower", "caller", "plain"}, "DIR");
  // 16 + 8 + 64 + 2048.
  EXPECT_EQ(b.at("thrower").bytes, 2136U);
  EXPECT_TRUE(b.at("thrower").assumptions.contains("the unwinder uses <= 2048"));
  EXPECT_EQ(pork::assumptionKind("the unwinder uses <= 2048"), pork::AssumptionKind::trusted);
  // 16 + 8 + 96 + 2048.
  EXPECT_EQ(b.at("caller").bytes, 2168U);
  EXPECT_TRUE(b.at("caller").assumptions.contains("the unwinder uses <= 2048"));
  EXPECT_EQ(b.at("plain").bytes, 16U + 128);  // max(128, 8 + 40)
  EXPECT_FALSE(b.at("plain").assumptions.contains("the unwinder uses <= 2048"));

  // By linker name too; a size or a name that is no name is refused.
  pork::StackSummary linked;
  ASSERT_FALSE(pork::addStackSummary(linked, "inserted 0\nunwind 200\nstack other 40\nthrows other\n", "stack.txt"));
  EXPECT_EQ(pork::stackBounds(g, frames, {}, linked, {}, {"plain"}, "DIR").at("plain").bytes, 16U + 8 + 40 + 200);
  EXPECT_TRUE(pork::addStackSummary(linked, "unwind\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(linked, "unwind -1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(linked, "unwind 8 9\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(linked, "throws\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(linked, "throws f(int)\n", "stack.txt"));
  EXPECT_FALSE(pork::addStackSummary(linked, "throws operator new\n", "stack.txt"));
  // A `throws` line naming nothing called is unused, like a stack line.
  pork::StackSummary unused;
  ASSERT_FALSE(pork::addStackSummary(unused, "throws nobody\n", "mine.txt"));
  EXPECT_EQ(pork::unusedStackSummaryLines(g, unused, "mine.txt").size(), 1U);
}

// SLV-251: `-rtldmalloc` (after the other suffixes) names the assumption
// that glibc's __rtld_malloc slot holds one of the values rtld stores.
TEST(StackUsage, RtldMallocLines) {
  pork::StackGraph g;
  g["top"] = body("top", "_Z3topv", {to("tls", 1)});
  g["tls"] = pork::StackNode{"__tls_get_addr", {"__tls_get_addr"}, false, {}};
  StackFrames frames;
  ASSERT_FALSE(addStackUsage(frames, "a.cpp:1:_Z3topv\t16\tstatic\n", "a.su"));
  pork::StackSummary summary;
  ASSERT_FALSE(pork::addStackSummary(summary,
                                     "inserted-nonfatal-rtldmalloc 0\n"
                                     "stack-nonfatal-rtldmalloc __tls_get_addr 300\n",
                                     "stack.txt"));
  EXPECT_TRUE(summary.insertedRtldMalloc);
  auto b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  // 16 + max(128, 8 + 0, 8 + 300).
  EXPECT_EQ(b.at("top").bytes, 324U);
  EXPECT_TRUE(b.at("top").assumptions.contains(std::string(pork::kRtldMalloc)));
  EXPECT_TRUE(b.at("top").assumptions.contains(std::string(pork::kFatalPathNotTaken)));
  EXPECT_EQ(pork::assumptionKind(pork::kRtldMalloc), pork::AssumptionKind::trusted);
  EXPECT_EQ(pork::assumptionKind("the unwinder uses <= 2048"), pork::AssumptionKind::trusted);
  // A later plain line drops it; the suffix comes after -depth only.
  ASSERT_FALSE(pork::addStackSummary(summary, "stack __tls_get_addr 300\ninserted 0\n", "stack.txt"));
  EXPECT_FALSE(summary.insertedRtldMalloc);
  b = pork::stackBounds(g, frames, {}, summary, {}, {"top"}, "DIR");
  EXPECT_FALSE(b.at("top").assumptions.contains(std::string(pork::kRtldMalloc)));
  EXPECT_FALSE(pork::addStackSummary(summary, "stack-depth-rtldmalloc x 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "stack-rtldmalloc-depth x 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(summary, "stack-rtldmallocx x 1\n", "stack.txt"));

  // -rtldmutex, after -rtldmalloc: rtld's mutex hooks.
  pork::StackSummary mutex;
  ASSERT_FALSE(pork::addStackSummary(mutex,
                                     "inserted-rtldmutex 0\n"
                                     "stack-nonfatal-depth-rtldmalloc-rtldmutex __tls_get_addr 500\n"
                                     "depth libc.so.6+0xa7b20 1\n",
                                     "stack.txt"));
  EXPECT_TRUE(mutex.insertedRtldMutex);
  EXPECT_TRUE(mutex.rtldMutex.contains("__tls_get_addr"));
  b = pork::stackBounds(g, frames, {}, mutex, {}, {"top"}, "DIR");
  // 16 + max(128, 8 + 0, 8 + 500).
  EXPECT_EQ(b.at("top").bytes, 524U);
  EXPECT_TRUE(b.at("top").assumptions.contains(std::string(pork::kRtldMutex)));
  EXPECT_TRUE(b.at("top").assumptions.contains(std::string(pork::kRtldMalloc)));
  EXPECT_EQ(pork::assumptionKind(pork::kRtldMutex), pork::AssumptionKind::trusted);
  ASSERT_FALSE(pork::addStackSummary(mutex, "stack __tls_get_addr 500\ninserted 0\n", "stack.txt"));
  EXPECT_FALSE(mutex.insertedRtldMutex);
  EXPECT_FALSE(mutex.rtldMutex.contains("__tls_get_addr"));
  EXPECT_TRUE(pork::addStackSummary(mutex, "stack-rtldmutex-rtldmalloc x 1\n", "stack.txt"));
  EXPECT_TRUE(pork::addStackSummary(mutex, "inserted-rtldmutexx 1\n", "stack.txt"));
}
