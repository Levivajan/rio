// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_framed_picture.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

SkBitmap Page(int width, int height, SkColor color) {
  SkBitmap page;
  page.allocN32Pixels(width, height);
  page.eraseColor(color);
  return page;
}

SkBitmap Frame(const SkBitmap& page,
               std::optional<SkColor> site,
               const PictureLook& look = {},
               const SkBitmap& wallpaper = SkBitmap(),
               const SkBitmap& mark = SkBitmap()) {
  PictureParts parts;
  parts.page = page;
  parts.site = site;
  parts.wallpaper = wallpaper;
  parts.mark = mark;
  return FramePicture(parts, look);
}

TEST(CluFramedPictureTest, TheFrameScalesWithThePage) {
  const PictureFrame small = PictureFrameFor(gfx::Size(1000, 600));
  EXPECT_EQ(small.canvas, gfx::Size(1180, 780));
  EXPECT_EQ(small.page, gfx::Rect(90, 90, 1000, 600));
  const PictureFrame large = PictureFrameFor(gfx::Size(3000, 1800));
  EXPECT_EQ(large.canvas, gfx::Size(3540, 2340));
  EXPECT_EQ(large.radius, 3 * small.radius);
}

TEST(CluFramedPictureTest, ThePageSitsOnItsSitesColor) {
  const SkBitmap framed =
      Frame(Page(1000, 600, SK_ColorWHITE), SkColorSetRGB(200, 30, 30));
  ASSERT_EQ(framed.width(), 1180);
  ASSERT_EQ(framed.height(), 780);
  // The page itself is untouched, up to its round corners.
  EXPECT_EQ(framed.getColor(590, 390), SK_ColorWHITE);
  EXPECT_EQ(framed.getColor(590, 90), SK_ColorWHITE);
  EXPECT_NE(framed.getColor(90, 90), SK_ColorWHITE);
  // The gradient ends in the site's hue.
  const SkColor corner = framed.getColor(1179, 779);
  EXPECT_GT(SkColorGetR(corner), 200u);
  EXPECT_LT(SkColorGetG(corner), 60u);
  EXPECT_NE(framed.getColor(0, 0), corner);
}

TEST(CluFramedPictureTest, AColorWithNoHueGivesRiosOwn) {
  EXPECT_EQ(PictureGradient(SK_ColorWHITE), PictureGradient(std::nullopt));
  EXPECT_EQ(PictureGradient(SK_ColorBLACK), PictureGradient(std::nullopt));
  EXPECT_NE(PictureGradient(SK_ColorRED), PictureGradient(std::nullopt));
}

TEST(CluFramedPictureTest, APickedColorAndAWallpaperTakeTheSitesPlace) {
  const SkBitmap page = Page(1000, 600, SK_ColorWHITE);
  const SkBitmap green =
      Frame(page, SK_ColorRED,
            {.background = PictureLook::Background::kColor, .hue = 120});
  EXPECT_GT(SkColorGetG(green.getColor(1179, 779)),
            SkColorGetR(green.getColor(1179, 779)));

  const PictureLook wallpaper = {
      .background = PictureLook::Background::kWallpaper};
  const SkBitmap desktop =
      Frame(page, SK_ColorRED, wallpaper, Page(320, 100, SK_ColorBLUE));
  EXPECT_EQ(desktop.getColor(2, 2), SK_ColorBLUE);
  EXPECT_EQ(desktop.getColor(1177, 777), SK_ColorBLUE);
  EXPECT_EQ(desktop.getColor(590, 390), SK_ColorWHITE);
  // A wallpaper that cannot be read leaves the site's color.
  EXPECT_EQ(Frame(page, SK_ColorRED, wallpaper).getColor(2, 2),
            Frame(page, SK_ColorRED).getColor(2, 2));
}

TEST(CluFramedPictureTest, TheMarkSitsUnderThePage) {
  const SkBitmap framed = Frame(Page(1000, 600, SK_ColorWHITE), SK_ColorRED, {},
                                SkBitmap(), Page(200, 20, SK_ColorBLACK));
  // The bottom margin runs from 690 to 780.
  EXPECT_EQ(framed.getColor(590, 735), SK_ColorBLACK);
  EXPECT_NE(framed.getColor(590, 710), SK_ColorBLACK);
  EXPECT_NE(framed.getColor(470, 735), SK_ColorBLACK);
  EXPECT_EQ(PictureMarkSize(1000), 14);
}

TEST(CluFramedPictureTest, NoPageNoPicture) {
  EXPECT_TRUE(Frame(SkBitmap(), std::nullopt).drawsNothing());
}

}  // namespace
}  // namespace clu
