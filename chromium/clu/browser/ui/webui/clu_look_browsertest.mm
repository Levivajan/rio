// Copyright 2026 The Rio Authors. All rights reserved.

#import <AppKit/AppKit.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "clu/browser/commands/clu_command_routes.h"
#include "clu/browser/site/clu_site_key.h"
#include "clu/browser/ui/views/frame/clu_layout.h"
#include "clu/browser/ui/views/frame/clu_look.h"
#include "clu/browser/ui/views/frame/clu_look_tokens.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/base_window.h"
#include "ui/base/hit_test.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/scrollbar_size.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

// CluLook*: the look in the real browser. The native side (traffic
// lights, the page view's inset and radius, dialogs, the find bar, Chromium's colors) is read from Chromium; the
// frame and overlay WebUIs run the same probes as the WebUI harness (clu/test/data/look/measure.js), with pixels from
// a copy of their surfaces. Every reading is judged here against clu_look_tokens.h, and written with its screenshot to
// $CLU_SHOTS_DIR/chromium-m11/ for the TS comparator (scripts/chromium/look-compare.ts) to judge the same way.

// AppKit's private reveal amount, which it sets on each step of the full-screen titlebar's slide.
@interface NSTitlebarAccessoryViewController ()
- (void)setRevealAmount:(double)revealAmount;
@end

// The window radius AppKit draws the browser window's corners with (BrowserWindowFrame, patched for Rio).
@interface NSView (CluWindowCornerRadius)
- (CGFloat)_getCachedWindowCornerRadius;
@end

