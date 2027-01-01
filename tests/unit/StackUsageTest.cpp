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

  for (const char* bad : {"a.cpp:1:_Z1av 8 static", "a.cpp:1:_Z1av\t8\tstatic\textra", "a.cpp:_Z1av\t8\tstatic",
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
