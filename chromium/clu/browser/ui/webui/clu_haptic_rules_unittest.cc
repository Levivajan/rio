// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_haptic_rules.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

TEST(CluHapticRulesTest, ADragTicksOnlyWithTheSwitchOn) {
  const base::TimeTicks now = base::TimeTicks() + base::Seconds(10);
  EXPECT_TRUE(DragHapticAllowed(true, now, base::TimeTicks()));
  EXPECT_FALSE(DragHapticAllowed(false, now, base::TimeTicks()));
  EXPECT_FALSE(DragHapticAllowed(false, now, now - base::Seconds(1)));
}

TEST(CluHapticRulesTest, ADragTicksAtMostOnceAFrame) {
  const base::TimeTicks last = base::TimeTicks() + base::Seconds(10);
  // The renderer's 16 ms ticks may arrive closer together than they were sent.
  EXPECT_TRUE(DragHapticAllowed(true, last + base::Milliseconds(10), last));
  EXPECT_FALSE(DragHapticAllowed(true, last, last));
  EXPECT_FALSE(DragHapticAllowed(true, last + kDragHapticMinGap - base::Milliseconds(1), last));
  EXPECT_TRUE(DragHapticAllowed(true, last + kDragHapticMinGap, last));
  EXPECT_TRUE(DragHapticAllowed(true, last + base::Seconds(1), last));
}

}  // namespace
}  // namespace clu
