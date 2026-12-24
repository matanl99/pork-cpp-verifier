#include "OwnerSlot.hpp"

#include <gtest/gtest.h>

namespace {
using pork::OwnerSlot;
using Edge = OwnerSlot::Edge;

TEST(OwnerSlot, InitializationAndOverwriteRespectLiveOwnership) {
  OwnerSlot field;
  EXPECT_TRUE(field.mayBeUninitialized());
  EXPECT_FALSE(field.valid());
  EXPECT_FALSE(field.erase());
  EXPECT_TRUE(field.canDiscard());
  ASSERT_TRUE(field.acquire());
  EXPECT_FALSE(field.canDiscard());
  EXPECT_FALSE(field.clear());
  EXPECT_FALSE(field.acquire());
  EXPECT_TRUE(field.canDereference());
  OwnerSlot missing;
  field.join(missing);
  EXPECT_FALSE(field.valid());
  EXPECT_FALSE(field.canDiscard());
}

TEST(OwnerSlot, ConditionalDestructorDischargesBothPaths) {
  auto field = OwnerSlot::entry();
  EXPECT_FALSE(field.destructorExit());
  auto full = field;
  auto vacant = field;
  ASSERT_EQ(full.refine(true), Edge::reachable);
  ASSERT_EQ(vacant.refine(false), Edge::reachable);
  EXPECT_TRUE(full.canDereference());
  EXPECT_FALSE(vacant.canDereference());
  EXPECT_EQ(vacant.refine(true), Edge::impossible);
  ASSERT_TRUE(full.erase());
  full.join(vacant);
  EXPECT_TRUE(full.destructorExit());
  EXPECT_FALSE(full.valid());
  EXPECT_TRUE(full.mayBeReleased());
  EXPECT_FALSE(full.erase());
  EXPECT_TRUE(full.clear());
  EXPECT_TRUE(full.valid());
}

TEST(OwnerSlot, ReleasedOnOnePathCannotBeHiddenByJoin) {
  auto field = OwnerSlot::entry();
  ASSERT_TRUE(field.erase());
  field.join(OwnerSlot::entry());
  EXPECT_FALSE(field.valid());
  EXPECT_EQ(field.refine(true), Edge::invalid);
  EXPECT_EQ(field.refine(false), Edge::invalid);
  EXPECT_FALSE(field.canDereference());
  EXPECT_FALSE(field.destructorExit());
  EXPECT_FALSE(field.clear());
  EXPECT_FALSE(field.acquire());
}

TEST(OwnerSlot, AllocateBeforeDeletePreservesTheExceptionalExit) {
  auto field = OwnerSlot::entry();
  OwnerSlot next;
  EXPECT_TRUE(field.valid());
  EXPECT_TRUE(next.canDiscard());
  ASSERT_TRUE(next.acquire());
  EXPECT_FALSE(field.takeFrom(next));
  ASSERT_TRUE(field.erase());
  EXPECT_FALSE(field.valid());
  EXPECT_FALSE(next.canDiscard());
  ASSERT_TRUE(field.takeFrom(next));
  EXPECT_TRUE(field.canDereference());
  EXPECT_TRUE(next.canDiscard());
}

TEST(OwnerSlot, SelfMoveAfterDeleteFailsButSelfSwapPreservesOccupancy) {
  OwnerSlot field;
  ASSERT_TRUE(field.acquire());
  EXPECT_TRUE(field.swapWith(field));
  EXPECT_TRUE(field.canDereference());
  ASSERT_TRUE(field.erase());
  EXPECT_FALSE(field.takeFrom(field));
  EXPECT_FALSE(field.swapWith(field));
  EXPECT_FALSE(field.valid());
}

TEST(OwnerSlot, TransferAndSwapTrackBothOperands) {
  OwnerSlot a, b;
  ASSERT_TRUE(a.acquire());
  ASSERT_TRUE(b.clear());
  ASSERT_TRUE(a.swapWith(b));
  EXPECT_TRUE(a.destructorExit());
  EXPECT_TRUE(b.canDereference());
  ASSERT_TRUE(a.takeFrom(b));
  EXPECT_TRUE(a.canDereference());
  EXPECT_TRUE(b.destructorExit());
  OwnerSlot result;
  ASSERT_TRUE(result.takeFrom(a));
  EXPECT_TRUE(a.destructorExit());
  EXPECT_FALSE(result.canDiscard());
  ASSERT_TRUE(result.erase());
  EXPECT_TRUE(result.canDiscard());
}

TEST(OwnerSlot, GuardedMoveChecksDistinctAndIdenticalReceivers) {
  auto assign = [](OwnerSlot& target, OwnerSlot& source) {
    if (&target == &source) return true;
    return target.erase() && target.takeFrom(source);
  };
  OwnerSlot source;
  ASSERT_TRUE(source.acquire());
  ASSERT_TRUE(assign(source, source));
  EXPECT_TRUE(source.canDereference());
  auto target = OwnerSlot::entry();
  ASSERT_TRUE(assign(target, source));
  EXPECT_TRUE(source.valid());
  EXPECT_TRUE(source.destructorExit());
  EXPECT_TRUE(target.canDereference());
  ASSERT_TRUE(assign(target, source));
  EXPECT_TRUE(target.destructorExit());
  EXPECT_TRUE(target.valid());
}
}  // namespace
