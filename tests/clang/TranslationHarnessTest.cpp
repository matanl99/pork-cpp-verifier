#include "TranslationHarness.hpp"

#include <gtest/gtest.h>

namespace pork::ctranslate {

TEST(TranslationHarness, SeparateObjectAndArgument) {
  TranslationHarness frame;
  auto& receiver = frame.receiver();
  receiver.byAddress();
  receiver.setup = receiver.slot + ".self = 1;\n";
  for (unsigned i = 0; i < 10; ++i) frame.parameter(i);
  auto& last = frame.parameter(10);
  auto obj = last.backingObject();
  last.setup = last.slot + " = &" + obj + ";\n";
  frame.finish();
  EXPECT_EQ(frame.setupA, "self.self = 1;\npork_a10 = &pork_a10__obj;\n");
  EXPECT_EQ(frame.setupB, "pork_bself.self = 1;\npork_b10 = &pork_b10__obj;\n");
  EXPECT_EQ(frame.source(10).b.object, "pork_b10__obj");
  EXPECT_TRUE(frame.argsB.starts_with("&pork_bself, pork_b0, "));
  EXPECT_TRUE(frame.argsB.ends_with(", pork_b10"));
}

TEST(TranslationHarness, ThirdComparatorInputReusesOnlyFirstSetup) {
  TranslationHarness frame;
  auto& first = frame.parameter(0);
  first.setup = "int " + first.slot + " = nondet();\n";
  first.byAddress();
  frame.parameter(1);
  frame.finish();
  EXPECT_EQ(frame.source(0).render(TranslationHarness::name(2)), "int pork_a2 = nondet();\n");
  EXPECT_EQ(frame.argsA, "&pork_a0, pork_a1");
  EXPECT_EQ(frame.argsB, "&pork_b0, pork_b1");
}

}  // namespace pork::ctranslate