namespace clu {
namespace {

constexpr char kWaitForSelector[] = R"(
  new Promise(resolve => {
    const check = () => document.querySelector($1) ? resolve(true)
                                                     : setTimeout(check, 20);
    check();
  }))";

int ChannelDelta(SkColor a, SkColor b) {
  auto channel = [](unsigned v) { return static_cast<int>(v); };
  return std::max({std::abs(channel(SkColorGetR(a)) - channel(SkColorGetR(b))),
                   std::abs(channel(SkColorGetG(a)) - channel(SkColorGetG(b))),
                   std::abs(channel(SkColorGetB(a)) - channel(SkColorGetB(b)))});
}

// `over` (ARGB) composited onto the opaque `base`, as derive.ts blend() does.
SkColor Blend(uint32_t over, SkColor base) {
  const double a = SkColorGetA(over) / 255.0;
  auto mix = [a](unsigned o, unsigned b) {
    return static_cast<U8CPU>(std::lround(b * (1 - a) + o * a));
  };
  return SkColorSetRGB(mix(SkColorGetR(over), SkColorGetR(base)),
                       mix(SkColorGetG(over), SkColorGetG(base)),
                       mix(SkColorGetB(over), SkColorGetB(base)));
}

// `share` of the tint over white (the empty page, tooltips).
SkColor TintOverWhite(SkColor tint, double share) {
  return Blend(SkColorSetA(tint, static_cast<U8CPU>(std::lround(share * 255))),
               SK_ColorWHITE);
}

base::ListValue ColorList(SkColor c) {
  base::ListValue list;
  list.Append(static_cast<int>(SkColorGetR(c)));
  list.Append(static_cast<int>(SkColorGetG(c)));
  list.Append(static_cast<int>(SkColorGetB(c)));
  return list;
}

std::optional<SkColor> ColorOf(const base::Value* v) {
  if (!v || !v->is_list() || v->GetList().size() != 3) {
    return std::nullopt;
  }
  // A channel read back from JSON may be an int or a double; anything else is no color.
  std::array<U8CPU, 3> c;
  for (size_t i = 0; i < 3; ++i) {
    const base::Value& ch = v->GetList()[i];
    if (!ch.is_int() && !ch.is_double()) {
      return std::nullopt;
    }
    c[i] = static_cast<U8CPU>(std::clamp<long>(std::lround(ch.GetDouble()), 0, 255));
  }
  return SkColorSetRGB(c[0], c[1], c[2]);
}

// The mean of a 3 x 3 device-pixel patch around the DIP point, like png.ts colorAt().
std::optional<SkColor> Sample(const SkBitmap& bitmap, double scale, double x,
                              double y) {
  const int cx = static_cast<int>(std::lround(x * scale));
  const int cy = static_cast<int>(std::lround(y * scale));
  int r = 0, g = 0, b = 0, n = 0;
  for (int dy = -1; dy <= 1; ++dy) {
    for (int dx = -1; dx <= 1; ++dx) {
      const int px = cx + dx, py = cy + dy;
      if (px < 0 || py < 0 || px >= bitmap.width() || py >= bitmap.height()) {
        continue;
      }
      // The overlay's surface is see-through: its pixels show over the white page card.
      const SkColor c = Blend(bitmap.getColor(px, py), SK_ColorWHITE);
      r += SkColorGetR(c);
      g += SkColorGetG(c);
      b += SkColorGetB(c);
      ++n;
    }
  }
  if (!n) {
    return std::nullopt;
  }
  return SkColorSetRGB(r / n, g / n, b / n);
}

class CluLookBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // The targets are the light set; the Mac's own appearance must not change what the tests see.
    ThemeServiceFactory::GetForProfile(browser()->GetProfile())
        ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kLight);
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    // 127.0.0.1 is a local site, so it starts in Developer Mode, whose strip moves the card down by a band
    //. The targets are a page without it.
    const std::optional<std::string> site =
        SiteKey(embedded_test_server()->GetURL("/"));
    ASSERT_TRUE(site);
    CluWindowSite::SetDevMode(*site, false);
    // The targets are set for a 1280 x 800 window; the window-relative ones (the command bar's place) use it.
    browser()->GetWindow()->SetBounds(
        gfx::Rect(browser()->GetWindow()->GetBounds().origin(),
                  gfx::Size(1280, 800)));
    views::test::RunScheduledLayout(&browser_view());
    ASSERT_TRUE(content::WaitForLoadStop(shell().frame_contents()));
    ASSERT_TRUE(content::WaitForLoadStop(shell().overlay_contents()));
  }

  CluShell& shell() { return *CluShell::From(browser()); }
  BrowserView& browser_view() {
    return *BrowserView::GetBrowserViewForBrowser(browser());
  }
  NSWindow* ns_window() {
    return browser_view().GetWidget()->GetNativeWindow().GetNativeNSWindow();
  }
  CGFloat WindowCornerRadius() {
    NSView* frame = ns_window().contentView.superview;
    return [frame respondsToSelector:@selector(_getCachedWindowCornerRadius)]
               ? [frame _getCachedWindowCornerRadius]
               : -1;
  }

  void OpenTabs() {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL("/tabs/a.html")));
    for (const char* path : {"/tabs/b.html", "/tabs/c.html"}) {
      ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
          browser(), embedded_test_server()->GetURL(path),
          WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
    }
    browser()->GetTabStripModel()->ActivateTabAt(0);
    EXPECT_EQ(true, content::EvalJs(shell().frame_contents(),
                                    content::JsReplace(kWaitForSelector,
                                                       ".clu-tab-tree .clu-tab-row[data-active=\"false\"]")));
    views::test::RunScheduledLayout(&browser_view());
  }

  // The window buttons' frames in window points, top-left origin.
  std::vector<gfx::RectF> TrafficLights() {
    NSWindow* window = ns_window();
    const CGFloat height = NSHeight(window.frame);
    std::vector<gfx::RectF> rects;
    for (NSWindowButton kind :
         {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
      NSButton* button = [window standardWindowButton:kind];
      const NSRect r = [button convertRect:button.bounds toView:nil];
      rects.emplace_back(NSMinX(r), height - NSMaxY(r), NSWidth(r),
                         NSHeight(r));
    }
    return rects;
  }

  // Every native reading, keyed like the targets' probe ids (native|native|<name>).
  base::DictValue NativeReadings() {
    views::test::RunScheduledLayout(&browser_view());
    std::map<std::string, double> v;
    const std::vector<gfx::RectF> lights = TrafficLights();
    v["traffic-light-0-cx"] = lights[0].CenterPoint().x();
    v["traffic-light-0-cy"] = lights[0].CenterPoint().y();
    v["traffic-light-pitch"] =
        lights[1].CenterPoint().x() - lights[0].CenterPoint().x();
    v["traffic-light-diameter"] = lights[0].width();

    const gfx::Rect contents = browser_view().multi_contents_view()->bounds();
    v["page-view-top"] = contents.y();
    v["page-view-right"] = browser_view().width() - contents.right();
    v["page-view-bottom"] = browser_view().height() - contents.bottom();
    v["page-view-radius"] =
        browser_view().multi_contents_view()->GetBackgroundRadii().lower_right();

    v["dialog-top"] = browser_view()
                          .GetWebContentsModalDialogHost()
                          ->GetDialogPosition(gfx::Size(300, 200))
                          .y();
    const gfx::Rect find = browser_view().GetFindBarBoundingBox();
    v["find-bar-top"] = find.y();
    v["find-bar-right"] =
        browser_view().width() - find.right() - gfx::scrollbar_size();

    base::DictValue readings;
    for (const auto& [name, value] : v) {
      readings.Set(base::StrCat({"native|native|", name}), value);
    }
    const SkColor popover = browser_view().GetColorProvider()->GetColor(
        ui::kColorBubbleBackground);
    readings.Set("native|native|color-popover", ColorList(popover));
    return readings;
  }

  // Runs measure.js with `state`'s probes in the frame and overlay WebUIs and resolves pixel probes from copies of
  // their surfaces. Returns the readings; `shots` gets each document's bitmap.
  base::DictValue MeasureWebUIs(const std::string& state,
                                std::map<std::string, SkBitmap>* shots) {
    base::ScopedAllowBlockingForTesting allow;
    std::string script;
    EXPECT_TRUE(base::ReadFileToString(
        base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
            .AppendASCII("clu/test/data/look/measure.js"),
        &script));
    std::optional<base::Value> probes =
        base::JSONReader::Read(look::kProbesJson, base::JSON_PARSE_RFC);
    CHECK(probes && probes->is_dict());
    const base::DictValue* by_doc = probes->GetDict().FindDict(state);
    CHECK(by_doc) << "no probes for " << state;
    base::DictValue readings;
    for (const char* doc : {"frame", "overlay"}) {
      const base::ListValue* list = by_doc->FindList(doc);
      if (!list || list->empty()) {
        continue;
      }
      content::WebContents* contents = std::string(doc) == "frame"
                                           ? shell().frame_contents()
                                           : shell().overlay_contents();
      std::optional<std::string> json = base::WriteJson(*list);
      const content::EvalJsResult result = content::EvalJs(
          contents, base::StrCat({script, "\n;globalThis.cluLookMeasure(",
                                  *json, ")"}));
      EXPECT_TRUE(result.is_ok()) << result.ExtractError();
      const SkBitmap bitmap = Copy(contents);
      (*shots)[doc] = bitmap;
      const double scale =
          bitmap.width() /
          std::max(1.0, static_cast<double>(contents->GetContainerBounds().width()));
      const base::DictValue& measured = result.ExtractDict();
      for (const auto [id, value] : measured) {
        if (value.is_dict()) {
          const base::ListValue* at = value.GetDict().FindList("at");
          std::optional<SkColor> c =
              at && at->size() == 2
                  ? Sample(bitmap, scale, (*at)[0].GetDouble(),
                           (*at)[1].GetDouble())
                  : std::nullopt;
          readings.Set(id, c ? base::Value(ColorList(*c)) : base::Value());
        } else {
          readings.Set(id, value.Clone());
        }
      }
    }
    return readings;
  }

  SkBitmap Copy(content::WebContents* contents) {
    SkBitmap bitmap;
    base::RunLoop loop;
    contents->GetRenderWidgetHostView()->CopyFromSurface(
        gfx::Rect(), gfx::Size(), base::TimeDelta(),
        base::BindLambdaForTesting(
            [&](const content::CopyFromSurfaceResult& result) {
              if (result.has_value()) {
                bitmap = result->bitmap;
              }
              loop.Quit();
            }));
    loop.Run();
    return bitmap;
  }

  // The context the expected colors come from: the tint above the top row and the command bar panel.
  base::DictValue Context(const std::map<std::string, SkBitmap>& shots) {
    const int sidebar = shell().layout().effective_width;
    SkColor tint = SK_ColorWHITE;
    if (auto it = shots.find("frame"); it != shots.end() && !it->second.drawsNothing()) {
      const double scale = it->second.width() /
                           std::max(1.0, static_cast<double>(shell().frame_view()->width()));
      tint = Sample(it->second, scale, sidebar / 2.0, 3).value_or(SK_ColorWHITE);
    }
    base::DictValue ctx;
    ctx.Set("tint", ColorList(tint));
    ctx.Set("panel", ColorList(look::kLight.cmd_bg));
    ctx.Set("sidebarWidth", sidebar);
    ctx.Set("windowHeight", browser_view().height());
    return ctx;
  }

  // Judges `readings` against every target of `state`, as compare.ts does. Returns the failures.
  std::vector<std::string> Judge(const std::string& state,
                                 const base::DictValue& readings,
                                 const base::DictValue& context) {
    const SkColor tint = ColorOf(context.Find("tint")).value_or(SK_ColorWHITE);
    std::vector<std::string> failures;
    for (const look::Target& t : look::kTargets) {
      // A fresh profile has one space, so the switcher's pitch has no second icon to measure; the WebUI harness
      // (three spaces) covers it.
      if (t.state != state || t.key == "spaces.switcherPitch") {
        continue;
      }
      const base::Value* reading = readings.Find(t.probe_id);
      bool pass = false;
      std::string expected;
      if (t.unit == look::TargetUnit::kColor ||
          t.unit == look::TargetUnit::kTintShare) {
        const SkColor base = t.base == look::TargetBase::kTint    ? tint
                             : t.base == look::TargetBase::kPanel ? look::kLight.cmd_bg
                                                                  : SK_ColorWHITE;
        // The command bar lets 11% through, here the page card under the 12% scrim.
        const bool panel = t.key == "command.panel";
        const SkColor want =
            t.unit == look::TargetUnit::kTintShare ? TintOverWhite(tint, t.value)
            : panel ? Blend(SkColorSetA(t.color, 227),
                            Blend(SkColorSetA(SK_ColorBLACK, 31), base))
                    : Blend(t.color, base);
        const std::optional<SkColor> got = ColorOf(reading);
        pass = got && ChannelDelta(*got, want) <= t.tolerance;
        expected = base::StringPrintf("#%06x", want & 0xFFFFFFu);
      } else {
        pass = reading && reading->is_double() &&
               std::abs(reading->GetDouble() - t.value) <= t.tolerance;
        pass |= reading && reading->is_int() &&
                std::abs(reading->GetInt() - t.value) <= t.tolerance;
        expected = base::NumberToString(t.value);
      }
      if (!pass) {
        failures.push_back(base::StrCat(
            {std::string(t.key), " [", std::string(t.probe_id), "] expected ",
             expected, " got ",
             reading ? reading->DebugString() : std::string("missing")}));
      }
    }
    return failures;
  }

  // Writes <state>.json (readings and context, the shape look.webui.ts writes) and the screenshots.
  void Write(const std::string& state, const base::DictValue& readings,
             const base::DictValue& context,
             const std::map<std::string, SkBitmap>& shots) {
    std::optional<std::string> dir =
        base::Environment::Create()->GetVar("CLU_SHOTS_DIR");
    if (!dir) {
      return;
    }
    base::ScopedAllowBlockingForTesting allow;
    const base::FilePath out =
        base::FilePath::FromUTF8Unsafe(*dir).AppendASCII("chromium-m11");
    base::CreateDirectory(out);
    base::DictValue report;
    report.Set("state", state);
    report.Set("context", context.Clone());
    report.Set("readings", readings.Clone());
    base::WriteFile(out.AppendASCII("native-" + state + ".json"),
                    base::WriteJson(report).value_or("{}"));
    for (const auto& [doc, bitmap] : shots) {
      if (std::optional<std::vector<uint8_t>> png =
              gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, false)) {
        base::WriteFile(out.AppendASCII("native-" + state + "-" + doc + ".png"),
                        *png);
      }
    }
  }

  void CheckState(const std::string& state) {
    std::map<std::string, SkBitmap> shots;
    base::DictValue readings = state == "native" ? NativeReadings()
                                                 : MeasureWebUIs(state, &shots);
    const base::DictValue context = Context(shots);
    Write(state, readings, context, shots);
    const std::vector<std::string> failures = Judge(state, readings, context);
    EXPECT_TRUE(failures.empty()) << state << ":\n"
                                  << base::JoinString(failures, "\n");
  }
};

IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookPageViewIsTheInsetRoundedCard) {
  OpenTabs();
  const gfx::Rect contents = browser_view().multi_contents_view()->bounds();
  EXPECT_EQ(contents.y(), look::kCardInset);
  EXPECT_EQ(browser_view().width() - contents.right(), look::kCardInset);
  EXPECT_EQ(browser_view().height() - contents.bottom(), look::kCardInset);
  EXPECT_EQ(contents.x(), shell().layout().effective_width);
  const gfx::RoundedCornersF radii =
      browser_view().multi_contents_view()->GetBackgroundRadii();
  EXPECT_FLOAT_EQ(radii.upper_left(), look::kCardRadius);
  EXPECT_FLOAT_EQ(radii.lower_right(), look::kCardRadius);

  // With the sidebar hidden the card keeps the inset on all four sides; focus mode squares it.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  // Hiding tweens the card over 80 ms.
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->x(), look::kCardInset);
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  shell().ToggleFocusMode();
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_FLOAT_EQ(
      browser_view().multi_contents_view()->GetBackgroundRadii().upper_left(), 0);
  shell().ToggleFocusMode();
}

// A video in full screen fills the screen edge to edge with square corners. With a camera housing, macOS 26 puts a
// full-screen window under the menu bar's band and rounds its top corners with the frame's radius,
// Rio's 16.5, and the space's tint showed in them. In full screen the window has none, for the site's own button from a
// window and from a ⌃⌘F full-screen window with the sidebar shown or hidden; leaving gives back the card and the
// window's corners exactly.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookAVideoInFullScreenHasSquareCorners) {
  if (@available(macOS 26, *)) {
  } else {
    GTEST_SKIP() << "the frame's radius is AppKit's own before macOS 26";
  }
  OpenTabs();
  content::WebContents* page = browser()->tab_strip_model()->GetActiveWebContents();
  FullscreenController* controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();
  EXPECT_FLOAT_EQ(WindowCornerRadius(), look::kWindowCornerRadius);

  const auto page_full_screen = [&](const std::string& where) {
    ASSERT_TRUE(content::ExecJs(page, "document.documentElement.requestFullscreen()"));
    ASSERT_TRUE(base::test::RunUntil([&] {
      views::test::RunScheduledLayout(&browser_view());
      return controller->IsTabFullscreen() && shell().chrome_state().fullscreen &&
             shell().chrome_state().content_fullscreen && browser()->GetWindow()->IsFullscreen();
    })) << where;
    EXPECT_FLOAT_EQ(WindowCornerRadius(), 0) << where;
    EXPECT_EQ(shell().layout().radius, 0.f) << where;
    EXPECT_EQ(browser_view().multi_contents_view()->bounds(), browser_view().GetLocalBounds()) << where;
    EXPECT_TRUE(browser_view().multi_contents_view()->GetBackgroundRadii().IsEmpty()) << where;
    ASSERT_TRUE(content::ExecJs(page, "document.exitFullscreen()"));
    ASSERT_TRUE(base::test::RunUntil([&] {
      views::test::RunScheduledLayout(&browser_view());
      return !controller->IsWindowFullscreenForTabOrPending() && !shell().chrome_state().content_fullscreen;
    })) << where;
    EXPECT_EQ(shell().layout().radius, look::kCardRadius) << where;
    EXPECT_FLOAT_EQ(browser_view().multi_contents_view()->GetBackgroundRadii().upper_left(), look::kCardRadius)
        << where;
  };

  // The site's button from a window: back in the window, its corners come back.
  page_full_screen("from a window");
  ASSERT_TRUE(base::test::RunUntil([&] { return !browser()->GetWindow()->IsFullscreen(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowCornerRadius() == look::kWindowCornerRadius; }));
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->x(), shell().layout().effective_width);

  // ⌃⌘F: the window in full screen has no corners, the card keeps its own.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FLOAT_EQ(WindowCornerRadius(), 0);
  page_full_screen("from a full-screen window");
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());
  EXPECT_EQ(browser_view().multi_contents_view()->x(), shell().layout().effective_width);
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  page_full_screen("from a full-screen window, sidebar hidden");
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->x(), look::kCardInset);
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FLOAT_EQ(WindowCornerRadius(), look::kWindowCornerRadius);
}

IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookTrafficLightsSitOnTheTopRowAndFollowTheSidebar) {
  // macOS lays the buttons out from the titlebar height Clu gives it (clu::GetTitlebarHeight).
  ASSERT_TRUE(base::test::RunUntil([&] {
    return std::abs(TrafficLights()[0].CenterPoint().y() -
                    look::kTrafficLightCenterY) <= 1;
  }));
  const std::vector<gfx::RectF> lights = TrafficLights();
  EXPECT_NEAR(lights[0].CenterPoint().x(), look::kTrafficLightFirstCenterX, 1);
  EXPECT_NEAR(lights[1].CenterPoint().x() - lights[0].CenterPoint().x(),
              look::kTrafficLightPitch, 1);
  EXPECT_NEAR(lights[2].CenterPoint().y(), look::kTrafficLightCenterY, 1);
  // The sidebar toggle's center shares the row (the frame WebUI's top row).
  EXPECT_EQ(true, content::EvalJs(shell().frame_contents(),
                                  content::JsReplace(kWaitForSelector,
                                                     "[data-shell=\"sidebar-toggle\"]")));
  const double toggle_cy =
      content::EvalJs(shell().frame_contents(),
                      "(() => { const r = document.querySelector("
                      "'[data-shell=\"sidebar-toggle\"]').getBoundingClientRect();"
                      " return r.top + r.height / 2; })()")
          .ExtractDouble();
  EXPECT_NEAR(toggle_cy, look::kTrafficLightCenterY, 1);

  // Hidden with the sidebar, back with it.
  NSButton* close = [ns_window() standardWindowButton:NSWindowCloseButton];
  shell().ToggleSidebar();
  EXPECT_TRUE(close.hidden);
  shell().ToggleSidebar();
  EXPECT_FALSE(close.hidden);
}

// In full screen macOS reveals the window buttons at the top when the pointer gets there, inside the
// window, where they sat before. The top row keeps its spacer, so the sidebar toggle (and its tooltip, which hangs
// right of the pointer) starts after the zoom button in both modes and does not move when the buttons hide.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenKeepsTheTopRowAfterTheWindowButtons) {
  EXPECT_EQ(true, content::EvalJs(shell().frame_contents(),
                                  content::JsReplace(kWaitForSelector,
                                                     "[data-shell=\"sidebar-toggle\"]")));
  static constexpr char kToggleLeft[] =
      "document.querySelector('[data-shell=\"sidebar-toggle\"]')"
      ".getBoundingClientRect().left";
  const float zoom_right = look::kTrafficLightFirstCenterX +
                           2 * look::kTrafficLightPitch +
                           look::kTrafficLightDiameter / 2;
  const double windowed =
      content::EvalJs(shell().frame_contents(), kToggleLeft).ExtractDouble();
  EXPECT_GE(windowed, zoom_right);
  EXPECT_GE(windowed, TrafficLights()[2].right());

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(shell().layout().traffic_spacer, kTrafficSpacer);
  // The published layout reaches the frame within a patch; the toggle stays where it was.
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(shell().frame_contents(),
                           "document.querySelector('[data-shell=\"traffic-spacer\"]')"
                           ".getBoundingClientRect().width")
               .ExtractDouble() > 0;
  }));
  EXPECT_DOUBLE_EQ(
      content::EvalJs(shell().frame_contents(), kToggleLeft).ExtractDouble(),
      windowed);
  // Wherever macOS holds the buttons in full screen (the title bar it reveals), they end before the toggle.
  NSWindow* window = ns_window();
  NSButton* zoom = [window standardWindowButton:NSWindowZoomButton];
  if (zoom.window) {
    const NSRect on_screen = [zoom.window
        convertRectToScreen:[zoom convertRect:zoom.bounds toView:nil]];
    EXPECT_LE(NSMaxX(on_screen) - NSMinX(window.frame), windowed);
  }

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().chrome_state().fullscreen; }));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(shell().frame_contents(), kToggleLeft)
               .ExtractDouble() == windowed;
  }));
}

