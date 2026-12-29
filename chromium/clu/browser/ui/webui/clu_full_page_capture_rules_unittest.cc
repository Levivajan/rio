// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_full_page_capture_rules.h"

#include "base/test/values_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

std::optional<gfx::Size> SizeOf(std::string_view result, float scale) {
  const std::optional<FullPageClip> clip =
      FullPageCaptureClip(base::test::ParseJsonDict(result), scale);
  return clip ? std::optional<gfx::Size>(clip->size) : std::nullopt;
}

double ScaleOf(std::string_view result, float scale) {
  return FullPageCaptureClip(base::test::ParseJsonDict(result), scale)->scale;
}

TEST(CluFullPageCaptureRulesTest, TakesTheWholePage) {
  EXPECT_EQ(SizeOf(R"({"contentSize": {"x": 0, "y": 0, "width": 2401, "height": 10000}})", 2),
            gfx::Size(1201, 5000));
}

// A page at 150% on a 2x display: 800 CSS pixels wide, 1200 points on the display.
TEST(CluFullPageCaptureRulesTest, AZoomedPageKeepsItsRightAndBottom) {
  EXPECT_EQ(SizeOf(R"({"contentSize": {"width": 2400, "height": 6000},
                       "cssContentSize": {"width": 800, "height": 2000}})", 2),
            gfx::Size(1200, 3000));
}

TEST(CluFullPageCaptureRulesTest, StopsAtWhatTheGpuDrawsInOnePiece) {
  EXPECT_EQ(SizeOf(R"({"contentSize": {"width": 2400, "height": 90000}})", 2),
            gfx::Size(1200, 16384));
  EXPECT_EQ(SizeOf(R"({"contentSize": {"width": 1200, "height": 90000}})", 1),
            gfx::Size(1200, 16384));
}

// 12000 points on a 2x display: past the limit at 24000 pixels, whole at 12000.
TEST(CluFullPageCaptureRulesTest, ALongPageIsDrawnAtOnePixelPerPoint) {
  constexpr std::string_view kLong =
      R"({"contentSize": {"width": 2400, "height": 24000}})";
  EXPECT_EQ(SizeOf(kLong, 2), gfx::Size(1200, 12000));
  EXPECT_EQ(ScaleOf(kLong, 2), 0.5);
  EXPECT_EQ(ScaleOf(R"({"contentSize": {"width": 2400, "height": 10000}})", 2), 1);
  EXPECT_EQ(ScaleOf(R"({"contentSize": {"width": 1200, "height": 90000}})", 1), 1);
}

TEST(CluFullPageCaptureRulesTest, NoSizeNoCapture) {
  EXPECT_FALSE(SizeOf("{}", 2));
  EXPECT_FALSE(SizeOf(R"({"contentSize": {"width": 0, "height": 10}})", 2));
  EXPECT_FALSE(SizeOf(R"({"contentSize": {"width": "wide", "height": 10}})", 2));
}

TEST(CluFullPageCaptureRulesTest, AsksForTheWholePageAsPng) {
  EXPECT_THAT(CaptureMessage(2, {.size = gfx::Size(1200, 5000)}), base::test::IsJson(R"({
    "id": 2, "method": "Page.captureScreenshot",
    "params": {"format": "png", "captureBeyondViewport": true,
      "clip": {"x": 0, "y": 0, "width": 1200, "height": 5000, "scale": 1.0}}})"));
}

TEST(CluFullPageCaptureRulesTest, ReadsOnlyItsOwnAnswer) {
  bool ours = true;
  EXPECT_FALSE(CaptureAnswer(R"({"method": "Page.frameResized"})", 1, &ours));
  EXPECT_FALSE(ours);
  EXPECT_FALSE(CaptureAnswer("junk", 1, &ours));
  EXPECT_FALSE(ours);
  EXPECT_FALSE(CaptureAnswer(R"({"id": 1, "error": {"message": "no"}})", 1, &ours));
  EXPECT_TRUE(ours);
  std::optional<base::DictValue> result =
      CaptureAnswer(R"({"id": 1, "result": {"data": "AA=="}})", 1, &ours);
  EXPECT_TRUE(ours);
  ASSERT_TRUE(result);
  EXPECT_EQ(*result->FindString("data"), "AA==");
}

}  // namespace
}  // namespace clu