// Mid-slide the bar window's top trailed the menu bar (one frame had the bar 12 pt down over a row
// that had not moved, others the window buttons up to 8 pt off the row). On every step of AppKit's slide the row now
// follows the menu bar itself, the reveal amount times the menu bar's height measured when the reveal completed, in
// and out, and the card under the buttons never rises above the row.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenRowFollowsTheMenuBarOnEveryStep) {
  auto watcher = [&]() -> NSTitlebarAccessoryViewController* {
    for (NSTitlebarAccessoryViewController* c in ns_window()
             .titlebarAccessoryViewControllers) {
      if ([NSStringFromClass([c class])
              isEqualToString:@"CluTitlebarRevealController"]) {
        return c;
      }
    }
    return nil;
  };
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  NSTitlebarAccessoryViewController* reveal = watcher();
  ASSERT_TRUE(reveal);
  [reveal setRevealAmount:1];
  NSWindow* bar = reveal.view.window;
  if (!bar || bar == ns_window()) {
    [reveal setRevealAmount:0];
    return;
  }
  const CGFloat menu_bar = std::clamp<CGFloat>(
      NSMaxY(ns_window().frame) - NSMaxY(bar.frame), 0, 200);
  EXPECT_NEAR(shell().titlebar_reveal(), menu_bar, 0.5);
  for (double amount : {0.9, 0.6, 0.25, 0.05, 0.25, 0.6, 0.9}) {
    [reveal setRevealAmount:amount];
    EXPECT_NEAR(shell().titlebar_reveal(), amount * menu_bar, 0.5)
        << "reveal " << amount;
    EXPECT_GE(shell().titlebar_cover(), shell().titlebar_reveal());
    // The docked card moves with the row on the same step.
    EXPECT_EQ(shell().layout().page_rect.y(),
              kCardInset + shell().titlebar_reveal());
  }
  [reveal setRevealAmount:1];
  EXPECT_NEAR(shell().titlebar_reveal(), menu_bar, 0.5);
  [reveal setRevealAmount:0];
  EXPECT_EQ(shell().titlebar_reveal(), 0);
  EXPECT_EQ(shell().titlebar_cover(), 0);
}

// In full screen, when the pointer at the top brings out macOS's bar (the menu bar and the titlebar with the
// window buttons), the top row moves down with it and stays usable, and goes back up as the bar hides. The window
// hears the slide through a titlebar accessory only while it is in its own full screen.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenTopRowFollowsTheRevealedTitlebar) {
  EXPECT_EQ(true, content::EvalJs(shell().frame_contents(),
                                  content::JsReplace(kWaitForSelector,
                                                     "[data-shell=\"sidebar-toggle\"]")));
  static constexpr char kToggleTop[] =
      "document.querySelector('[data-shell=\"sidebar-toggle\"]')"
      ".getBoundingClientRect().top";
  auto watcher = [&]() -> NSTitlebarAccessoryViewController* {
    for (NSTitlebarAccessoryViewController* c in ns_window()
             .titlebarAccessoryViewControllers) {
      if ([NSStringFromClass([c class])
              isEqualToString:@"CluTitlebarRevealController"]) {
        return c;
      }
    }
    return nil;
  };
  EXPECT_FALSE(watcher());

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  NSTitlebarAccessoryViewController* reveal = watcher();
  ASSERT_TRUE(reveal);
  const double rest =
      content::EvalJs(shell().frame_contents(), kToggleTop).ExtractDouble();

  // AppKit's slide: fully out, the menu bar part of the bar's window is covered; back in, nothing.
  [reveal setRevealAmount:1];
  NSWindow* bar = reveal.view.window;
  if (bar && bar != ns_window()) {
    // The bar is clear, never a white or grey band: the sidebar's tint and the page card show through it,
    // and the window buttons sit on them in the top row, which moves down by the menu bar only.
    EXPECT_FALSE(bar.opaque);
    EXPECT_EQ(bar.backgroundColor.alphaComponent, 0);
    std::vector<NSView*> views = {bar.contentView};
    while (!views.empty()) {
      NSView* view = views.back();
      views.pop_back();
      // A hidden view draws nothing of what is in it.
      if (view.hidden) {
        continue;
      }
      EXPECT_FALSE([view isKindOfClass:[NSVisualEffectView class]])
          << NSStringFromClass([view class]).UTF8String;
      for (NSView* child in view.subviews) {
        views.push_back(child);
      }
    }
    NSButton* close = [ns_window() standardWindowButton:NSWindowCloseButton];
    ASSERT_EQ(close.window, bar);
    const NSRect button =
        [bar convertRectToScreen:[close convertRect:close.bounds toView:nil]];
    // The row moves by exactly the menu bar's height on this screen, the bar window's top edge, never by more.
    const CGFloat menu_bar = NSMaxY(ns_window().frame) - NSMaxY(bar.frame);
    EXPECT_NEAR(shell().titlebar_reveal(), std::max<CGFloat>(0, menu_bar), 0.5);
    if (NSScreen* screen = ns_window().screen) {
      EXPECT_LE(shell().titlebar_reveal(),
                std::lround(NSMaxY(screen.frame) - NSMaxY(bar.frame)));
    }
    // The buttons stay in the sidebar's row, never on the card.
    EXPECT_LE(NSMaxX(button) - NSMinX(ns_window().frame),
              shell().layout().page_rect.x());
    // The frame's row, moved by the published reveal, centers its sidebar toggle on the buttons'
    // line (kTopRowCenter and the frame's --top-row-y and --top-row-h come from one look token).
    const std::string revealed = base::NumberToString(shell().titlebar_reveal());
    EXPECT_TRUE(base::test::RunUntil([&] {
      return content::EvalJs(shell().frame_contents(),
                             "document.querySelector('[data-surface=\"top-row\"]')"
                             "?.dataset.titlebarReveal ?? ''")
                 .ExtractString() == revealed;
    }));
    const double toggle_center =
        content::EvalJs(shell().frame_contents(), R"((() => {
            const r = document.querySelector('[data-shell="sidebar-toggle"]').getBoundingClientRect();
            return r.top + r.height / 2;
          })())")
            .ExtractDouble();
    EXPECT_NEAR(toggle_center, shell().titlebar_reveal() + kTopRowCenter, 1);
    // And the window buttons on the bar center on that same line, AppKit's own titlebar kept at Rio's height.
    EXPECT_NEAR(toggle_center, NSMaxY(ns_window().frame) - NSMidY(button), 1);
  }
  [reveal setRevealAmount:0];
  EXPECT_EQ(shell().titlebar_reveal(), 0);

  // The frame follows the published height: 52 pt covered moves the row 52 down, where a click reaches the toggle.
  shell().SetTitlebarReveal(52, 99);
  // Published as windows[id].shell.titlebarReveal, which the row reads.
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(shell().frame_contents(),
                           "document.querySelector('[data-surface=\"top-row\"]')"
                           "?.dataset.titlebarReveal ?? ''")
               .ExtractString() == "52";
  }));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return std::abs(content::EvalJs(shell().frame_contents(), kToggleTop)
                        .ExtractDouble() -
                    (rest + 52)) < 0.5;
  }));
  EXPECT_EQ(true, content::EvalJs(shell().frame_contents(), R"((() => {
      const r = document.querySelector('[data-shell="sidebar-toggle"]').getBoundingClientRect();
      const at = document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2);
      return !!at && !!at.closest('[data-shell="sidebar-toggle"]');
    })())"));
  // 1142: the whole column moves with the row, so the row never draws over the address pill or the favorites, and
  // the pill stays on top where it is.
  EXPECT_EQ(true, content::EvalJs(shell().frame_contents(), R"((() => {
      const box = (s) => document.querySelector(s)?.getBoundingClientRect();
      const row = box('[data-surface="top-row"]');
      const pill = box('[data-shell="url-pill"]');
      const tiles = box('.clu-favorites') ?? box('.clu-space-panel');
      if (!row || !pill) return false;
      const at = document.elementFromPoint(pill.left + pill.width / 2, pill.top + pill.height / 2);
      return row.bottom <= pill.top + 0.5 && (!tiles || pill.bottom <= tiles.top + 0.5) &&
          !!at && !!at.closest('[data-shell="url-pill"]');
    })())"));
  shell().SetTitlebarReveal(0, 0);
  EXPECT_TRUE(base::test::RunUntil([&] {
    return std::abs(content::EvalJs(shell().frame_contents(), kToggleTop)
                        .ExtractDouble() -
                    rest) < 0.5;
  }));

  // Out of full screen the accessory goes and nothing moves the row.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_FALSE(watcher());
  shell().SetTitlebarReveal(30, 77);
  EXPECT_EQ(shell().titlebar_reveal(), 0);
  EXPECT_EQ(shell().titlebar_cover(), 0);
}

// A 30 pt menu bar must not move the docked sidebar and card by less (a row centered on the buttons moves only 23
// pt), nor a hidden or floating sidebar's card by 124 pt (the bar window's bottom, 104 pt below the menu bar).
// Through AppKit's own slide, the row and the docked card, with or without toolbar mode's band, move by exactly the
// menu bar's height on this screen, read from the bar window's top edge, and a hidden sidebar's card clears the menu
// bar and the buttons' row only, never the whole bar window.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenMovesByExactlyTheMenuBarHeight) {
  OpenTabs();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  NSTitlebarAccessoryViewController* reveal = nil;
  for (NSTitlebarAccessoryViewController* c in ns_window()
           .titlebarAccessoryViewControllers) {
    if ([NSStringFromClass([c class])
            isEqualToString:@"CluTitlebarRevealController"]) {
      reveal = c;
    }
  }
  ASSERT_TRUE(reveal);
  [reveal setRevealAmount:1];
  NSWindow* bar = reveal.view.window;
  if (bar && bar != ns_window()) {
    const int menu_bar = static_cast<int>(std::lround(std::max<CGFloat>(
        0, NSMaxY(ns_window().frame) - NSMaxY(bar.frame))));
    EXPECT_EQ(shell().titlebar_reveal(), menu_bar);
    views::test::RunScheduledLayout(&browser_view());
    // Docked: the card moves by the menu bar exactly, and so does toolbar mode's band and card.
    EXPECT_EQ(shell().layout().page_rect.y(), kCardInset + menu_bar);
    EXPECT_EQ(browser_view().multi_contents_view()->y(), kCardInset + menu_bar);
    shell().SetToolbar(true);
    views::test::RunScheduledLayout(&browser_view());
    EXPECT_EQ(shell().layout().page_rect.y(),
              kCardInset + kToolbarHeight + menu_bar);
    shell().SetToolbar(false);

    // Hidden (and floating over it): the card clears the buttons, and never reaches the bar window's bottom when
    // that window is taller than the buttons' row.
    ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
    ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
    views::test::RunScheduledLayout(&browser_view());
    NSButton* close = [ns_window() standardWindowButton:NSWindowCloseButton];
    if (close.window == bar) {
      const NSRect button =
          [bar convertRectToScreen:[close convertRect:close.bounds toView:nil]];
      const CGFloat button_bottom = NSMaxY(ns_window().frame) - NSMinY(button);
      EXPECT_LE(button_bottom, shell().layout().page_rect.y());
      EXPECT_LE(shell().titlebar_cover(),
                std::lround(NSMaxY(ns_window().frame) - NSMinY(bar.frame)));
      EXPECT_LE(shell().titlebar_cover(),
                menu_bar + 2 * std::lround(button_bottom - menu_bar));
    }
  }
  [reveal setRevealAmount:0];
  EXPECT_EQ(shell().titlebar_reveal(), 0);
  EXPECT_EQ(shell().titlebar_cover(), 0);
}

// Left alone, AppKit's full-screen titlebar centers the window buttons 16.5 pt below the menu bar, 7 pt above the
// moved row's sidebar toggle, back and forward, and its bar window reaches 104 pt below the menu bar. Through
// AppKit's own slide, the window keeps Rio's titlebar height on the bar, so the buttons' center equals the row
// controls' center in docked and toolbar mode and over a hidden sidebar (the floating sidebar's row moves by the same
// titlebar_reveal), and the bar window adds no visible band: clear, no material, no shadow, and no card moves by its
// bottom edge.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenWindowButtonsSitOnTheRowWithNoBand) {
  OpenTabs();
  EXPECT_EQ(true, content::EvalJs(shell().frame_contents(),
                                  content::JsReplace(kWaitForSelector,
                                                     "[data-shell=\"sidebar-toggle\"]")));
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  NSTitlebarAccessoryViewController* reveal = nil;
  for (NSTitlebarAccessoryViewController* c in ns_window()
           .titlebarAccessoryViewControllers) {
    if ([NSStringFromClass([c class])
            isEqualToString:@"CluTitlebarRevealController"]) {
      reveal = c;
    }
  }
  ASSERT_TRUE(reveal);
  [reveal setRevealAmount:1];
  NSWindow* bar = reveal.view.window;
  NSButton* close = [ns_window() standardWindowButton:NSWindowCloseButton];
  if (!bar || bar == ns_window() || close.window != bar) {
    return;
  }
  auto button_center = [&] {
    const NSRect button =
        [bar convertRectToScreen:[close convertRect:close.bounds toView:nil]];
    return NSMaxY(ns_window().frame) - NSMidY(button);
  };
  const CGFloat menu_bar =
      std::max<CGFloat>(0, NSMaxY(ns_window().frame) - NSMaxY(bar.frame));
  // The titlebar on the bar keeps Rio's height: the buttons center kTrafficLightCenterY below the menu bar, as they
  // center below the window's top outside full screen, never AppKit's 16.5.
  EXPECT_NEAR(button_center() - menu_bar, look::kTrafficLightCenterY, 0.5);
  // The move stays the menu bar's height.
  EXPECT_EQ(shell().titlebar_reveal(), std::lround(menu_bar));

  auto toggle_center = [&](const std::string& revealed) {
    EXPECT_TRUE(base::test::RunUntil([&] {
      return content::EvalJs(shell().frame_contents(),
                             "document.querySelector('[data-surface=\"top-row\"]')"
                             "?.dataset.titlebarReveal ?? ''")
                 .ExtractString() == revealed;
    }));
    return content::EvalJs(shell().frame_contents(), R"((() => {
        const r = document.querySelector('[data-shell="sidebar-toggle"]').getBoundingClientRect();
        return r.top + r.height / 2;
      })())")
        .ExtractDouble();
  };
  const std::string revealed = base::NumberToString(shell().titlebar_reveal());
  // Docked: the buttons' center is the sidebar toggle's center (back and forward share the row's center).
  EXPECT_NEAR(button_center(), toggle_center(revealed), 1);
  EXPECT_NEAR(button_center(), shell().titlebar_reveal() + kTopRowCenter, 1);
  // Toolbar mode: the sidebar's row keeps the toggle, back and forward, on the buttons' line.
  shell().SetToolbar(true);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_NEAR(button_center(), toggle_center(revealed), 1);
  shell().SetToolbar(false);

  // No band: the bar window is clear, with no fill, material or shadow, whatever its height.
  EXPECT_FALSE(bar.opaque);
  EXPECT_EQ(bar.backgroundColor.alphaComponent, 0);
  EXPECT_FALSE(bar.hasShadow);
  std::vector<NSView*> views = {bar.contentView};
  while (!views.empty()) {
    NSView* view = views.back();
    views.pop_back();
    // A hidden view draws nothing of what is in it.
    if (view.hidden) {
      continue;
    }
    NSString* name = NSStringFromClass([view class]);
    EXPECT_FALSE([view isKindOfClass:[NSVisualEffectView class]] ||
                 [name containsString:@"TitlebarBackground"] ||
                 [name containsString:@"TitlebarDecoration"])
        << name.UTF8String;
    for (NSView* child in view.subviews) {
      views.push_back(child);
    }
  }
  // The docked card sits right under the menu bar's move, and a hidden sidebar's card right under Rio's row with the
  // buttons on it (twice the buttons' center below the menu bar), never at the bar window's bottom.
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(shell().layout().page_rect.y(),
            kCardInset + shell().titlebar_reveal());
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  views::test::RunScheduledLayout(&browser_view());
  const CGFloat row_bottom = 2 * button_center() - menu_bar;
  EXPECT_NEAR(shell().layout().page_rect.y(), row_bottom, 1);
  EXPECT_NEAR(row_bottom - menu_bar, 2 * look::kTrafficLightCenterY, 1);
  const CGFloat bar_bottom = NSMaxY(ns_window().frame) - NSMinY(bar.frame);
  if (bar_bottom > row_bottom + 1) {
    EXPECT_LT(shell().layout().page_rect.y(), bar_bottom);
  }
  // The buttons stay off the card.
  EXPECT_LE(button_center() + look::kTrafficLightDiameter / 2,
            shell().layout().page_rect.y());
  // The floating sidebar's row moves by the same published shift, so its toggle sits on the buttons' line too.
  EXPECT_NEAR(button_center(), shell().titlebar_reveal() + kTopRowCenter, 1);

  [reveal setRevealAmount:0];
  EXPECT_EQ(shell().titlebar_reveal(), 0);
  EXPECT_EQ(shell().titlebar_cover(), 0);
}

// In full screen with the sidebar hidden or in focus mode there is no sidebar row for the window
// buttons on the bar macOS slides down. While the bar shows, the page card moves down by exactly what the bar covers
// (the menu bar plus the buttons' row, measured live from the bar window and the buttons), never a row added on top, and moves back up when the bar goes. The docked sidebar's card moves down by the row's shift, the
// menu bar's height, with the column, so the menu bar covers none of it.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenHiddenSidebarCardClearsTheRevealedButtons) {
  OpenTabs();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  views::Widget* widget = browser_view().GetWidget();
  static constexpr char kCardTop[] =
      "document.querySelector('[data-surface=\"page-card\"]')"
      "?.getBoundingClientRect().top ?? -1";
  auto card_top_is = [&](int y) {
    return base::test::RunUntil([&] {
      return std::abs(content::EvalJs(shell().frame_contents(), kCardTop)
                          .ExtractDouble() -
                      y) < 0.5;
    });
  };

  // Sidebar shown: the sidebar's row holds the buttons, and the native page and the frame's card move down by the
  // row's 24 pt shift, below the 24 pt menu bar, and back.
  shell().SetTitlebarReveal(24, 72);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(shell().layout().page_rect.y(), kCardInset + 24);
  EXPECT_EQ(browser_view().multi_contents_view()->y(), kCardInset + 24);
  EXPECT_TRUE(card_top_is(kCardInset + 24));
  shell().SetTitlebarReveal(0, 0);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(), kCardInset);
  EXPECT_TRUE(card_top_is(kCardInset));

  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  views::test::RunScheduledLayout(&browser_view());
  ASSERT_TRUE(shell().chrome_state().sidebar_hidden);
  EXPECT_EQ(browser_view().multi_contents_view()->y(), kCardInset);
  // The buttons stay on the bar in the window's own full screen (the only close and exit buttons now).
  EXPECT_TRUE(WindowButtonsShownForTesting(widget));

  // AppKit's slide, through the titlebar accessory: the card's top is the menu bar plus the buttons' row, below the
  // close button.
  NSTitlebarAccessoryViewController* reveal = nil;
  for (NSTitlebarAccessoryViewController* c in ns_window()
           .titlebarAccessoryViewControllers) {
    if ([NSStringFromClass([c class])
            isEqualToString:@"CluTitlebarRevealController"]) {
      reveal = c;
    }
  }
  ASSERT_TRUE(reveal);
  [reveal setRevealAmount:1];
  NSWindow* bar = reveal.view.window;
  NSButton* close = [ns_window() standardWindowButton:NSWindowCloseButton];
  if (bar && bar != ns_window() && close.window == bar &&
      shell().titlebar_reveal() > 0) {
    views::test::RunScheduledLayout(&browser_view());
    const NSRect button =
        [bar convertRectToScreen:[close convertRect:close.bounds toView:nil]];
    const CGFloat button_bottom = NSMaxY(ns_window().frame) - NSMinY(button);
    // The card clears the menu bar and the buttons' row, never the whole bar window (104 pt).
    const CGFloat menu_bar = NSMaxY(ns_window().frame) - NSMaxY(bar.frame);
    const CGFloat center = NSMaxY(ns_window().frame) - NSMidY(button);
    EXPECT_NEAR(shell().titlebar_reveal(), std::max<CGFloat>(0, menu_bar), 0.5);
    EXPECT_NEAR(shell().titlebar_cover(), 2 * center - menu_bar, 0.5);
    EXPECT_LE(shell().titlebar_cover(),
              NSMaxY(ns_window().frame) - NSMinY(bar.frame));
    EXPECT_EQ(shell().layout().page_rect.y(),
              std::max(kCardInset, shell().titlebar_cover()));
    EXPECT_LE(button_bottom, browser_view().multi_contents_view()->y());
  }
  [reveal setRevealAmount:0];
  EXPECT_EQ(shell().titlebar_reveal(), 0);
  EXPECT_EQ(shell().titlebar_cover(), 0);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(), kCardInset);

  // A published bar moves the native page and the frame's card together by its edge, for a 24 pt and a 37 pt menu
  // bar, and back.
  for (const auto [row_shift, edge] : {std::pair(24, 72), std::pair(37, 85)}) {
    shell().SetTitlebarReveal(row_shift, edge);
    views::test::RunScheduledLayout(&browser_view());
    EXPECT_EQ(shell().layout().page_rect,
              gfx::Rect(kCardInset, edge,
                        browser_view().width() - 2 * kCardInset,
                        browser_view().height() - edge - kCardInset));
    EXPECT_EQ(browser_view().multi_contents_view()->y(), edge);
    EXPECT_TRUE(card_top_is(edge));
  }
  shell().SetTitlebarReveal(0, 0);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(), kCardInset);
  EXPECT_TRUE(card_top_is(kCardInset));

  // Focus mode: the page moves down by the same edge, and back.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  shell().ToggleFocusMode();
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  shell().SetTitlebarReveal(37, 85);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(), 85);
  shell().SetTitlebarReveal(0, 0);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(), 0);
  shell().ToggleFocusMode();
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().chrome_state().fullscreen; }));
}

// Toolbar mode and the Developer Mode strip with the sidebar hidden. The band moves down under the
// revealed bar with the card (the bar's 72 pt edge under a 24 pt menu bar plus kToolbarHeight), so the buttons on the
// bar sit above the band and the menu bar no longer covers the URL field. With the sidebar shown the band moves down
// by the row's shift (24 pt under a 24 pt menu bar, 37 under a 37 pt one) beside the row, the card under it.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenToolbarBandMovesUnderTheRevealedRow) {
  OpenTabs();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  shell().SetToolbar(true);
  views::test::RunScheduledLayout(&browser_view());
  auto band_top_is = [&](int y) {
    return base::test::RunUntil([&] {
      return std::abs(content::EvalJs(
                          shell().frame_contents(),
                          "document.querySelector('[data-shell=\"toolbar\"]')"
                          "?.getBoundingClientRect().top ?? -1")
                          .ExtractDouble() -
                      y) < 0.5;
    });
  };

  for (const auto [row_shift, edge] : {std::pair(24, 72), std::pair(37, 85)}) {
    shell().SetTitlebarReveal(row_shift, edge);
    views::test::RunScheduledLayout(&browser_view());
    EXPECT_EQ(shell().layout().page_rect.y(),
              kCardInset + kToolbarHeight + row_shift);
    EXPECT_EQ(browser_view().multi_contents_view()->y(),
              kCardInset + kToolbarHeight + row_shift);
    EXPECT_TRUE(band_top_is(row_shift));
  }
  // The Developer Mode strip takes the same band.
  shell().SetToolbar(false);
  shell().SetDevStrip(true);
  shell().SetTitlebarReveal(24, 72);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(shell().layout().page_rect.y(), kCardInset + kToolbarHeight + 24);
  shell().SetDevStrip(false);
  shell().SetToolbar(true);
  shell().SetTitlebarReveal(0, 0);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(shell().layout().page_rect.y(), kCardInset + kToolbarHeight);
  EXPECT_TRUE(band_top_is(0));

  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  ASSERT_TRUE(shell().chrome_state().sidebar_hidden);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(),
            kCardInset + kToolbarHeight);

  const int card_top = 72 + kToolbarHeight;
  shell().SetTitlebarReveal(24, 72);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(shell().layout().page_rect.y(), card_top);
  EXPECT_EQ(browser_view().multi_contents_view()->y(), card_top);
  EXPECT_LT(24 + kTopRowCenter, card_top - kToolbarHeight);
  EXPECT_TRUE(band_top_is(card_top - kToolbarHeight - kCardInset));

  // The Developer Mode strip takes the same band.
  shell().SetToolbar(false);
  shell().SetDevStrip(true);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(shell().layout().page_rect.y(), card_top);
  shell().SetDevStrip(false);
  shell().SetToolbar(true);

  shell().SetTitlebarReveal(0, 0);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(),
            kCardInset + kToolbarHeight);
  EXPECT_TRUE(band_top_is(0));

  shell().SetToolbar(false);
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().chrome_state().fullscreen; }));
}

// A step of the bar's slide while the sidebar hides or focus mode turns on retargets the running tween:
// its start and duration stay, it lands at the new target, and the card never jumps to it.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenBarSlideRetargetsTheSidebarTween) {
  OpenTabs();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  views::test::RunScheduledLayout(&browser_view());
  const int toggle = FindCommand("sidebar.toggle")->idc;

  for (const bool focus : {false, true}) {
    SCOPED_TRACE(focus ? "focus mode" : "sidebar hidden");
    shell().SetTitlebarReveal(24, 72);
    views::test::RunScheduledLayout(&browser_view());
    if (focus) {
      shell().ToggleFocusMode();
    } else {
      ASSERT_TRUE(chrome::ExecuteCommand(browser(), toggle));
    }
    ASSERT_TRUE(shell().sidebar_anim());
    const SidebarAnim started = *shell().sidebar_anim();
    EXPECT_EQ(started.to_rect.y(), 72);

    // The bar slides up a step: the tween keeps running toward the new target.
    shell().SetTitlebarReveal(10, 40);
    ASSERT_TRUE(shell().sidebar_anim());
    EXPECT_EQ(shell().sidebar_anim()->start_at_ms, started.start_at_ms);
    EXPECT_EQ(shell().sidebar_anim()->ms, started.ms);
    EXPECT_EQ(shell().sidebar_anim()->from_rect, started.from_rect);
    EXPECT_EQ(shell().sidebar_anim()->to_rect, shell().layout().page_rect);
    EXPECT_EQ(shell().layout().page_rect.y(), 40);

    // The bar gone: the tween lands at the inset.
    shell().SetTitlebarReveal(0, 0);
    ASSERT_TRUE(shell().sidebar_anim());
    EXPECT_EQ(shell().sidebar_anim()->start_at_ms, started.start_at_ms);
    ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
    views::test::RunScheduledLayout(&browser_view());
    EXPECT_EQ(shell().layout().page_rect.y(), focus ? 0 : kCardInset);
    EXPECT_EQ(browser_view().multi_contents_view()->y(),
              focus ? 0 : kCardInset);
    // The frame's slide, driven by the published tween, ends where the native page is.
    EXPECT_TRUE(base::test::RunUntil([&] {
      return std::abs(content::EvalJs(shell().frame_contents(),
                                      "document.querySelector('[data-surface="
                                      "\"page-card\"]')?.getBoundingClientRect()"
                                      ".top ?? -1")
                          .ExtractDouble() -
                      shell().layout().page_rect.y()) < 0.5;
    }));

    if (focus) {
      shell().ToggleFocusMode();
    } else {
      ASSERT_TRUE(chrome::ExecuteCommand(browser(), toggle));
    }
    ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  }

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().chrome_state().fullscreen; }));
}

// The bar's slide reports its edge a point at a time. The native page follows the edge point for
// point, down and back up, never jumping by a row, and the frame's card ends where the native page is.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest,
                       CluLookFullScreenRevealRowFollowsTheBarsSlide) {
  OpenTabs();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().chrome_state().fullscreen; }));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), FindCommand("sidebar.toggle")->idc));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().sidebar_anim(); }));
  views::test::RunScheduledLayout(&browser_view());

  int previous = browser_view().multi_contents_view()->y();
  EXPECT_EQ(previous, kCardInset);
  for (int edge = 1; edge <= 85; ++edge) {
    shell().SetTitlebarReveal(std::max(0, edge - 48), edge);
    views::test::RunScheduledLayout(&browser_view());
    const int y = browser_view().multi_contents_view()->y();
    EXPECT_EQ(y, std::max(kCardInset, edge)) << "edge " << edge;
    EXPECT_LE(y - previous, 1) << "edge " << edge;
    previous = y;
  }
  EXPECT_EQ(previous, 85);
  EXPECT_TRUE(base::test::RunUntil([&] {
    return std::abs(content::EvalJs(
                        shell().frame_contents(),
                        "document.querySelector('[data-surface=\"page-card\"]')"
                        "?.getBoundingClientRect().top ?? -1")
                        .ExtractDouble() -
                    previous) < 0.5;
  }));
  for (int edge = 84; edge >= 0; --edge) {
    shell().SetTitlebarReveal(std::max(0, edge - 48), edge);
    views::test::RunScheduledLayout(&browser_view());
    EXPECT_EQ(browser_view().multi_contents_view()->y(),
              std::max(kCardInset, edge))
        << "edge " << edge;
  }

  shell().SetTitlebarReveal(0, 0);
  views::test::RunScheduledLayout(&browser_view());
  EXPECT_EQ(browser_view().multi_contents_view()->y(), kCardInset);

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().chrome_state().fullscreen; }));
}

// The frame WebUI's empty space is the window's title bar (a drag moves the window, a double click zooms
// it), its controls and the page stay client. Points come from the frame's own layout, so the test follows the CSS.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookFrameDragAreasAreTheTitleBar) {
  OpenTabs();
  views::Widget* widget = browser_view().GetWidget();
  // The window's hit test at `p` in frame WebUI coordinates, as the Mac window asks it on a mouse down.
  auto hit = [&](const gfx::Point& p) {
    gfx::Point in_widget(p);
    views::View::ConvertPointToWidget(shell().frame_view(), &in_widget);
    return widget->GetNonClientComponent(in_widget);
  };
  // The center of the first match of `selector`, or of the first spot on its middle line no control covers
  // (`empty`): the gaps between the bottom bar's buttons, the top row's fill.
  auto point = [&](const std::string& selector, bool empty) -> gfx::Point {
    const content::EvalJsResult result = content::EvalJs(
        shell().frame_contents(),
        content::JsReplace(R"((() => {
          const el = document.querySelector($1);
          if (!el) return [];
          const r = el.getBoundingClientRect();
          const y = r.top + r.height / 2;
          if (!$2) return [r.left + r.width / 2, y];
          for (let x = r.left + 1; x < r.right - 1; x += 1) {
            const at = document.elementFromPoint(x, y);
            if (at && el.contains(at) && !at.closest('button, [role="button"], input, a')) return [x, y];
          }
          return [];
        })())",
                           selector, empty));
    const auto& xy = result.ExtractList();
    EXPECT_EQ(xy.size(), 2u) << selector;
    return xy.size() == 2u ? gfx::Point(std::lround(xy[0].GetDouble()),
                                        std::lround(xy[1].GetDouble()))
                           : gfx::Point();
  };

  // The regions reach the browser once the frame lays out (CluShell::DraggableRegionsChanged()).
  const gfx::Point top_fill = point(".clu-top-row-fill", false);
  ASSERT_TRUE(base::test::RunUntil([&] { return hit(top_fill) == HTCAPTION; }));

  // The sidebar's top row around its buttons.
  EXPECT_EQ(hit(point(".clu-top-row", true)), HTCAPTION);
  // The space under the tabs: below the last row of the list.
  const double list_bottom =
      content::EvalJs(shell().frame_contents(),
                      "document.querySelector('.clu-tab-list').getBoundingClientRect().bottom")
          .ExtractDouble();
  const double tree_bottom =
      content::EvalJs(shell().frame_contents(),
                      "document.querySelector('.clu-tab-tree').getBoundingClientRect().bottom")
          .ExtractDouble();
  ASSERT_GT(list_bottom - tree_bottom, 20);
  const gfx::Point under_tabs(point(".clu-tab-list", false).x(),
                              std::lround((tree_bottom + list_bottom) / 2));
  EXPECT_EQ(hit(under_tabs), HTCAPTION);
  // The bottom bar's gaps.
  EXPECT_EQ(hit(point(".clu-footer", true)), HTCAPTION);
  // The card's top edge: the gutter over the page card.
  const gfx::Rect card = shell().shown_page_rect();
  ASSERT_GT(card.y(), 2);
  EXPECT_EQ(hit(gfx::Point(card.CenterPoint().x(), card.y() / 2)), HTCAPTION);

  // The buttons, rows and the pill keep their clicks, and so does the page.
  for (const char* selector :
       {"[data-shell=\"sidebar-toggle\"]", "[data-shell=\"nav-reload\"]", "[data-shell=\"url-pill\"]",
        ".clu-tab-row", ".clu-new-tab", ".clu-footer .clu-icon-button", ".clu-space-icon"}) {
    EXPECT_EQ(hit(point(selector, false)), HTCLIENT) << selector;
  }
  EXPECT_EQ(hit(card.CenterPoint()), HTCLIENT);
  EXPECT_EQ(hit(gfx::Point(card.x() + 4, card.y() + 4)), HTCLIENT);
}

// The top-row glyphs are drawn at their measured extents (toggle 18.7 x 14.2, back and forward 14.7 x 11.6) within
// 0.5 pt. The extent is the SVG geometry's box plus its stroke, in the frame's CSS px.
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookTopRowGlyphsKeepTheirExtents) {
  const auto extent = [&](const char* selector, const char* side, double stroke) {
    return content::EvalJs(shell().frame_contents(),
                           content::JsReplace("(() => { const s = document.querySelector($1 + ' svg');"
                                              " const k = s.width.baseVal.value / s.viewBox.baseVal.width;"
                                              " return (s.getBBox()[$2] + $3) * k; })()",
                                              selector, side, stroke))
        .ExtractDouble();
  };
  struct Glyph {
    const char* selector;
    double stroke;
    double width;
    double height;
  };
  for (const Glyph& glyph : {Glyph{"[data-shell=\"sidebar-toggle\"]", 1.5, 18.7, 14.2},
                             Glyph{"[data-shell=\"nav-back\"]", 1.6, 14.7, 11.6},
                             Glyph{"[data-shell=\"nav-forward\"]", 1.6, 14.7, 11.6}}) {
    EXPECT_EQ(true, content::EvalJs(shell().frame_contents(),
                                    content::JsReplace(kWaitForSelector, glyph.selector)));
    EXPECT_NEAR(extent(glyph.selector, "width", glyph.stroke), glyph.width, 0.5) << glyph.selector;
    EXPECT_NEAR(extent(glyph.selector, "height", glyph.stroke), glyph.height, 0.5) << glyph.selector;
  }
}

IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookDialogsDropFromTheCardTop) {
  OpenTabs();
  const int card_top = shell().shown_page_rect().y();
  EXPECT_EQ(card_top, look::kCardInset);
  // Browser-modal dialogs and sheets (BrowserViewCluLayoutImpl::GetDialogTop()).
  EXPECT_EQ(browser_view()
                .GetWebContentsModalDialogHost()
                ->GetDialogPosition(gfx::Size(300, 200))
                .y(),
            card_top);
  // Tab-modal dialogs (TabModalDialogHost through clu::GetTabModalDialogTop()).
  content::WebContents* page = browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(browser_view()
                .GetWebContentsModalDialogHostFor(page)
                ->GetDialogPosition(gfx::Size(300, 200))
                .y(),
            card_top);
  // The find bar hangs from the card's top edge at its right, left of the page's scrollbar.
  const gfx::Rect find = browser_view().GetFindBarBoundingBox();
  EXPECT_EQ(find.y(), card_top);
  EXPECT_EQ(find.right(), shell().shown_page_rect().right() - gfx::scrollbar_size());
}

IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookHooksLeaveOtherWindowsAlone) {
  float height = -1;
  EXPECT_FALSE(GetTitlebarHeight(nullptr, &height));
  EXPECT_EQ(height, -1);
  int y = -1;
  EXPECT_FALSE(GetTabModalDialogTop(nullptr, &y));
  EXPECT_EQ(y, -1);
  ui::ColorProviderKey key;
  AdjustColorProviderKey(nullptr, key);
  EXPECT_FALSE(key.app_controller);
  SetWindowButtonsVisible(nullptr, false);
  // A Clu window answers twice the buttons' center.
  ASSERT_TRUE(GetTitlebarHeight(browser(), &height));
  EXPECT_FLOAT_EQ(height, look::kTrafficLightCenterY * 2);
}

IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookChromiumColorsFollowTheTokens) {
  // The window's key carries Clu's supplier, so its bubbles, dialogs and menus inherit Clu's surfaces.
  ui::ColorProviderKey key;
  AdjustColorProviderKey(browser(), key);
  EXPECT_EQ(key.app_controller, CluColorSupplier::Get());
  const ui::ColorProvider* provider = browser_view().GetColorProvider();
  ASSERT_TRUE(provider);
  const CluNativeColors light =
      NativeColorsFor(ui::ColorProviderKey::ColorMode::kLight);
  EXPECT_EQ(provider->GetColor(ui::kColorBubbleBackground), light.surface);
  EXPECT_EQ(provider->GetColor(ui::kColorDialogBackground), light.surface);
  EXPECT_EQ(provider->GetColor(ui::kColorFrameActive), light.frame);
  EXPECT_EQ(provider->GetColor(ui::kColorFocusableBorderFocused),
            light.focus_ring);
}

// The screenshot suite: every target of each state the real browser can show without a pointer (hover and press
// states run in the WebUI harness and, with real input, in clu_interactive_ui_tests).
IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookNativeMatchesTheDesign) {
  OpenTabs();
  CheckState("native");
}

IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookFrameMatchesTheDesign) {
  OpenTabs();
  CheckState("page-card");
  CheckState("rows-rest");
  CheckState("row-active");
}

IN_PROC_BROWSER_TEST_F(CluLookBrowserTest, CluLookCommandBarMatchesTheDesign) {
  OpenTabs();
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_NEW_TAB));
  EXPECT_EQ(true, content::EvalJs(shell().overlay_contents(),
                                  content::JsReplace(kWaitForSelector, ".clu-cmd")));
  CheckState("command-empty");
}

}  // namespace
}  // namespace clu
