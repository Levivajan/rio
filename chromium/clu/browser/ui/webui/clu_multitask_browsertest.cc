// Copyright 2026 The Rio Authors. All rights reserved.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/picture_in_picture/auto_picture_in_picture_tab_helper.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/find_bar/find_bar.h"
#include "chrome/browser/ui/find_bar/find_bar_controller.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_outline.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_resize_area.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view_mini_toolbar.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "clu/browser/ai/clu_shift_key.h"
#include "clu/browser/commands/clu_command_routes.h"
#include "clu/browser/commands/command_table.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/multitask/clu_auto_pip_space_filter.h"
#include "clu/browser/multitask/clu_peek_rules.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/views/frame/clu_layout.h"
#include "clu/browser/ui/views/frame/clu_pane_bar.h"
#include "clu/browser/ui/views/frame/clu_peek_view.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/webui/clu_command_bar.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/download/public/common/download_item.h"
#include "components/find_in_page/find_tab_helper.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/resolvers/permission_prompt_options.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/safe_browsing/core/browser/db/fake_database_manager.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_delegate.h"
#include "ui/compositor/paint_context.h"
#include "ui/compositor/test/draw_waiter_for_test.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_widget_host.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/media_start_stop_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "media/base/media_switches.h"
#include "media/base/picture_in_picture_events_info.h"
#include "net/base/filename_util.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/window_open_disposition.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/compositor/compositor.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/background.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

// Split view, the media card and Peek: two panes and more, on Chromium's own split tabs, auto picture-in-picture and
// media session, with real pages, the real frame and overlay WebUIs, and the handlers the bridge calls. The Mini
// window's are in clu_mini_browsertest.mm.
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

constexpr char kWaitForSelector[] = R"(
  new Promise(resolve => {
    const check = () => document.querySelector($1) ? resolve(true)
                                                     : setTimeout(check, 20);
    check();
  }))";

bool IsOk(const mojom::CallResultPtr& result) {
  return result && result->is_value_json();
}

std::string Reason(const mojom::CallResultPtr& result) {
  return result && result->is_error()
             ? result->get_error()->reason.value_or(std::string())
             : std::string();
}

// Counts the navigations a WebContents finishes while it lives.
class NavigationCounter : public content::WebContentsObserver {
 public:
  explicit NavigationCounter(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}
  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (handle->IsInPrimaryMainFrame()) {
      ++count_;
    }
  }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

class CluMultitaskBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(content::WaitForLoadStop(shell().frame_contents()));
  }

  CluShell& shell() { return *CluShell::From(browser()); }
  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluWindowMultitask& multitask() { return window().multitask(); }
  CluModelService& model() { return *window().model(); }
  TabStripModel& strip() { return *browser()->GetTabStripModel(); }
  std::string space() { return window().space_id(); }

  GURL Url(const std::string& page, const std::string& host = "127.0.0.1") {
    return embedded_test_server()->GetURL(host, base::StrCat({"/", page}));
  }

  // Chromium's auto picture-in-picture takes https and file pages only.
  GURL FileUrl(const std::string& page) {
    return net::FilePathToFileURL(
        base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
            .AppendASCII("clu/test/data")
            .AppendASCII(page));
  }

  std::string Open(const GURL& url, bool activate = true) {
    base::expected<std::string, std::string> id =
        window().CreateRow(url, std::nullopt, activate);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    if (content::WebContents* contents = Contents(id.value())) {
      EXPECT_TRUE(content::WaitForLoadStop(contents));
    }
    return id.value();
  }

  // A pinned row on `url`, shown and loaded.
  std::string OpenPinned(const GURL& url) {
    const std::string id = Open(url);
    EXPECT_TRUE(window()
                    .MoveRows({id}, DropTarget::Pinned(space(), "", 0), false)
                    .has_value());
    EXPECT_TRUE(window().ActivateRow(id));
    return id;
  }

  content::WebContents* Contents(const std::string& row_id) {
    tabs::TabInterface* tab = window().FindTab(row_id);
    return tab ? tab->GetContents() : nullptr;
  }

  const base::DictValue& WindowState() {
    state_ = window().CurrentState();
    return *state_.FindDict("windows")->FindDict(window().window_id());
  }

  void WaitForSelector(content::WebContents* contents,
                       const std::string& selector) {
    EXPECT_EQ(true, content::EvalJs(contents, content::JsReplace(
                                                  kWaitForSelector, selector)));
  }

  MultiContentsView* PaneView() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->multi_contents_view();
  }

  // The two row ids of the Chromium split `row_id`'s page is in, in pane order.
  std::vector<std::string> StripSplitOf(const std::string& row_id) {
    std::vector<std::string> ids;
    tabs::TabInterface* tab = window().FindTab(row_id);
    if (!tab || !tab->GetSplit()) {
      return ids;
    }
    for (tabs::TabInterface* member :
         strip().GetSplitData(*tab->GetSplit())->ListTabs()) {
      ids.push_back(CluTabId::Get(member->GetContents()));
    }
    return ids;
  }

  base::DictValue state_;
};

// 12.9 box 1 (two panes): drag to an edge, swap, resize and persist, keys,
// separate, junk rows ---------------------

IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitADropOnAnEdgeMakesAChromiumSplitAndOneRow) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  ASSERT_TRUE(window().ActivateRow(a));
  CluSplitHandler handler(window().GetWeakPtr());

  // The sidebar drag over the page: the preview is half of A toward the right
  // edge.
  CallFuture start;
  handler.DragState(
      mojom::SplitDragStateInput::New(mojom::SplitDragStateInputPhase::kStart,
                                      b, std::nullopt, std::nullopt),
      start.GetCallback());
  ASSERT_TRUE(IsOk(start.Get()));
  CallFuture hover;
  handler.DragState(mojom::SplitDragStateInput::New(
                        mojom::SplitDragStateInputPhase::kHover, b, a,
                        mojom::SplitDragStateInputEdge::kRight),
                    hover.GetCallback());
  ASSERT_TRUE(IsOk(hover.Get()));
  EXPECT_EQ(*WindowState().FindStringByDottedPath("splitDrop.edge"), "right");
  const gfx::Rect page = shell().shown_page_rect();
  EXPECT_EQ(WindowState().FindIntByDottedPath("splitDrop.zone.width"),
            page.width() / 2);
  WaitForSelector(shell().overlay_contents(),
                  "[data-split-drop-zone][data-edge=\"right\"]");

  CallFuture dropped;
  handler.DropTab(
      mojom::SplitDropTabInput::New(b, a, mojom::SplitDropTabInputEdge::kRight),
      dropped.GetCallback());
  ASSERT_TRUE(IsOk(dropped.Get()));
  CallFuture end;
  handler.DragState(
      mojom::SplitDragStateInput::New(mojom::SplitDragStateInputPhase::kEnd, b,
                                      std::nullopt, std::nullopt),
      end.GetCallback());
  EXPECT_TRUE(WindowState().Find("splitDrop")->is_none());

  // One model split [A, B], one Chromium split in that order, both panes on
  // screen, the dropped tab focused.
  const SplitRow* split = model().SplitOf(a);
  ASSERT_TRUE(split);
  EXPECT_EQ(split->tab_ids, (std::vector<std::string>{a, b}));
  EXPECT_EQ(StripSplitOf(a), (std::vector<std::string>{a, b}));
  EXPECT_TRUE(PaneView()->IsInSplitView());
  EXPECT_EQ(window().ActiveRowId(), b);
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::ListValue* panes =
        WindowState().FindListByDottedPath("splitView.panes");
    return panes && panes->size() == 2u;
  }));
  // The sidebar shows the split as one row with both members.
  WaitForSelector(shell().frame_contents(),
                  base::StrCat({"[data-split-id=\"", split->id,
                                "\"] [data-split-member=\"", b, "\"]"}));

  // Each pane has its own toolbar on top: its page's URL, reload only on the focused
  // pane, Chromium's mini toolbar hidden, and the page under the 32 pt bar. The top row keeps only the toggle.
  for (ContentsContainerView* container : PaneView()->contents_container_views()) {
    auto* bar = views::AsViewClass<CluPaneBar>(PaneBarOf(container));
    ASSERT_TRUE(bar);
    ASSERT_TRUE(base::test::RunUntil([&] { return bar->GetVisible(); }));
    // Shown, then laid out by the container's next layout.
    ASSERT_TRUE(base::test::RunUntil([&] {
      views::test::RunScheduledLayout(container);
      return bar->height() == CluPaneBar::kHeight;
    }));
    EXPECT_FALSE(container->mini_toolbar()->GetVisible());
    const bool focused = CluTabId::Get(container->contents_view()->web_contents()) == b;
    EXPECT_EQ(bar->active(), focused);
    EXPECT_EQ(bar->reload_visible(), focused);
    // The other pane keeps only back, forward, its address and close.
    EXPECT_EQ(bar->site_controls_visible(), focused);
    EXPECT_EQ(bar->split_menu_visible(), focused);
    // Its own page's URL without the scheme: 127.0.0.1:<port>/tabs/a.html or b.html.
    const std::u16string url = bar->url_text();
    EXPECT_TRUE(url.starts_with(u"127.0.0.1:")) << url;
    EXPECT_NE(url.find(focused ? u"/tabs/b.html" : u"/tabs/a.html"), std::u16string::npos) << url;
    EXPECT_EQ(container->contents_view()->y(), bar->bounds().bottom());
    EXPECT_EQ(bar->height(), CluPaneBar::kHeight);
    // Back centered 21 in from the pane's edge and close 21 in from its right edge, the edge being Chromium's 1 pt
    // outline at the container's bounds (both sat 4 pt inward).
    const int edge = 1;
    EXPECT_EQ(bar->x() + bar->back_bounds().CenterPoint().x() - edge, 21);
    EXPECT_EQ(container->width() - edge -
                  (bar->x() + bar->close_bounds().CenterPoint().x()),
              21);
    // The pane toolbar glyphs at their drawn sizes, give or take a pixel of
    // antialiasing: back and forward 13 x 10.5, reload 12.5 x 15, site controls 16, split 14.5, close 12, link 13.
    const std::vector<gfx::Size> glyphs = bar->glyph_sizes();
    ASSERT_EQ(glyphs.size(), 7u);
    const auto near = [](const gfx::Size& got, float width, float height) {
      return std::abs(got.width() - width) <= 1.5f && std::abs(got.height() - height) <= 1.5f;
    };
    EXPECT_TRUE(near(glyphs[0], 13, 10.5f)) << "back " << glyphs[0].ToString();
    EXPECT_TRUE(near(glyphs[1], 13, 10.5f)) << "forward " << glyphs[1].ToString();
    EXPECT_TRUE(near(glyphs[2], 12.5f, 15)) << "reload " << glyphs[2].ToString();
    EXPECT_TRUE(near(glyphs[3], 16, 16)) << "site controls " << glyphs[3].ToString();
    EXPECT_TRUE(near(glyphs[4], 14.5f, 14.5f)) << "split " << glyphs[4].ToString();
    EXPECT_TRUE(near(glyphs[5], 12, 12)) << "close " << glyphs[5].ToString();
    EXPECT_TRUE(near(glyphs[6], 13, 13)) << "link " << glyphs[6].ToString();
    // The host in the darker color, then the port and path in the lighter one.
    EXPECT_EQ(bar->host_text(), u"127.0.0.1");
  }
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(shell().frame_contents(),
                           "!!document.querySelector('[data-shell=\"nav-back\"]')")
               .ExtractBool() == false;
  }));
}

// Chromium's two-pane split gap shows the frame's neutral 2 x 24 pill at
// rest (its own layer over the split background), not Chromium's hover-only
// 4 x 24 handle; the native handle keeps its focus and keys.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest, CluSplitTwoPaneHandleShowsAtRest) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  views::View* area = nullptr;
  for (views::View* child : PaneView()->children()) {
    if (child->GetProperty(views::kElementIdentifierKey) ==
        MultiContentsResizeArea::kMultiContentsResizeAreaElementId) {
      area = child;
    }
  }
  ASSERT_TRUE(area);
  ASSERT_TRUE(base::test::RunUntil([&] { return area->GetVisible(); }));
  EXPECT_FALSE(area->IsMouseHovered());
  ASSERT_TRUE(area->layer());
  EXPECT_FALSE(area->layer()->fills_bounds_opaquely());
  EXPECT_TRUE(area->background());
  EXPECT_EQ(area->width(), 10);
  for (views::View* handle : area->children()) {
    if (handle->GetProperty(views::kElementIdentifierKey) ==
        MultiContentsResizeHandle::kMultiContentsResizeHandleElementId) {
      EXPECT_FALSE(handle->background());
      EXPECT_TRUE(handle->IsFocusable());
    }
  }
}

views::View* SplitResizeAreaOf(views::View* pane_view) {
  for (views::View* child : pane_view->children()) {
    if (child->GetProperty(views::kElementIdentifierKey) ==
        MultiContentsResizeArea::kMultiContentsResizeAreaElementId) {
      return child;
    }
  }
  return nullptr;
}

// The pill the area's background paints, read at its center.
SkColor PaintedSplitPill(views::View* area) {
  gfx::Canvas canvas(area->size(), 1.0f, /*is_opaque=*/false);
  area->background()->Paint(&canvas, area);
  const gfx::Point at = SplitHandleRect(area->size(), true).CenterPoint();
  return canvas.GetBitmap().getColor(at.x(), at.y());
}

// Counts the compositor's paints of a view's layer, passing them on to the
// view.
class LayerPaintCounter : public ui::LayerDelegate {
 public:
  explicit LayerPaintCounter(views::View* view) : view_(view) {}
  void OnPaintLayer(const ui::PaintContext& context) override {
    ++paints_;
    static_cast<ui::LayerDelegate*>(view_.get())->OnPaintLayer(context);
  }
  void OnDeviceScaleFactorChanged(float old_scale, float new_scale) override {
    static_cast<ui::LayerDelegate*>(view_.get())
        ->OnDeviceScaleFactorChanged(old_scale, new_scale);
  }
  int paints() const { return paints_; }

 private:
  raw_ptr<views::View> view_;
  int paints_ = 0;
};

// The two-pane pill takes the frame's chrome set for the space's
// tint (shell.setChrome), the same decision split.css makes for 3 and 4
// panes, so a pastel space in dark mode gets the light #a9a3a8 pill and a dark
// space in light mode the white 38% one.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitTwoPaneHandleFollowsTheFrameChrome) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  views::View* area = SplitResizeAreaOf(PaneView());
  ASSERT_TRUE(area);
  ASSERT_TRUE(base::test::RunUntil([&] { return area->GetVisible(); }));

  CluShellHandler handler(window().GetWeakPtr());
  CallFuture dark;
  handler.SetChrome(
      mojom::ShellSetChromeInput::New(mojom::ShellSetChromeInputMode::kDark),
      dark.GetCallback());
  ASSERT_TRUE(IsOk(dark.Get()));
  EXPECT_EQ(shell().split_chrome(), ui::ColorProviderKey::ColorMode::kDark);
  const SkColor on_dark = PaintedSplitPill(area);
  EXPECT_NEAR(SkColorGetA(on_dark), 0x61, 2);
  EXPECT_EQ(SkColorSetA(on_dark, 0xff), SK_ColorWHITE);

  CallFuture light;
  handler.SetChrome(
      mojom::ShellSetChromeInput::New(mojom::ShellSetChromeInputMode::kLight),
      light.GetCallback());
  ASSERT_TRUE(IsOk(light.Get()));
  EXPECT_EQ(PaintedSplitPill(area), SkColorSetRGB(0xa9, 0xa3, 0xa8));

  // A split made after the frame said keeps its chrome.
  ASSERT_TRUE(multitask().RemovePane(b, /*close=*/false).has_value());
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  area = SplitResizeAreaOf(PaneView());
  ASSERT_TRUE(area);
  ASSERT_TRUE(base::test::RunUntil([&] { return area->GetVisible(); }));
  EXPECT_EQ(PaintedSplitPill(area), SkColorSetRGB(0xa9, 0xa3, 0xa8));
}

// The area paints to its own layer, so a color mode change
// (Appearance, or Auto following macOS) has to repaint it, or it keeps the old
// pill until its size changes.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitTwoPaneHandleRepaintsOnThemeChange) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  views::View* area = SplitResizeAreaOf(PaneView());
  ASSERT_TRUE(area);
  ASSERT_TRUE(base::test::RunUntil([&] { return area->GetVisible(); }));
  ASSERT_TRUE(area->layer());
  // The split's first paint lands first, so only the theme change's counts.
  ui::DrawWaiterForTest::WaitForCompositingEnded(area->layer()->GetCompositor());
  LayerPaintCounter counter(area);
  area->layer()->set_delegate(&counter);
  area->GetWidget()->ThemeChanged();
  EXPECT_TRUE(base::test::RunUntil([&] { return counter.paints() > 0; }));
  area->layer()->set_delegate(area);
}

IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest, CluSplitPanesSwap) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  CluSplitHandler handler(window().GetWeakPtr());
  CallFuture swapped;
  handler.Swap(mojom::SplitSwapInput::New(a, b), swapped.GetCallback());
  ASSERT_TRUE(IsOk(swapped.Get()));
  EXPECT_EQ(model().SplitOf(a)->tab_ids, (std::vector<std::string>{b, a}));
  EXPECT_EQ(StripSplitOf(a), (std::vector<std::string>{b, a}));

  // Chromium's own swap (a double click on the divider) reaches the model.
  strip().ReverseTabsInSplit(*window().FindTab(a)->GetSplit());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return model().SplitOf(a)->tab_ids == std::vector<std::string>{a, b};
  }));

  // The pane's split menu swaps the panes and turns the split, and the model follows.
  auto* bar = views::AsViewClass<CluPaneBar>(
      PaneBarOf(PaneView()->contents_container_views()[0]));
  ASSERT_TRUE(bar);
  const auto pick = [&](const std::u16string& label) {
    std::unique_ptr<ui::SimpleMenuModel> menu = bar->BuildSplitMenu();
    for (size_t i = 0; i < menu->GetItemCount(); ++i) {
      if (menu->GetLabelAt(i) == label) {
        menu->ActivatedAt(i);
        return true;
      }
    }
    return false;
  };
  ASSERT_TRUE(pick(u"Swap Panes"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return model().SplitOf(a)->tab_ids == std::vector<std::string>{b, a};
  }));
  ASSERT_TRUE(pick(u"Stack Panes"));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return model().SplitOf(a)->dir == SplitDir::kCol; }));
  EXPECT_FALSE(pick(u"Stack Panes"));
  ASSERT_TRUE(pick(u"Place Side by Side"));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return model().SplitOf(a)->dir == SplitDir::kRow; }));
}

// A split inside a folder stays in that folder, and the sidebar draws its one
// row at the folder's indent, 16 per level:
// in a folder and in a nested folder, and whole under a collapsed
// folder that holds the active split.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitInsideAFolderTakesTheFolderIndent) {
  const std::string outer =
      model()
          .mutable_tree()
          .CreateFolder(space(), std::string(), "Outer", std::nullopt,
                        model().NowMs())
          .value();
  const std::string nested =
      model()
          .mutable_tree()
          .CreateFolder(space(), outer, "Nested", std::nullopt, model().NowMs())
          .value();
  model().Commit();
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  const std::string c = Open(Url("tabs/c.html"));
  const std::string d = Open(Url("tabs/a.html", "localhost"));
  ASSERT_TRUE(window()
                  .MoveRows({a, b}, DropTarget::Pinned(space(), outer, 0), false)
                  .has_value());
  ASSERT_TRUE(window()
                  .MoveRows({c, d}, DropTarget::Pinned(space(), nested, 0),
                            false)
                  .has_value());
  base::expected<std::string, std::string> in_folder =
      multitask().CreateSplit({a, b}, SplitDir::kRow, a);
  ASSERT_TRUE(in_folder.has_value());
  base::expected<std::string, std::string> in_nested =
      multitask().CreateSplit({c, d}, SplitDir::kRow, c);
  ASSERT_TRUE(in_nested.has_value());

  // The model keeps every member in its folder.
  EXPECT_EQ(model().tree().Get(a)->parent_id, outer);
  EXPECT_EQ(model().tree().Get(b)->parent_id, outer);
  EXPECT_EQ(model().tree().Get(c)->parent_id, nested);
  EXPECT_EQ(model().tree().Get(d)->parent_id, nested);

  // The split row's level and its left edge from the folder row's.
  const auto indent_of = [&](const std::string& split_id) {
    return content::EvalJs(
               shell().frame_contents(),
               content::JsReplace(
                   R"((() => {
                     const row = document.querySelector(
                         '[data-split-id="' + $1 + '"]');
                     const folder = document.querySelector(
                         '[data-folder-id="' + $2 + '"]');
                     if (!row || !folder) return 'missing';
                     return row.getAttribute('aria-level') + ' ' +
                         Math.round(row.getBoundingClientRect().left -
                                    folder.getBoundingClientRect().left) +
                         ' ' + row.querySelectorAll('[data-split-member]')
                                   .length;
                   })())",
                   split_id, outer))
        .ExtractString();
  };
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return indent_of(in_folder.value()) == "2 16 2"; }))
      << indent_of(in_folder.value());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return indent_of(in_nested.value()) == "3 32 2"; }))
      << indent_of(in_nested.value());

  // Collapsed, the nested folder still shows the active split, whole, at its
  // child indent; the collapsed outer folder shows it at its own child indent.
  ASSERT_EQ(window().ActiveRowId(), c);
  CluFoldersHandler folders(window().GetWeakPtr());
  CallFuture collapse_nested;
  folders.SetCollapsed(mojom::FoldersSetCollapsedInput::New(nested, true),
                       collapse_nested.GetCallback());
  ASSERT_TRUE(IsOk(collapse_nested.Get()));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return indent_of(in_nested.value()) == "3 32 2"; }))
      << indent_of(in_nested.value());
  CallFuture collapse_outer;
  folders.SetCollapsed(mojom::FoldersSetCollapsedInput::New(outer, true),
                       collapse_outer.GetCallback());
  ASSERT_TRUE(IsOk(collapse_outer.Get()));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return indent_of(in_nested.value()) == "2 16 2"; }))
      << indent_of(in_nested.value());
  EXPECT_EQ(indent_of(in_folder.value()), "missing");
}

// A page already in the split on screen, picked from the strip's split menu on any side, only takes
// the focus, as Add Split View does; the panes keep their order and direction.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitMenuPickInTheSplitOnlyFocusesIt) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, b).has_value());
  ASSERT_EQ(window().ActiveRowId(), b);
  ASSERT_TRUE(multitask().OpenRowInSplit(a, SplitEdge::kRight).has_value());
  EXPECT_EQ(model().SplitOf(a)->tab_ids, (std::vector<std::string>{a, b}));
  EXPECT_EQ(model().SplitOf(a)->dir, SplitDir::kRow);
  EXPECT_EQ(window().ActiveRowId(), a);
  ASSERT_TRUE(multitask().OpenRowInSplit(b, SplitEdge::kTop).has_value());
  EXPECT_EQ(model().SplitOf(a)->tab_ids, (std::vector<std::string>{a, b}));
  EXPECT_EQ(model().SplitOf(a)->dir, SplitDir::kRow);
  EXPECT_EQ(window().ActiveRowId(), b);
}

// A split holds up to 4 panes. A third and a
// fourth tab join (a drop on a pane edge, Open in Split View), each pane shows
// at an even share beside the others, a fifth is refused with the toast, and
// closing a pane keeps the rest a split.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitHoldsUpToFourPanes) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  const std::string c = Open(Url("tabs/c.html"));
  const std::string d = Open(Url("tabs/a.html?d"));
  const std::string e = Open(Url("tabs/b.html?e"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  CluSplitHandler handler(window().GetWeakPtr());

  // A tab dropped on b's right edge is the third pane, after b.
  CallFuture third;
  handler.DropTab(mojom::SplitDropTabInput::New(
                      c, b, mojom::SplitDropTabInputEdge::kRight),
                  third.GetCallback());
  ASSERT_TRUE(IsOk(third.Get()));
  EXPECT_EQ(model().SplitOf(a)->tab_ids, (std::vector<std::string>{a, b, c}));
  // Chromium's two-pane split lets go; the shell shows all three.
  EXPECT_FALSE(window().FindTab(a)->GetSplit());
  EXPECT_TRUE(shell().has_extra_panes());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return shell().SplitPaneRects().size() == 3u; }));

  // Open in Split View on a fourth tab adds a pane instead of replacing one.
  ASSERT_TRUE(multitask().OpenRowInSplit(d).has_value());
  EXPECT_EQ(model().SplitOf(a)->tab_ids,
            (std::vector<std::string>{a, b, c, d}));
  EXPECT_EQ(window().ActiveRowId(), d);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return shell().SplitPaneRects().size() == 4u; }));
  {
    const std::vector<CluShell::PaneRect> panes = shell().SplitPaneRects();
    for (size_t i = 0; i < panes.size(); ++i) {
      EXPECT_EQ(panes[i].contents, window().FindTab(
                                       model().SplitOf(a)->tab_ids[i])
                                       ->GetContents());
      EXPECT_FALSE(panes[i].rect.IsEmpty());
      if (i > 0) {
        // Side by side, left to right, even shares, none overlapping.
        EXPECT_GT(panes[i].rect.x(), panes[i - 1].rect.right());
        EXPECT_NEAR(panes[i].rect.width(), panes[0].rect.width(), 1);
        EXPECT_EQ(panes[i].rect.y(), panes[0].rect.y());
      }
    }
  }
  // The frame draws a bar above each hosted pane (back, forward, URL, close).
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::ListValue* panes =
        WindowState().FindListByDottedPath("splitView.panes");
    return panes && panes->size() == 4u &&
           panes->front().GetDict().FindIntByDottedPath("bar.height") ==
               CluShell::kPaneBarHeight;
  }));
  // That bar is the pane toolbar, as tall as the native two-pane bar.
  EXPECT_EQ(CluShell::kPaneBarHeight, CluPaneBar::kHeight);

  // A fifth is refused with the toast, nothing changes.
  CallFuture fifth;
  handler.DropTab(mojom::SplitDropTabInput::New(
                      e, a, mojom::SplitDropTabInputEdge::kLeft),
                  fifth.GetCallback());
  EXPECT_EQ(Reason(fifth.Get()), "split-full");
  EXPECT_EQ(model().SplitOf(a)->tab_ids.size(), 4u);
  EXPECT_FALSE(model().SplitOf(e));
  const base::ListValue* toasts = WindowState().FindList("toasts");
  ASSERT_FALSE(toasts->empty());
  EXPECT_EQ(*toasts->back().GetDict().FindString("text"), kSplitFullToast);

  // A divider drag resizes the panes it sits between; a double click evens
  // them out again.
  // From where the window opened, on the tests display.
  browser()->GetWindow()->SetBounds(
      gfx::Rect(browser()->GetWindow()->GetBounds().origin(),
                gfx::Size(1600, 1000)));
  const std::string split_id = model().SplitOf(a)->id;
  const std::vector<double> wider = {0.28, 0.24, 0.24, 0.24};
  ASSERT_TRUE(multitask()
                  .Resize(split_id, base::span<const int32_t>(), wider)
                  .has_value());
  EXPECT_EQ(model().SplitOf(a)->sizes, wider);
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::vector<CluShell::PaneRect> panes = shell().SplitPaneRects();
    return panes.size() == 4u &&
           panes[0].rect.width() > panes[1].rect.width() + 20;
  }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::ListValue* dividers =
        WindowState().FindListByDottedPath("splitView.dividers");
    return dividers && dividers->size() == 3u;
  }));
  ASSERT_TRUE(
      multitask().Equalize(split_id, base::span<const int32_t>()).has_value());
  EXPECT_EQ(model().SplitOf(a)->sizes, std::vector<double>(4, 0.25));

  // Focusing another pane keeps all four on screen.
  ASSERT_TRUE(multitask().FocusPaneTab(b));
  EXPECT_EQ(window().ActiveRowId(), b);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return shell().SplitPaneRects().size() == 4u; }));

  // Closing a pane keeps the other three a split.
  ASSERT_TRUE(multitask().RemovePane(c, /*close=*/true).has_value());
  ASSERT_TRUE(base::test::RunUntil([&] {
    const SplitRow* split = model().SplitOf(a);
    return split &&
           split->tab_ids == std::vector<std::string>{a, b, d} &&
           shell().SplitPaneRects().size() == 3u;
  }));

  // Separating one more leaves two panes in Chromium's own split.
  ASSERT_TRUE(multitask().RemovePane(d, /*close=*/false).has_value());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return StripSplitOf(a) == std::vector<std::string>{a, b} &&
           !shell().has_extra_panes();
  }));
  EXPECT_FALSE(model().SplitOf(d));
}

IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitShortcutsFocusPanesAndSeparate) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  ASSERT_EQ(window().ActiveRowId(), a);
  // Ctrl+Shift+] and [ step with wrap; Ctrl+Shift+1 and 2 pick a pane; 3 does
  // nothing.
  EXPECT_TRUE(window().RunCommand("split.next"));
  EXPECT_EQ(window().ActiveRowId(), b);
  EXPECT_TRUE(window().RunCommand("split.next"));
  EXPECT_EQ(window().ActiveRowId(), a);
  EXPECT_TRUE(window().RunCommand("split.focus2"));
  EXPECT_EQ(window().ActiveRowId(), b);
  EXPECT_FALSE(window().CanRunCommand("split.focus3"));
  // The panes stay one Chromium split while the focus moves.
  EXPECT_EQ(StripSplitOf(a), (std::vector<std::string>{a, b}));
  // Separate Pane: two normal rows, the other pane on
  // screen.
  EXPECT_TRUE(window().RunCommand("split.separate"));
  EXPECT_FALSE(model().SplitOf(a));
  EXPECT_FALSE(model().tree().Get(b)->split_id);
  EXPECT_TRUE(StripSplitOf(a).empty());
  EXPECT_EQ(window().ActiveRowId(), a);
  EXPECT_FALSE(window().CanRunCommand("split.separate"));
}

// Ctrl+Cmd+arrows go to the pane on that side, and Add Right Split and Add Bottom Split open the
// bar for their side, off where the split on screen lines up the other way.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitArrowsAndSidesFollowTheSplit) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  EXPECT_FALSE(window().CanRunCommand("split.focusRight"));
  EXPECT_TRUE(window().CanRunCommand("split.addRight"));
  EXPECT_TRUE(window().CanRunCommand("split.addBottom"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  ASSERT_EQ(window().ActiveRowId(), a);
  EXPECT_FALSE(window().CanRunCommand("split.focusLeft"));
  EXPECT_FALSE(window().CanRunCommand("split.focusDown"));
  EXPECT_TRUE(window().RunCommand("split.focusRight"));
  EXPECT_EQ(window().ActiveRowId(), b);
  EXPECT_FALSE(window().CanRunCommand("split.focusRight"));
  EXPECT_TRUE(window().RunCommand("split.focusLeft"));
  EXPECT_EQ(window().ActiveRowId(), a);

  EXPECT_FALSE(window().CanRunCommand("split.addBottom"));
  ASSERT_TRUE(window().RunCommand("split.addRight"));
  ASSERT_TRUE(window().command_session());
  EXPECT_EQ(window().command_session()->mode, "split-add");
  window().CloseCommandBar();
  ASSERT_TRUE(window().RunCommand("split.rotate"));
  EXPECT_FALSE(window().CanRunCommand("split.addRight"));
  EXPECT_TRUE(window().CanRunCommand("split.addBottom"));
  EXPECT_TRUE(window().RunCommand("split.focusDown"));
  EXPECT_EQ(window().ActiveRowId(), b);
}

// Ctrl+Shift+- closes the focused pane's tab, and
// Rotate Split stacks the panes and puts them side by side again.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitRotatesAndItsKeyClosesThePane) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  EXPECT_FALSE(window().CanRunCommand("split.rotate"));
  EXPECT_FALSE(window().CanRunCommand("split.closePane"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  ASSERT_TRUE(window().RunCommand("split.rotate"));
  ASSERT_TRUE(model().SplitOf(a));
  EXPECT_EQ(model().SplitOf(a)->dir, SplitDir::kCol);
  EXPECT_EQ(model().SplitOf(a)->tab_ids, (std::vector<std::string>{a, b}));
  ASSERT_TRUE(window().RunCommand("split.rotate"));
  EXPECT_EQ(model().SplitOf(a)->dir, SplitDir::kRow);

  ASSERT_EQ(window().ActiveRowId(), a);
  ASSERT_TRUE(window().RunCommand("split.closePane"));
  EXPECT_FALSE(model().SplitOf(b));
  // The row goes once its page is gone.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !model().tree().Get(a); }));
  EXPECT_EQ(window().ActiveRowId(), b);
}

// Move Tab to Space N, in switcher order.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluMoveTabToSpaceMovesTheActiveRow) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string home = window().space_id();
  EXPECT_FALSE(window().CanRunCommand("tabs.moveToSpace1"));
  EXPECT_FALSE(window().CanRunCommand("tabs.moveToSpace2"));
  const base::expected<std::string, SpacesError> two =
      space_actions::CreateSpace(&window(), std::string("Two"), std::nullopt,
                                 std::nullopt, std::nullopt);
  ASSERT_TRUE(two.has_value());
  ASSERT_TRUE(window().ShowSpace(home));
  ASSERT_TRUE(window().ActivateRow(a));
  ASSERT_TRUE(window().RunCommand("tabs.moveToSpace2"));
  ASSERT_TRUE(model().tree().Get(a));
  EXPECT_EQ(model().tree().Get(a)->space_id, two.value());
}

// View ▸ Expand Current Split gives the focused pane all the room the
// other pane's minimum leaves; again, the panes are even. Without a split on
// screen the item is disabled.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitExpandCurrentSplitTogglesTheFocusedPane) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  EXPECT_FALSE(window().CanRunCommand("split.expand"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  ASSERT_EQ(window().ActiveRowId(), a);
  EXPECT_TRUE(window().CanRunCommand("split.expand"));
  ASSERT_TRUE(window().RunCommand("split.expand"));
  const SplitRow* split = model().SplitOf(a);
  ASSERT_TRUE(split);
  const int room = shell().layout().page_rect.width();
  EXPECT_GT(split->ratio, 0.5);
  EXPECT_GE((1 - split->ratio) * room, kMinPaneWidth - 1);
  ASSERT_TRUE(window().RunCommand("split.expand"));
  EXPECT_NEAR(model().SplitOf(a)->ratio, 0.5, 1e-9);
  // The second pane focused expands the other way.
  ASSERT_TRUE(window().RunCommand("split.focus2"));
  ASSERT_TRUE(window().RunCommand("split.expand"));
  EXPECT_LT(model().SplitOf(a)->ratio, 0.5);
  ASSERT_TRUE(window().RunCommand("split.separate"));
  EXPECT_FALSE(window().CanRunCommand("split.expand"));
}

IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitClosingAPaneOrUnsplittingInChromiumEndsIt) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  const std::string c = Open(Url("tabs/c.html"));
  ASSERT_TRUE(multitask().CreateSplit({a, b}, SplitDir::kRow, a).has_value());
  // Chromium's split menu ends the split: the model follows.
  strip().RemoveSplit(*window().FindTab(a)->GetSplit());
  ASSERT_TRUE(base::test::RunUntil([&] { return !model().SplitOf(a); }));
  // A split made in Chromium (a link dropped on the page's drop target) joins
  // the model.
  const int ia = strip().GetIndexOfWebContents(Contents(a));
  const int ic = strip().GetIndexOfWebContents(Contents(c));
  strip().AddToNewSplit({std::min(ia, ic), std::max(ia, ic)},
                        split_tabs::SplitTabVisualData(),
                        split_tabs::SplitTabCreatedSource::kDragAndDropLink);
  ASSERT_TRUE(base::test::RunUntil([&] { return model().SplitOf(c); }));
  // Closing a pane's tab ends the split; the other pane stays a normal tab.
  ASSERT_TRUE(window().ActivateRow(c));
  window().CloseRowCommand(c);
  ASSERT_TRUE(base::test::RunUntil([&] { return !model().SplitOf(a); }));
  EXPECT_TRUE(model().tree().Get(a));
  EXPECT_FALSE(model().tree().Get(a)->split_id);
}

// A split shown in another window moves there whole: the window it left must
// not end it when its strip lets go of the pages.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitMovesToAnotherWindowAndStaysOneSplit) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  const std::string id =
      multitask().CreateSplit({a, b}, SplitDir::kRow, a).value_or("");
  ASSERT_FALSE(id.empty());
  BrowserWindowInterface* other = CreateBrowser(browser()->GetProfile());
  CluWindowState* second = CluWindowState::GetOrCreate(other);
  ASSERT_TRUE(second);
  ASSERT_TRUE(base::test::RunUntil([&] { return second->model(); }));
  ASSERT_EQ(second->space_id(), window().space_id());
  ASSERT_TRUE(second->ActivateRow(a));
  ASSERT_TRUE(second->FindTab(a) && second->FindTab(b));
  EXPECT_FALSE(window().FindTab(a));
  // The first window's posted strip change has run.
  content::RunAllTasksUntilIdle();
  ASSERT_TRUE(model().SplitOf(a));
  EXPECT_EQ(model().SplitOf(a)->id, id);
  EXPECT_EQ(model().tree().Get(b)->split_id, id);
  ASSERT_TRUE(second->FindTab(a)->GetSplit());
  EXPECT_EQ(second->FindTab(a)->GetSplit(), second->FindTab(b)->GetSplit());
}

// A PRE_ test and its main test run in two processes, so the rows use file:
// URLs (the server's port changes).
// A pane keeps a 220 DIP minimum, and only the
// focused pane is outlined, in the space accent.
IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitKeepsA220MinimumAndOutlinesOnlyTheFocusedPane) {
  const std::string a = Open(Url("tabs/a.html"));
  const std::string b = Open(Url("tabs/b.html"));
  const std::string id =
      multitask().CreateSplit({a, b}, SplitDir::kRow, a).value_or("");
  ASSERT_FALSE(id.empty());
  EXPECT_EQ(kMinPaneWidth, 220);
  CluSplitHandler handler(window().GetWeakPtr());
  CallFuture resized;
  handler.Resize(mojom::SplitResizeInput::New(id, std::vector<int32_t>{},
                                              std::vector<double>{0.01, 0.99}),
                 resized.GetCallback());
  ASSERT_TRUE(IsOk(resized.Get()));
  const int room = shell().layout().page_rect.width();
  ASSERT_GE(room, 2 * kMinPaneWidth);
  EXPECT_NEAR(model().FindSplit(id)->ratio * room, kMinPaneWidth, 1.0);

  const ui::ColorProvider* colors = PaneView()->GetColorProvider();
  ASSERT_TRUE(colors);
  EXPECT_EQ(colors->GetColor(ContentsContainerOutline::GetColor(
                /*is_active=*/false, /*is_highlighted=*/false)),
            SK_ColorTRANSPARENT);
  EXPECT_NE(colors->GetColor(ContentsContainerOutline::GetColor(
                /*is_active=*/true, /*is_highlighted=*/false)),
            SK_ColorTRANSPARENT);
}

IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       PRE_CluSplitTheDividerResizesAndPersists) {
  const std::string a = Open(FileUrl("tabs/a.html"));
  const std::string b = Open(FileUrl("tabs/b.html"));
  const std::string id =
      multitask().CreateSplit({a, b}, SplitDir::kRow, a).value_or("");
  ASSERT_FALSE(id.empty());
  // split.resize from the bar: the share reaches Chromium's split.
  CluSplitHandler handler(window().GetWeakPtr());
  CallFuture resized;
  handler.Resize(mojom::SplitResizeInput::New(id, std::vector<int32_t>{},
                                              std::vector<double>{0.4, 0.6}),
                 resized.GetCallback());
  ASSERT_TRUE(IsOk(resized.Get()));
  split_tabs::SplitTabData* data =
      strip().GetSplitData(*window().FindTab(a)->GetSplit());
  EXPECT_NEAR(data->visual_data()->split_ratio(), 0.4, 1e-9);
  // Sizes that do not sum to 1 are refused.
  CallFuture junk;
  handler.Resize(mojom::SplitResizeInput::New(id, std::vector<int32_t>{},
                                              std::vector<double>{0.6, 0.6}),
                 junk.GetCallback());
  EXPECT_EQ(junk.Get()->get_error()->code, mojom::ErrorCode::kBadPayload);
  // Chromium's divider drag (MultiContentsViewDelegateImpl::ResizeWebContents)
  // sends each step as intermediate, and the release repeats the last ratio
  // with done, which UpdateSplitRatio drops as no change. So every step is
  // stored; the write to clu.db waits for the drag to rest.
  const split_tabs::SplitTabId chromium = *window().FindTab(a)->GetSplit();
  strip().UpdateSplitRatio(chromium, 0.35, /*is_intermediate=*/true);
  EXPECT_NEAR(model().FindSplit(id)->ratio, 0.35, 1e-9);
  strip().UpdateSplitRatio(chromium, 0.45, /*is_intermediate=*/true);
  strip().UpdateSplitRatio(chromium, 0.45, /*is_intermediate=*/false);
  EXPECT_NEAR(model().FindSplit(id)->ratio, 0.45, 1e-9);
  // Showing the other pane keeps the share.
  ASSERT_TRUE(window().ActivateRow(b));
  EXPECT_NEAR(strip().GetSplitData(chromium)->visual_data()->split_ratio(),
              0.45, 1e-9);
  // The share lands in clu.db 500 ms after the last change.
  base::RunLoop wait;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, wait.QuitClosure(),
      CluModelService::kSplitResizeWrite + base::Milliseconds(100));
  wait.Run();
  base::RunLoop flushed;
  model().FlushForTesting(flushed.QuitClosure());
  flushed.Run();
}

IN_PROC_BROWSER_TEST_F(CluMultitaskBrowserTest,
                       CluSplitTheDividerResizesAndPersists) {
  // After the relaunch the split comes back with its share, and showing it
  // makes the Chromium split again.
  ASSERT_EQ(model().splits().size(), 1u);
  const SplitRow split = model().splits().begin()->second;
  EXPECT_NEAR(split.ratio, 0.45, 1e-9);
  ASSERT_TRUE(window().ActivateRow(split.tab_ids[0]));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return StripSplitOf(split.tab_ids[0]).size() == 2u; }));
  EXPECT_NEAR(strip()
                  .GetSplitData(*window().FindTab(split.tab_ids[0])->GetSplit())
                  ->visual_data()
                  ->split_ratio(),
              0.45, 1e-9);
}

// Relaunch through session restore. Only the pages the window shows
// stay; the restore keeps every split, the ones the window does not show too.
class CluMultitaskRelaunchBrowserTest : public CluMultitaskBrowserTest {
 protected:
  CluMultitaskRelaunchBrowserTest() {
    // No startup tab: the window shows what session restore brings back.
    set_open_about_blank_on_browser_launch(false);
  }

  void FlushStore() {
    base::RunLoop flushed;
    model().FlushForTesting(flushed.QuitClosure());
    flushed.Run();
  }
};

// A split the window does not show stays a Chromium split in the strip and in the session. Its
// pages go at the relaunch, and the model keeps the split, so a click on one pane brings the other beside it.
IN_PROC_BROWSER_TEST_F(CluMultitaskRelaunchBrowserTest,
                       PRE_CluSplitABackgroundSplitSurvivesARelaunch) {
  const std::string x = Open(FileUrl("tabs/a.html"));
  const std::string y = Open(FileUrl("tabs/b.html"));
  ASSERT_TRUE(multitask().CreateSplit({x, y}, SplitDir::kRow, x).has_value());
  const std::string z = Open(FileUrl("tabs/c.html"));
  ASSERT_EQ(window().ActiveRowId(), z);
  // The case the review found: Chromium's split of X and Y stays in the strip while Z shows.
  EXPECT_EQ(StripSplitOf(x).size(), 2u);
  FlushStore();
}

IN_PROC_BROWSER_TEST_F(CluMultitaskRelaunchBrowserTest,
                       CluSplitABackgroundSplitSurvivesARelaunch) {
  EXPECT_TRUE(browser()->CreatedBySessionRestore());
  ASSERT_EQ(model().splits().size(), 1u);
  const SplitRow split = model().splits().begin()->second;
  ASSERT_EQ(split.tab_ids.size(), 2u);
  std::string z;
  for (const std::string& id : model().tree().Today(space())) {
    if (!std::ranges::contains(split.tab_ids, id)) {
      z = id;
    }
  }
  ASSERT_FALSE(z.empty());
  // Z shows; both panes of the background split went, unloaded.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().ActiveRowId() == z && Contents(z) &&
           !Contents(split.tab_ids[0]) && !Contents(split.tab_ids[1]);
  }));
  content::RunAllTasksUntilIdle();
  const SplitRow* kept = model().SplitOf(split.tab_ids[0]);
  ASSERT_TRUE(kept);
  EXPECT_EQ(kept->id, split.id);
  EXPECT_EQ(kept->tab_ids, split.tab_ids);
  EXPECT_EQ(model().SplitOf(split.tab_ids[1]), kept);
  // A click on one pane brings the other beside it.
  ASSERT_TRUE(window().ActivateRow(split.tab_ids[0]));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return StripSplitOf(split.tab_ids[0]) == split.tab_ids; }));
}

// A split of 3 is no Chromium split; the shell hosts its other panes. It comes back as it quit,
// every pane loaded and shown, whatever order the restored pages' tasks run in.
IN_PROC_BROWSER_TEST_F(CluMultitaskRelaunchBrowserTest,
                       PRE_CluSplitAShownSplitOfThreeComesBackWhole) {
  const std::string a = Open(FileUrl("tabs/a.html"));
  const std::string b = Open(FileUrl("tabs/b.html"));
  const std::string c = Open(FileUrl("tabs/c.html"));
  ASSERT_TRUE(
      multitask().CreateSplit({a, b, c}, SplitDir::kRow, a).has_value());
  ASSERT_TRUE(window().ActivateRow(a));
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().has_extra_panes(); }));
  FlushStore();
}

IN_PROC_BROWSER_TEST_F(CluMultitaskRelaunchBrowserTest,
                       CluSplitAShownSplitOfThreeComesBackWhole) {
  EXPECT_TRUE(browser()->CreatedBySessionRestore());
  ASSERT_EQ(model().splits().size(), 1u);
  const SplitRow split = model().splits().begin()->second;
  ASSERT_EQ(split.tab_ids.size(), 3u);
  auto whole = [&] {
    return window().ActiveRowId() == split.focused_tab_id &&
           std::ranges::all_of(
               split.tab_ids,
               [&](const std::string& id) { return Contents(id) != nullptr; }) &&
           shell().has_extra_panes();
  };
  ASSERT_TRUE(base::test::RunUntil(whole));
  // Every restored page's task has run: nothing went afterwards.
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(whole());
  EXPECT_EQ(model().SplitOf(split.focused_tab_id)->tab_ids, split.tab_ids);
}

// 12.9 box 2: auto picture-in-picture ---------------------------------------------------------------------------------

class CluMediaBrowserTest : public CluMultitaskBrowserTest {
 protected:
  // A clip page, playing with sound from a click.
  std::string Play(const std::string& page) {
    const std::string id = Open(FileUrl(page));
    content::WebContents* contents = Contents(id);
    content::MediaStartStopObserver started(
        contents, content::MediaStartStopObserver::Type::kStart);
    EXPECT_TRUE(
        content::ExecJs(contents, "document.getElementById('play').click()"));
    started.Wait();
    return id;
  }

  // Chromium's auto-PiP takes a clip once it is playing, holds audio focus and
  // has been heard (its own browser tests wait for the same).
  void WaitUntilHeard(content::WebContents* contents) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      const media::PictureInPictureEventsInfo::AutoPipInfo info =
          AutoPictureInPictureTabHelper::FromWebContents(contents)
              ->GetAutoPipInfo();
      return info.has_audio_focus && info.is_playing &&
             info.was_recently_audible;
    }));
  }

  // Waits a bounded time for nothing to happen (the negative auto-PiP cases).
  void Settle() {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Seconds(1));
    loop.Run();
  }

  // Until Rio passes the window's state on after a display change.
  void WaitForTheDisplaysToSettle() {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), clu::kDisplayChangeSettle);
    loop.Run();
  }

  std::optional<std::string> Pip(const std::string& row_id) {
    const base::DictValue state = window().CurrentState();
    const base::Value* pip =
        state.FindDict("tabs")->FindDict(row_id)->Find("pip");
    return pip && pip->is_string() ? std::optional(pip->GetString())
                                   : std::nullopt;
  }
};

IN_PROC_BROWSER_TEST_F(CluMediaBrowserTest,
                       CluMediaAutoPipEntersOnLeavingAndExitsOnReturn) {
  const std::string video = Play("split/clip.html");
  const std::string other = Open(Url("tabs/a.html"), /*activate=*/false);
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);
  content::MediaStartStopObserver entered(
      contents, content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(other));
  entered.Wait();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
  ASSERT_TRUE(base::test::RunUntil([&] { return Pip(video) == "auto"; }));

  content::MediaStartStopObserver left(
      contents, content::MediaStartStopObserver::Type::kExitPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(video));
  left.Wait();
  EXPECT_FALSE(contents->HasPictureInPictureVideo());
  ASSERT_TRUE(base::test::RunUntil([&] { return !Pip(video); }));
}

IN_PROC_BROWSER_TEST_F(CluMediaBrowserTest,
                       CluMediaNeverForMutedTinyOrOptedOutVideo) {
  for (const char* page : {"split/clip-muted.html", "split/clip-tiny.html",
                           "split/clip-nopip.html"}) {
    const std::string video = Play(page);
    const std::string other = Open(Url("tabs/a.html"));
    Settle();
    EXPECT_FALSE(Contents(video)->HasPictureInPictureVideo()) << page;
    EXPECT_FALSE(Pip(video)) << page;
    ASSERT_TRUE(window().ActivateRow(video));
  }
}

IN_PROC_BROWSER_TEST_F(CluMediaBrowserTest,
                       CluMediaSwitchingPanesOfOneSplitNeverEntersPip) {
  const std::string video = Play("split/clip.html");
  WaitUntilHeard(Contents(video));
  const std::string other = Open(Url("tabs/a.html"), /*activate=*/false);
  ASSERT_TRUE(multitask()
                  .CreateSplit({video, other}, SplitDir::kRow, video)
                  .has_value());
  ASSERT_TRUE(multitask().FocusPaneTab(other));
  Settle();
  EXPECT_FALSE(Contents(video)->HasPictureInPictureVideo());
}

IN_PROC_BROWSER_TEST_F(CluMediaBrowserTest,
                       CluMediaThePipWindowsBackToTabActivatesTheTab) {
  const std::string video = Play("split/clip.html");
  WaitUntilHeard(Contents(video));
  const std::string other = Open(Url("tabs/a.html"), /*activate=*/false);
  content::MediaStartStopObserver entered(
      Contents(video),
      content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(other));
  entered.Wait();
  // The PiP window's back-to-tab button.
  ASSERT_TRUE(PictureInPictureWindowManager::GetInstance()
                  ->ExitPictureInPictureViaWindowUi(
                      PictureInPictureWindowManager::UiBehavior::
                          kCloseWindowAndFocusOpener));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == video; }));
  EXPECT_EQ(*WindowState().FindString("activeTabId"), video);
}

// A site's playing video pops out when its tab stops showing, and General's "Picture in picture when
// leaving a tab" turns it off. The clip comes from an https server, as on a real site, so Chromium's Safe Browsing URL
// check runs before the auto-PiP; its verdicts come from a fake database, so the check answers at once.
class CluMediaAnySiteBrowserTest : public CluMediaBrowserTest {
 protected:
  void CreatedBrowserMainParts(content::BrowserMainParts* parts) override {
    CluMediaBrowserTest::CreatedBrowserMainParts(parts);
    factory_.SetTestDatabaseManager(
        base::MakeRefCounted<safe_browsing::FakeSafeBrowsingDatabaseManager>(
            content::GetUIThreadTaskRunner({})));
    safe_browsing::SafeBrowsingService::RegisterFactory(&factory_);
  }

  void TearDown() override {
    CluMediaBrowserTest::TearDown();
    safe_browsing::SafeBrowsingService::RegisterFactory(nullptr);
  }

  // The clip from the https server, playing with sound from a click.
  std::string PlayOverHttps() {
    const std::string id = Open(HttpsUrl("split/clip.html"));
    content::WebContents* contents = Contents(id);
    content::MediaStartStopObserver started(
        contents, content::MediaStartStopObserver::Type::kStart);
    EXPECT_TRUE(
        content::ExecJs(contents, "document.getElementById('play').click()"));
    started.Wait();
    return id;
  }

  ContentSetting AutoPipDefault() {
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetDefaultContentSetting(ContentSettingsType::AUTO_PICTURE_IN_PICTURE);
  }

  void SetUpOnMainThread() override {
    CluMediaBrowserTest::SetUpOnMainThread();
    https_.ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(https_.Start());
  }

  GURL HttpsUrl(const std::string& page) {
    return https_.GetURL(base::StrCat({"/", page}));
  }

  safe_browsing::TestSafeBrowsingServiceFactory factory_;
  net::EmbeddedTestServer https_{net::EmbeddedTestServer::TYPE_HTTPS};
};

IN_PROC_BROWSER_TEST_F(CluMediaAnySiteBrowserTest,
                       CluMediaAutoPipWorksOnAnHttpsSite) {
  // On by default: the profile allows auto-PiP, so there is no prompt.
  EXPECT_TRUE(CluAppSettings::Get()->GetBool(kAutoPictureInPictureKey));
  EXPECT_EQ(AutoPipDefault(), CONTENT_SETTING_ALLOW);
  const std::string video = PlayOverHttps();
  ASSERT_TRUE(Contents(video)->GetLastCommittedURL().SchemeIs("https"));
  const std::string other = Open(Url("tabs/a.html"), /*activate=*/false);
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);
  content::MediaStartStopObserver entered(
      contents, content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(other));
  entered.Wait();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
  ASSERT_TRUE(base::test::RunUntil([&] { return Pip(video) == "auto"; }));

  content::MediaStartStopObserver left(
      contents, content::MediaStartStopObserver::Type::kExitPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(video));
  left.Wait();
  EXPECT_FALSE(contents->HasPictureInPictureVideo());
}

// A call page like Meet's (docpip.html) opens a document picture-in-picture window when its window is covered
// on the user's Space, with its call view and its own size. When the user leaves a full-screen window's Space (a swipe
// to another app's full screen), the pop-out opens on the user's Space with the call drawn: Chromium alone orders it
// next to the window on the Space the user left, where its compositor stays hidden, so it showed up empty. Auto-PiP
// on a tab switch is unchanged (the CluMediaAutoPip* tests above). The occlusion trigger is on in Rio through the field trial testing
// config, which browser tests skip, so the fixture turns it on.
class CluMediaOcclusionBrowserTest : public CluMediaAnySiteBrowserTest {
 public:
  CluMediaOcclusionBrowserTest() {
    features_.InitAndEnableFeature(media::kAutoPictureInPictureOnWindowOccluded);
  }

 protected:
  void SetUpOnMainThread() override {
    CluMediaAnySiteBrowserTest::SetUpOnMainThread();
    // --window-size sizes every new window (GetSavedWindowBoundsAndShowState), the pop-out's Browser too: the runner's
    // 1280 by 800, cut to 80% of a display (PictureInPictureBrowserFrameView::GetMaximumSize). The main window has it
    // already; --window-position stays, so the pop-out opens on the tests display.
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(switches::kWindowSize);
  }

  content::WebContents* PlayCall() {
    const std::string id = Open(HttpsUrl("split/docpip.html"));
    content::WebContents* contents = Contents(id);
    content::MediaStartStopObserver started(
        contents, content::MediaStartStopObserver::Type::kStart);
    EXPECT_TRUE(
        content::ExecJs(contents, "document.getElementById('play').click()"));
    started.Wait();
    WaitUntilHeard(contents);
    return contents;
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(CluMediaOcclusionBrowserTest,
                       CluMediaCoveredWindowPopsTheCallOutAtItsSize) {
  content::WebContents* contents = PlayCall();
  contents->WasOccluded();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return contents->HasPictureInPictureDocument(); }));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return content::EvalJs(contents, "callInPip()").ExtractBool(); }));
  const std::optional<gfx::Rect> bounds =
      PictureInPictureWindowManager::GetInstance()
          ->GetPictureInPictureWindowBoundsInScreen();
  ASSERT_TRUE(bounds);
  // The page asked for 360 by 240 inside the frame; the title bar adds height only.
  EXPECT_GE(bounds->width(), 360);
  EXPECT_LT(bounds->width(), 360 + 40);
  EXPECT_GE(bounds->height(), 240);
  EXPECT_LT(bounds->height(), 240 + 80);
  const gfx::Rect work_area =
      display::Screen::Get()
          ->GetDisplayNearestWindow(browser()->GetWindow()->GetNativeWindow())
          .work_area();
  EXPECT_TRUE(work_area.Contains(*bounds));
  contents->WasShown();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !contents->HasPictureInPictureDocument(); }));
}

IN_PROC_BROWSER_TEST_F(CluMediaOcclusionBrowserTest,
                       CluMediaLeavingAFullScreenWindowDrawsTheCallOnTheUsersSpace) {
  content::WebContents* contents = PlayCall();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
  // What macOS reports when the user swipes to another app's full-screen Space.
  contents->WasOccluded();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return contents->HasPictureInPictureDocument(); }));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return content::EvalJs(contents, "callInPip()").ExtractBool(); }));
  content::WebContents* child =
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents();
  ASSERT_TRUE(child);
  views::Widget* pip =
      views::Widget::GetWidgetForNativeWindow(child->GetTopLevelNativeWindow());
  ASSERT_TRUE(pip);

  // On the active Space, shown, able to sit beside another app's full screen, and not the key window.
  ASSERT_TRUE(base::test::RunUntil([&] {
    const clu::AutoPipWindowFacts facts =
        clu::AutoPipFactsForWindow(pip->GetNativeWindow());
    return pip->IsVisibleOnScreen() && facts.on_active_space &&
           facts.joins_full_screen_spaces;
  }));
  EXPECT_FALSE(pip->IsActive());
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());

  // Drawn: the compositor is visible and the call view paints something other than the empty white page.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return pip->GetCompositor() && pip->GetCompositor()->IsVisible(); }));
  content::WaitForCopyableViewInWebContents(child);
  bool drawn = false;
  for (int attempt = 0; attempt < 10 && !drawn; ++attempt) {
    base::test::TestFuture<const content::CopyFromSurfaceResult&> copy;
    child->GetRenderWidgetHostView()->CopyFromSurface(
        gfx::Rect(), gfx::Size(), base::Seconds(2), copy.GetCallback());
    if (copy.Get().has_value()) {
      const SkBitmap& bitmap = copy.Get()->bitmap;
      for (int y = 0; y < bitmap.height() && !drawn; y += 4) {
        for (int x = 0; x < bitmap.width() && !drawn; x += 4) {
          const SkColor color = bitmap.getColor(x, y);
          drawn = SkColorGetA(color) != 0 && color != SK_ColorWHITE;
        }
      }
    }
    if (!drawn) {
      Settle();
    }
  }
  EXPECT_TRUE(drawn);

  // The page asked for 360 by 240 inside the frame; the title bar adds height only. Inside the work area of the
  // display the user is on, never 80% of the full-screen window's display.
  const gfx::Rect bounds = pip->GetWindowBoundsInScreen();
  EXPECT_GE(bounds.width(), 360);
  EXPECT_LT(bounds.width(), 360 + 40);
  EXPECT_GE(bounds.height(), 240);
  EXPECT_LT(bounds.height(), 240 + 80);
  display::Screen* screen = display::Screen::Get();
  const gfx::Rect work_area =
      screen->GetDisplayNearestPoint(screen->GetCursorScreenPoint()).work_area();
  EXPECT_TRUE(work_area.Contains(bounds));

  // Back on the window's Space the call goes back; then a tab switch still pops it out.
  contents->WasShown();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !contents->HasPictureInPictureDocument(); }));
  // The page took its call view back as the pop-out closed (as Meet does), so the call still plays.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return content::EvalJs(contents, "callPlaying()").ExtractBool(); }));
  const std::string other = Open(Url("tabs/a.html"), /*activate=*/false);
  ASSERT_TRUE(window().ActivateRow(other));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return contents->HasPictureInPictureDocument(); }));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return content::EvalJs(contents, "callInPip()").ExtractBool(); }));
}

// Mirroring or extending the screen with a video playing must not pop it out: macOS covers the window for a moment as
// it changes the displays, and that occlusion never pops a video out, in a window or in full screen. Covered once the
// displays settle it pops out as before, and leaving the tab still does.
IN_PROC_BROWSER_TEST_F(CluMediaOcclusionBrowserTest, CluMediaADisplayChangeNeverPopsTheVideoOut) {
  const std::string video = PlayOverHttps();
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);

  for (const bool full_screen : {false, true}) {
    if (full_screen) {
      ui_test_utils::ToggleFullscreenModeAndWait(browser());
      ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
    }
    // What macOS reports as the screen goes to the TV, then the window covered.
    clu::SimulateDisplayReconfigurationForTesting();
    contents->WasOccluded();
    Settle();
    EXPECT_FALSE(contents->HasPictureInPictureVideo()) << full_screen;
    EXPECT_FALSE(Pip(video)) << full_screen;
    EXPECT_FALSE(PictureInPictureWindowManager::GetInstance()->GetWebContents()) << full_screen;
    contents->WasShown();
    Settle();
    EXPECT_FALSE(contents->HasPictureInPictureVideo()) << full_screen;
  }
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_FALSE(browser()->GetWindow()->IsFullscreen());

  // The displays settled: covering the window pops the video out and showing it again brings it back.
  WaitForTheDisplaysToSettle();
  content::MediaStartStopObserver covered(contents,
                                          content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  contents->WasOccluded();
  covered.Wait();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
  content::MediaStartStopObserver shown(contents, content::MediaStartStopObserver::Type::kExitPictureInPicture);
  contents->WasShown();
  shown.Wait();

  // Leaving the tab pops it out.
  const std::string other = Open(Url("tabs/a.html"), /*activate=*/false);
  content::MediaStartStopObserver entered(contents,
                                          content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(other));
  entered.Wait();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
  ASSERT_TRUE(base::test::RunUntil([&] { return Pip(video) == "auto"; }));
}

// A pop-out the user opened by covering Rio stays open when the displays change while it is covered, even
// when macOS reports the window shown for a moment and then covered again.
IN_PROC_BROWSER_TEST_F(CluMediaOcclusionBrowserTest, CluMediaADisplayChangeKeepsAnOpenPopOut) {
  const std::string video = PlayOverHttps();
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);
  content::MediaStartStopObserver covered(contents,
                                          content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  contents->WasOccluded();
  covered.Wait();
  ASSERT_TRUE(contents->HasPictureInPictureVideo());

  clu::SimulateDisplayReconfigurationForTesting();
  contents->WasShown();
  contents->WasOccluded();
  WaitForTheDisplaysToSettle();
  Settle();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());

  // Shown for real, the video goes back.
  content::MediaStartStopObserver shown(contents, content::MediaStartStopObserver::Type::kExitPictureInPicture);
  contents->WasShown();
  shown.Wait();
  EXPECT_FALSE(contents->HasPictureInPictureVideo());
}

// A window covered during a display change and kept covered pops out once the displays settle, with no
// other report from macOS.
IN_PROC_BROWSER_TEST_F(CluMediaOcclusionBrowserTest, CluMediaACoverDuringADisplayChangePopsOutOnceSettled) {
  const std::string video = PlayOverHttps();
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);

  clu::SimulateDisplayReconfigurationForTesting();
  const base::TimeTicks changed = base::TimeTicks::Now();
  content::MediaStartStopObserver covered(contents,
                                          content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  contents->WasOccluded();
  Settle();
  EXPECT_FALSE(contents->HasPictureInPictureVideo());
  covered.Wait();
  EXPECT_GE(base::TimeTicks::Now() - changed, clu::kDisplayChangeSettle);
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
}

// A pop-out still opening when the displays change stays open. As it opens the tab helper reads the
// window's state itself (IsTabActiveAndVisible()) and closes it if the window reads shown; during the hold it reads
// what it was last told, covered, not macOS's moment of shown.
IN_PROC_BROWSER_TEST_F(CluMediaOcclusionBrowserTest, CluMediaAPopOutOpeningDuringADisplayChangeStaysOpen) {
  const std::string video = PlayOverHttps();
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);
  content::MediaStartStopObserver covered(contents,
                                          content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  contents->WasOccluded();
  // Before the pop-out has opened: a display added, macOS reports the window shown for a moment.
  clu::SimulateDisplayReconfigurationForTesting();
  contents->WasShown();
  covered.Wait();
  Settle();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());

  // Still covered once the displays settle: the pop-out stays.
  contents->WasOccluded();
  WaitForTheDisplaysToSettle();
  Settle();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());

  content::MediaStartStopObserver shown(contents, content::MediaStartStopObserver::Type::kExitPictureInPicture);
  contents->WasShown();
  shown.Wait();
  EXPECT_FALSE(contents->HasPictureInPictureVideo());
}

// Leaving the tab while macOS reports the window covered for a display change still pops the video out
//. The tab helper skips a tab switch while it reads the window covered; during the hold it reads shown, as it
// was last told.
IN_PROC_BROWSER_TEST_F(CluMediaOcclusionBrowserTest, CluMediaLeavingTheTabDuringADisplayChangePopsOut) {
  const std::string video = PlayOverHttps();
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);
  const std::string other = Open(Url("tabs/a.html"), /*activate=*/false);

  clu::SimulateDisplayReconfigurationForTesting();
  contents->WasOccluded();
  content::MediaStartStopObserver entered(contents,
                                          content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(other));
  entered.Wait();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
  WaitForTheDisplaysToSettle();
  Settle();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
}

// A playing https video in a split-view pane pops out when the window leaves the split for another tab, whichever
// pane had the focus, and goes back when the split shows again. (The 1142 check that saw nothing ran on an http page,
// which Chromium never pops out.)
class CluMediaSplitPaneBrowserTest : public CluMediaAnySiteBrowserTest,
                                     public testing::WithParamInterface<bool> {};

IN_PROC_BROWSER_TEST_P(CluMediaSplitPaneBrowserTest,
                       CluMediaAutoPipWorksWhenLeavingASplitPane) {
  const bool video_focused = GetParam();
  const std::string video = PlayOverHttps();
  content::WebContents* contents = Contents(video);
  WaitUntilHeard(contents);
  const std::string pane = Open(Url("tabs/a.html"), /*activate=*/false);
  ASSERT_TRUE(multitask()
                  .CreateSplit({video, pane}, SplitDir::kRow,
                               video_focused ? video : pane)
                  .has_value());
  ASSERT_TRUE(multitask().FocusPaneTab(video_focused ? video : pane));
  EXPECT_FALSE(contents->HasPictureInPictureVideo());
  const std::string other = Open(Url("tabs/b.html"), /*activate=*/false);
  content::MediaStartStopObserver entered(
      contents, content::MediaStartStopObserver::Type::kEnterPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(other));
  entered.Wait();
  EXPECT_TRUE(contents->HasPictureInPictureVideo());
  ASSERT_TRUE(base::test::RunUntil([&] { return Pip(video) == "auto"; }));

  content::MediaStartStopObserver left(
      contents, content::MediaStartStopObserver::Type::kExitPictureInPicture);
  ASSERT_TRUE(window().ActivateRow(video));
  left.Wait();
  EXPECT_FALSE(contents->HasPictureInPictureVideo());
}

INSTANTIATE_TEST_SUITE_P(All, CluMediaSplitPaneBrowserTest, testing::Bool());

IN_PROC_BROWSER_TEST_F(CluMediaAnySiteBrowserTest,
                       CluMediaTheSettingOffKeepsTheVideoInItsTab) {
  CluAppSettings::Get()->SetGlobal(kAutoPictureInPictureKey,
                                   base::Value(false));
  EXPECT_EQ(AutoPipDefault(), CONTENT_SETTING_BLOCK);
  const std::string video = PlayOverHttps();
  WaitUntilHeard(Contents(video));
  const std::string other = Open(Url("tabs/a.html"));
  Settle();
  EXPECT_FALSE(Contents(video)->HasPictureInPictureVideo());
  EXPECT_FALSE(Pip(video));
  // Back on: allowed again.
  CluAppSettings::Get()->SetGlobal(kAutoPictureInPictureKey, base::Value(true));
  EXPECT_EQ(AutoPipDefault(), CONTENT_SETTING_ALLOW);
  // A default chosen since in the browser's site settings survives the next window, until the switch changes.
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetDefaultContentSetting(ContentSettingsType::AUTO_PICTURE_IN_PICTURE,
                                 CONTENT_SETTING_BLOCK);
  CreateBrowser(browser()->GetProfile());
  EXPECT_EQ(AutoPipDefault(), CONTENT_SETTING_BLOCK);
  CluAppSettings::Get()->SetGlobal(kAutoPictureInPictureKey,
                                   base::Value(false));
  CluAppSettings::Get()->SetGlobal(kAutoPictureInPictureKey, base::Value(true));
  EXPECT_EQ(AutoPipDefault(), CONTENT_SETTING_ALLOW);
}

IN_PROC_BROWSER_TEST_F(CluMediaAnySiteBrowserTest,
                       CluMediaNeverForAPageSafeBrowsingFlags) {
  const GURL page = HttpsUrl("split/clip.html");
  static_cast<safe_browsing::FakeSafeBrowsingDatabaseManager*>(
      factory_.test_safe_browsing_service()->database_manager().get())
      ->AddDangerousUrl(page, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_MALWARE);
  // The flagged page shows Chromium's interstitial instead of the clip, so nothing plays and nothing pops out.
  const std::string video = Open(page);
  const std::string other = Open(Url("tabs/a.html"));
  Settle();
  EXPECT_FALSE(Contents(video)->HasPictureInPictureVideo());
  EXPECT_FALSE(Pip(video));
}

// 12.9 box 3: the media card ------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluMediaBrowserTest,
                       CluMediaTheCardShowsTogglesAndJumpsToABackgroundTab) {
  const std::string audio = Play("split/audio.html");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return Contents(audio)->IsCurrentlyAudible(); }));
  const std::string other = Open(Url("tabs/a.html"));
  // Out of sight and heard: the card shows it, playing.
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::string* tab = WindowState().FindString("mediaTabId");
    return tab && *tab == audio;
  }));
  content::WebContents* frame = shell().frame_contents();
  WaitForSelector(frame, base::StrCat({".clu-media-card[data-media-tab-id=\"",
                                       audio, "\"][data-state=\"playing\"]"}));
  CluMediaHandler handler(window().GetWeakPtr());
  // Pause from the card: the card stays, with Play.
  CallFuture paused;
  handler.Toggle(mojom::MediaToggleInput::New(audio), paused.GetCallback());
  ASSERT_TRUE(IsOk(paused.Get()));
  WaitForSelector(frame, ".clu-media-card[data-state=\"paused\"]");
  EXPECT_EQ(true, content::EvalJs(Contents(audio),
                                  "document.querySelector('audio').paused"));
  CallFuture played;
  handler.Toggle(mojom::MediaToggleInput::New(audio), played.GetCallback());
  ASSERT_TRUE(IsOk(played.Get()));
  WaitForSelector(frame, ".clu-media-card[data-state=\"playing\"]");
  // The page offers no other track yet, so previous and next are off.
  WaitForSelector(frame, ".clu-media-previous:disabled");
  WaitForSelector(frame, ".clu-media-next:disabled");
  // Previous and next go to the page's media session handlers.
  ASSERT_TRUE(content::ExecJs(
      Contents(audio),
      "navigator.mediaSession.setActionHandler('previoustrack', () => "
      "document.title = 'previous');"
      "navigator.mediaSession.setActionHandler('nexttrack', () => "
      "document.title = 'next');"));
  WaitForSelector(frame, ".clu-media-previous:not(:disabled)");
  WaitForSelector(frame, ".clu-media-next:not(:disabled)");
  CallFuture previous;
  handler.Previous(mojom::MediaPreviousInput::New(audio),
                   previous.GetCallback());
  ASSERT_TRUE(IsOk(previous.Get()));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return Contents(audio)->GetTitle() == u"previous"; }));
  CallFuture next;
  handler.Next(mojom::MediaNextInput::New(audio), next.GetCallback());
  ASSERT_TRUE(IsOk(next.Get()));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return Contents(audio)->GetTitle() == u"next"; }));
  // The title brings the tab back, and the card goes.
  CallFuture focused;
  handler.Focus(mojom::MediaFocusInput::New(audio), focused.GetCallback());
  ASSERT_TRUE(IsOk(focused.Get()));
  EXPECT_EQ(window().ActiveRowId(), audio);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return WindowState().Find("mediaTabId")->is_none(); }));
  // A tab with no media has nothing to toggle.
  CallFuture none;
  handler.Toggle(mojom::MediaToggleInput::New(other), none.GetCallback());
  EXPECT_EQ(none.Get()->get_error()->code, mojom::ErrorCode::kNotFound);
}

IN_PROC_BROWSER_TEST_F(CluMediaBrowserTest,
                       CluMediaTheCardsCloseButtonPausesAndPutsItAway) {
  const std::string audio = Play("split/audio.html");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return Contents(audio)->IsCurrentlyAudible(); }));
  Open(Url("tabs/a.html"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::string* tab = WindowState().FindString("mediaTabId");
    return tab && *tab == audio;
  }));
  CluMediaHandler handler(window().GetWeakPtr());
  CallFuture dismissed;
  handler.Dismiss(mojom::MediaDismissInput::New(audio),
                  dismissed.GetCallback());
  ASSERT_TRUE(IsOk(dismissed.Get()));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return WindowState().Find("mediaTabId")->is_none(); }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(Contents(audio),
                           "document.querySelector('audio').paused")
        .ExtractBool();
  }));
}

// 12.10 box 1: Peek ---------------------------------------------------------------------------------------------------

class CluPeekBrowserTest : public CluMultitaskBrowserTest {
 protected:
  CluPeek& peek() { return multitask().peek(); }

  // Clicks the link `id` in `contents` like a user, with `modifiers`.
  void Click(content::WebContents* contents,
             const std::string& id,
             int modifiers = blink::WebInputEvent::kNoModifiers) {
    // Paint holding drops input right after a load (browser_test_utils.h), and so does a page whose hit-test data
    // has not reached viz yet (a row just activated); the click must reach the page.
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(contents);
    content::WaitForHitTestData(contents->GetPrimaryMainFrame());
    const gfx::Point at = gfx::ToFlooredPoint(
        content::GetCenterCoordinatesOfElementWithId(contents, id));
    content::SimulateMouseClickAt(contents, modifiers,
                                  blink::WebMouseEvent::Button::kLeft, at);
  }

  // A key chord from the keyboard into `contents`: down, char, up through its
  // RenderWidgetHost, which asks the browser first (PreHandleKeyboardEvent) as
  // for a key from the OS. content::SimulateKeyPress() marks its events
  // skip_if_unhandled, which skips the browser's pre-handling.
  void PressKey(content::WebContents* contents,
                ui::DomKey key,
                ui::DomCode code,
                ui::KeyboardCode key_code,
                int modifiers) {
    content::RenderWidgetHost* widget =
        contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
    for (blink::WebInputEvent::Type type :
         {blink::WebInputEvent::Type::kRawKeyDown,
          blink::WebInputEvent::Type::kChar,
          blink::WebInputEvent::Type::kKeyUp}) {
      input::NativeWebKeyboardEvent event(type, modifiers,
                                          base::TimeTicks::Now());
      event.dom_key = key;
      event.dom_code = static_cast<int>(code);
      event.windows_key_code = key_code;
      if (type != blink::WebInputEvent::Type::kKeyUp && key.IsCharacter()) {
        event.text[0] = key.ToCharacter();
        event.unmodified_text[0] = key.ToCharacter();
      }
      widget->ForwardKeyboardEvent(event);
    }
  }

  void WaitForPeek() {
    ASSERT_TRUE(base::test::RunUntil([&] { return multitask().has_peek(); }));
    ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
    ASSERT_TRUE(
        base::test::RunUntil([&] { return peek().attached_for_testing(); }));
  }

  content::WebContents* UnderPeek() {
    return shell().peek_view() ? shell().peek_view()->under_contents()
                               : nullptr;
  }

  // A Peek from pinned row `pinned` on `url`, attached and with focus in its
  // page, as after the open animation (CluPeek::Attach).
  void PeekWithFocus(const std::string& pinned, const GURL& url) {
    peek().Open(pinned, url, content::Referrer());
    WaitForPeek();
    shell().peek_view()->page_view()->RequestFocus();
    ASSERT_TRUE(
        base::test::RunUntil([&] { return peek().TakesPageCommands(); }));
  }

  FindBarController& Find() { return *FindBarController::From(browser()); }
};

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekOpensForAnotherHostFromAPinnedTabOnly) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  content::WebContents* source = Contents(pinned);
  const GURL before = source->GetLastCommittedURL();
  // Same host: the pinned tab navigates.
  content::TestNavigationObserver same(source);
  Click(source, "same");
  same.Wait();
  EXPECT_FALSE(multitask().has_peek());
  source->GetController().GoBack();
  EXPECT_TRUE(content::WaitForLoadStop(source));

  // Another host: the pinned tab stays, the Peek shows the target, and the
  // sidebar's URL pill shows its host.
  Click(source, "cross");
  WaitForPeek();
  EXPECT_EQ(source->GetLastCommittedURL(), before);
  EXPECT_EQ(peek().page()->GetLastCommittedURL().host(), "localhost");
  EXPECT_EQ(*WindowState().FindStringByDottedPath("peek.host"), "localhost");
  WaitForSelector(UnderPeek(), "[data-peek-card]");
  WaitForSelector(shell().frame_contents(), "[data-shell=\"url-pill\"][data-peek]");
  EXPECT_EQ(base::StrCat({"localhost:",
                          peek().page()->GetLastCommittedURL().port()}),
            content::EvalJs(shell().frame_contents(),
                            "document.querySelector('[data-shell=\"url-host\"]')."
                            "textContent.trim()"));
  // The pinned row that opened it shows the peeked page's favicon at its right end (peek/peek-card.png).
  EXPECT_TRUE(base::StartsWith(*WindowState().FindStringByDottedPath("peek.favicon"),
                               "chrome://favicon2/"));
  WaitForSelector(shell().frame_contents(),
                  base::StrCat({"nav.clu-sidebar [data-tab-id=\"", pinned,
                                "\"] [data-peek-icon]"}));
  // A second link replaces the open Peek: one Peek per window, a new seq.
  const int seq = *WindowState().FindIntByDottedPath("peek.seq");
  peek().Close();
  ASSERT_TRUE(content::WaitForLoadStop(source));
  Click(source, "cross-2");
  WaitForPeek();
  EXPECT_GT(*WindowState().FindIntByDottedPath("peek.seq"), seq);

  // A normal Today tab's plain click navigates.
  peek().Close();
  const std::string today = Open(Url("multitask/links.html"));
  content::TestNavigationObserver plain(Contents(today));
  Click(Contents(today), "cross");
  plain.Wait();
  EXPECT_FALSE(multitask().has_peek());
}

// A window.open from the Peek whose row can't be made (here: its id is already a row) frees the new page, so the Peek
// hands Chromium no pointer to it.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekANewWindowWithoutARowReturnsNoContents) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  std::unique_ptr<content::WebContents> opened =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  CluTabId::Set(opened.get(), pinned);
  bool blocked = false;
  EXPECT_EQ(peek().AddNewContents(peek().page(), std::move(opened),
                                  Url("multitask/links.html"),
                                  WindowOpenDisposition::kNewForegroundTab,
                                  blink::mojom::WindowFeatures(),
                                  /*user_gesture=*/true, &blocked),
            nullptr);
}

// A page in a Peek has no tab, so Chromium's pop-up blocker lets it open windows without a click. The Peek holds them
// back, lists them for the sign in its bar, and opens one when asked.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekHoldsBackPopupsWithoutAGesture) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  peek().Open(pinned, Url("multitask/links.html"), content::Referrer());
  WaitForPeek();
  content::WebContents* page = peek().page();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const size_t rows = model().tree().Today(space()).size();
  const GURL target = Url("multitask/target.html");
  auto pop = [&] {
    // EvalJs would count as a gesture.
    page->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
        base::ASCIIToUTF16(content::JsReplace("window.open($1)", target)),
        base::NullCallback(), content::ISOLATED_WORLD_ID_GLOBAL);
  };
  pop();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return peek().Snapshot()->blocked_popups.size() == 1u; }));
  EXPECT_EQ(peek().page(), page);
  EXPECT_EQ(model().tree().Today(space()).size(), rows);
  EXPECT_EQ(peek().Snapshot()->blocked_popups[0].url, target.spec());
  EXPECT_FALSE(peek().ShowBlockedPopups(9999));
  // The site's own row stands for the page under the Peek; the sign asks for it by that row.
  EXPECT_TRUE(window().site().ShowBlockedPopups(
      pinned, peek().Snapshot()->blocked_popups[0].id));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !multitask().has_peek() &&
           model().tree().Today(space()).size() == rows + 1;
  }));
}

// Capture (Shift+Cmd+2, File > Capture, the command bar) with a Peek open selects on the Peek
// page, which has no tab, rather than on the hidden tab under it; with the Peek closed it selects on the tab again.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekCaptureSelectsOnThePeekPage) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  content::WebContents* tab_page = Contents(pinned);
  peek().Open(pinned, Url("multitask/target.html"), content::Referrer());
  WaitForPeek();
  content::WebContents* peek_page = peek().page();
  ASSERT_NE(peek_page, tab_page);
  EXPECT_TRUE(window().RunCommand("page.capture"));
  EXPECT_TRUE(window().IsCapturingScreenshot());
  EXPECT_EQ(window().ScreenshotContentsForTesting(), peek_page);

  peek().Close();
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  EXPECT_TRUE(window().TakeScreenshot());
  EXPECT_TRUE(window().IsCapturingScreenshot());
  EXPECT_EQ(window().ScreenshotContentsForTesting(), tab_page);
}

// A swipe over the scrim: the page moves with the card, and is back in its place when the swipe stops short.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekFollowsASwipe) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  peek().Open(pinned, Url("multitask/target.html"), content::Referrer());
  WaitForPeek();
  auto page_x = [&] {
    return window().shell().peek_view()->page_view()->x();
  };
  const int rest = page_x();
  CluPeekHandler handler(window().GetWeakPtr());
  for (const int x : {60, 0}) {
    CallFuture moved;
    handler.Swipe(mojom::PeekSwipeInput::New(x), moved.GetCallback());
    ASSERT_TRUE(IsOk(moved.Get()));
    EXPECT_TRUE(
        base::test::RunUntil([&] { return page_x() == rest + x; }));
  }
  EXPECT_TRUE(multitask().has_peek());
}

// A Capture drag begun beside the Peek page reaches the scrim, since the selection takes only
// presses on the page, and the scrim's peek.close closed the Peek and ended the capture with it. The Peek and the
// capture stay; Esc in the page then closes the Peek (the capture's own Esc runs first, in its key monitor).
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekScrimKeepsThePeekWhileCapturing) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  peek().Open(pinned, Url("multitask/target.html"), content::Referrer());
  WaitForPeek();
  content::WebContents* peek_page = peek().page();
  EXPECT_TRUE(window().RunCommand("page.capture"));
  ASSERT_TRUE(window().IsCapturingScreenshotOn(peek_page));
  CluPeekHandler handler(window().GetWeakPtr());
  CallFuture close;
  handler.ScrimClose(close.GetCallback());
  ASSERT_TRUE(IsOk(close.Get()));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_EQ(peek().page(), peek_page);
  EXPECT_TRUE(window().IsCapturingScreenshotOn(peek_page));
  PressKey(peek_page, ui::DomKey::ESCAPE, ui::DomCode::ESCAPE, ui::VKEY_ESCAPE,
           blink::WebInputEvent::kNoModifiers);
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  // The page goes with the Peek, and the selection ends with it.
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !window().IsCapturingScreenshot(); }));
}

// Review of f-peek-capture: the rail's Close Peek (peek.close) is an explicit close, so it closes the Peek during a
// capture too, and the capture ends with the page.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekRailCloseEndsACapture) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  peek().Open(pinned, Url("multitask/target.html"), content::Referrer());
  WaitForPeek();
  EXPECT_TRUE(window().RunCommand("page.capture"));
  ASSERT_TRUE(window().IsCapturingScreenshotOn(peek().page()));
  CluPeekHandler handler(window().GetWeakPtr());
  CallFuture close;
  handler.Close(close.GetCallback());
  ASSERT_TRUE(IsOk(close.Get()));
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !window().IsCapturingScreenshot(); }));
}

// Review of f-peek-capture: a hover preview closes once the pointer leaves the link, but the Capture drag moves it
// onto the card, so the preview stays while the selection is up on its page.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekAHoverPreviewStaysWhileCapturing) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  peek().Summarize();
  ASSERT_TRUE(peek().from_hover());
  content::WebContents* peek_page = peek().page();
  EXPECT_TRUE(window().RunCommand("page.capture"));
  ASSERT_TRUE(window().IsCapturingScreenshotOn(peek_page));
  const gfx::Point link(400, 300);
  EXPECT_FALSE(window().CloseHoverPreviewIfLeft(link, gfx::Point(500, 300)));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_EQ(peek().page(), peek_page);
  EXPECT_TRUE(window().IsCapturingScreenshotOn(peek_page));
  // The watch keeps running through the capture.
  EXPECT_FALSE(window().CloseHoverPreviewIfLeft(link, gfx::Point(100, 600)));
  EXPECT_TRUE(multitask().has_peek());
  // Once the capture ends (Esc, a finished drag), the watch measures from the card, so the pointer on the
  // card keeps the preview, far from the link, and leaving the card closes it.
  window().CancelScreenshotForTesting();
  ASSERT_FALSE(window().IsCapturingScreenshotOn(peek_page));
  const gfx::Rect frame = window().shell().frame_view()->GetBoundsInScreen();
  const gfx::Rect card = peek().card_rect() + frame.OffsetFromOrigin();
  ASSERT_GT(std::abs(card.CenterPoint().x() - link.x()) +
                std::abs(card.CenterPoint().y() - link.y()),
            2 * kHoverLinkReach);
  EXPECT_FALSE(window().CloseHoverPreviewIfLeft(link, card.CenterPoint()));
  EXPECT_FALSE(window().CloseHoverPreviewIfLeft(
      link, gfx::Point(card.x() - kHoverLinkReach, card.y())));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_TRUE(peek().from_hover());
  // Esc now reaches the Peek and closes it, as on a clicked Peek.
  PressKey(peek_page, ui::DomKey::ESCAPE, ui::DomCode::ESCAPE, ui::VKEY_ESCAPE,
           blink::WebInputEvent::kNoModifiers);
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
}

// After a capture on a hover preview, the pointer leaving the card closes it by the hover rule. The
// capture here ends before the watch's next poll: starting it moved the watch to the card already.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekAHoverPreviewClosesOffTheCardAfterACapture) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  peek().Summarize();
  content::WebContents* peek_page = peek().page();
  EXPECT_TRUE(window().RunCommand("page.capture"));
  ASSERT_TRUE(window().IsCapturingScreenshotOn(peek_page));
  const gfx::Point link(400, 300);
  const gfx::Rect frame = window().shell().frame_view()->GetBoundsInScreen();
  const gfx::Rect card = peek().card_rect() + frame.OffsetFromOrigin();
  window().CancelScreenshotForTesting();
  ASSERT_FALSE(window().IsCapturingScreenshotOn(peek_page));
  EXPECT_FALSE(window().CloseHoverPreviewIfLeft(link, card.CenterPoint()));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_TRUE(window().CloseHoverPreviewIfLeft(
      link, gfx::Point(card.x() - kHoverLinkReach - 1, card.CenterPoint().y())));
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
}

// The bar at the card's top names the site and goes back and forward on
// the Peek page; a press on it leaves the keys with the page.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekBarNavigatesCopiesAndLeavesTheKeysWithThePage) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  PeekWithFocus(pinned, Url("multitask/target.html?n=1", "localhost"));
  ASSERT_TRUE(content::NavigateToURL(
      peek().page(), Url("multitask/target.html?n=2", "localhost")));
  const auto flag = [&](std::string_view name) {
    const base::DictValue& state = WindowState();
    const base::DictValue* open = state.FindDict("peek");
    return open && open->FindBool(name).value_or(false);
  };
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return flag("canGoBack") && !flag("loading"); }));
  EXPECT_FALSE(flag("canGoForward"));
  WaitForSelector(UnderPeek(), "[data-peek-bar] [aria-label=\"Back\"]:enabled");
  {
    content::TestNavigationObserver back(peek().page());
    EXPECT_TRUE(content::ExecJs(
        UnderPeek(),
        "document.querySelector('[data-peek-bar] [aria-label=\"Back\"]').click()"));
    back.Wait();
  }
  EXPECT_EQ(peek().page()->GetLastCommittedURL().query(), "n=1");
  ASSERT_TRUE(base::test::RunUntil([&] { return flag("canGoForward"); }));
  EXPECT_FALSE(flag("canGoBack"));

  CluPeekHandler handler(window().GetWeakPtr());
  CallFuture copy;
  handler.CopyUrl(copy.GetCallback());
  ASSERT_TRUE(IsOk(copy.Get()));

  // AppKit makes the overlay the first responder for a press on the bar; the page has the keys back after it.
  views::WebView* const under = views::AsViewClass<views::WebView>(
      shell().peek_view()->children().front());
  under->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&] { return !peek().HasFocus(); }));
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(UnderPeek());
  content::WaitForHitTestData(UnderPeek()->GetPrimaryMainFrame());
  content::SimulateMouseClickAt(
      UnderPeek(), blink::WebInputEvent::kNoModifiers,
      blink::WebMouseEvent::Button::kLeft,
      gfx::Point(peek().card_rect().CenterPoint().x(),
                 peek().card_rect().y() + CluPeek::kBarHeight / 2));
  EXPECT_TRUE(base::test::RunUntil([&] { return peek().HasFocus(); }));
  EXPECT_TRUE(multitask().has_peek());
}

// A Capture on the Peek page shows Chromium's bubble for the tab under the Peek,
// since the bubble's Download looks up the page's tab with no null check. Download saves the image, no crash.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekCaptureDownloadSavesWithoutACrash) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  peek().Open(pinned, Url("multitask/target.html"), content::Referrer());
  WaitForPeek();
  content::WebContents* peek_page = peek().page();
  ASSERT_FALSE(tabs::TabInterface::MaybeGetFromContents(peek_page));
  gfx::Canvas canvas(gfx::Size(120, 80), 1.0f, /*is_opaque=*/true);
  canvas.DrawColor(SK_ColorBLUE);
  views::NamedWidgetShownWaiter shown(views::test::AnyWidgetTestPasskey{},
                                      "ScreenshotCapturedBubble");
  window().OnScreenshotCaptured(
      peek_page->GetWeakPtr(),
      image_editor::ScreenshotCaptureResult{
          gfx::Image::CreateFrom1xBitmap(canvas.GetBitmap()),
          gfx::Rect(0, 0, 120, 80),
          image_editor::ScreenshotCaptureResultCode::SUCCESS});
  views::Widget* bubble = shown.WaitIfNeededAndGet();
  ASSERT_TRUE(bubble && bubble->widget_delegate());
  // The bubble's initially focused view is its Download button.
  auto* download = views::AsViewClass<views::Button>(
      bubble->widget_delegate()->GetInitiallyFocusedView());
  ASSERT_TRUE(download);
  views::test::ButtonTestApi(download).NotifyClick(ui::MouseEvent(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  content::DownloadManager* downloads =
      browser()->GetProfile()->GetDownloadManager();
  download::SimpleDownloadManager::DownloadVector items;
  ASSERT_TRUE(base::test::RunUntil([&] {
    items.clear();
    downloads->GetAllDownloads(&items);
    return !items.empty();
  }));
  for (download::DownloadItem* item : items) {
    if (item->GetState() == download::DownloadItem::IN_PROGRESS) {
      item->Cancel(/*user_cancel=*/false);
    }
  }
  EXPECT_TRUE(multitask().has_peek());
  bubble->CloseNow();
}

// A new Peek over an open one whose page has committed: a link that serves a
// download closes the Peek, as it does for a first Peek.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekANewPeekOnADownloadCloses) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  peek().Open(pinned, Url("multitask/attachment.txt"), content::Referrer());
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  // The file went to downloads. Cancelled, so quitting at the end of the test
  // asks nothing.
  content::DownloadManager* downloads =
      browser()->GetProfile()->GetDownloadManager();
  download::SimpleDownloadManager::DownloadVector items;
  ASSERT_TRUE(base::test::RunUntil([&] {
    items.clear();
    downloads->GetAllDownloads(&items);
    return !items.empty();
  }));
  for (download::DownloadItem* item : items) {
    if (item->GetState() == download::DownloadItem::IN_PROGRESS) {
      item->Cancel(/*user_cancel=*/false);
    }
  }
}

// Cmd+Shift+T brings back the Peek closed last, before any tab closed earlier and after one closed later.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekReopensWithTheClosedTabKey) {
  const std::string closed_before = Open(Url("multitask/article.html"));
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  window().CloseRowCommand(closed_before);
  const GURL target = Url("multitask/target.html");
  const auto open_and_close = [&] {
    peek().Open(pinned, target, content::Referrer());
    ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
    peek().Close();
    ASSERT_FALSE(peek().is_open());
  };
  open_and_close();
  window().ReopenClosed();
  ASSERT_TRUE(peek().is_open());
  EXPECT_TRUE(content::WaitForLoadStop(peek().page()));
  EXPECT_EQ(peek().page()->GetLastCommittedURL(), target);
  EXPECT_EQ(peek().source_row_id(), pinned);

  // From another tab the source shows first.
  const std::string other = Open(Url("multitask/article.html"));
  EXPECT_FALSE(peek().is_open());
  window().ReopenClosed();
  ASSERT_TRUE(peek().is_open());
  EXPECT_EQ(window().ActiveRowId(), pinned);
  ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
  peek().Close();

  // A tab closed after the Peek comes back first.
  window().CloseRowCommand(other);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !model().tree().Get(other); }));
  window().ReopenClosed();
  EXPECT_FALSE(peek().is_open());
}

// Cmd+click on Open as tab: the pinned tab under the Peek loads the page, with no new row and its Back.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekExpandsIntoItsSourceTab) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  const GURL target = Url("multitask/target.html");
  peek().Open(pinned, target, content::Referrer());
  ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
  const int tabs = browser()->GetTabStripModel()->count();
  ASSERT_TRUE(peek().ExpandInSource());
  EXPECT_FALSE(peek().is_open());
  content::WebContents* source =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(source));
  EXPECT_EQ(source->GetLastCommittedURL(), target);
  EXPECT_TRUE(source->GetController().CanGoBack());
  EXPECT_EQ(window().ActiveRowId(), pinned);
  EXPECT_EQ(browser()->GetTabStripModel()->count(), tabs);
}

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekNeverTakesAFormPost) {
  const std::string pinned = OpenPinned(Url("multitask/post.html"));
  content::WebContents* source = Contents(pinned);
  content::TestNavigationObserver posted(source);
  Click(source, "submit");
  posted.Wait();
  EXPECT_FALSE(multitask().has_peek());
  EXPECT_EQ(source->GetLastCommittedURL().host(), "localhost");
}

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekAShiftClickPeeksFromAnyTab) {
  const std::string today = Open(Url("multitask/links.html"));
  Click(Contents(today), "same", blink::WebInputEvent::kShiftKey);
  WaitForPeek();
  EXPECT_EQ(peek().source_row_id(), today);
  // No new window, and no new row.
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), 1u);
}

// Shift held over a link starts the hover preview (400 ms). A Shift+click that opens the Peek before it must not let
// the preview then open over it (the card replays) and, as a hover preview, close once the cursor moves. One
// Shift+click gives one Peek that stays.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekAShiftClickWithShiftHeldOverTheLinkOpensOnePeekThatStays) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(page);
  content::WaitForHitTestData(page->GetPrimaryMainFrame());
  const int before = peek().seq_for_testing();
  // Shift goes down with the pointer on the link (the page reports it), then the click comes.
  SetShiftKeyDownForTesting(1);
  CluWindowState::OnLinkHover(page, Url("multitask/target.html?same=1"));
  Click(page, "same", blink::WebInputEvent::kShiftKey);
  WaitForPeek();
  EXPECT_EQ(peek().source_row_id(), today);

  // 2 s, well past the hover preview's 400 ms, with Shift still held: the Peek never closes or opens again.
  const base::TimeTicks until = base::TimeTicks::Now() + base::Seconds(2);
  int closed = 0;
  while (base::TimeTicks::Now() < until) {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Milliseconds(20));
    loop.Run();
    closed += multitask().has_peek() ? 0 : 1;
  }
  EXPECT_EQ(closed, 0);
  EXPECT_EQ(peek().seq_for_testing(), before + 1);
  // It is the clicked Peek: the cursor moving off the link leaves it open.
  EXPECT_FALSE(peek().from_hover());
  window().CloseHoverPreviewIfLeft(gfx::Point(400, 300), gfx::Point(100, 300));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), 1u);
  SetShiftKeyDownForTesting(-1);
}

// Shift held long enough opens the hover preview over the link first; the click then lands somewhere on the Peek view:
// the scrim, the card frame (the overlay's card before the page attaches, the summary strip above the page) or the
// page. Each Shift press there keeps the preview as the clicked Peek: no close, no reload, no replay, and the press
// never reaches the renderer under it. The rail's Close Peek still closes, Shift or not.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekAShiftClickOnAHoverPreviewKeepsIt) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  const GURL link = Url("multitask/target.html?same=1");
  SetShiftKeyDownForTesting(1);
  const auto open_preview = [&] {
    CluWindowState::OnLinkHover(page, link);
    ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
    WaitForPeek();
    WaitForSelector(UnderPeek(), "[data-peek-rail]");
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(UnderPeek());
    content::WaitForHitTestData(UnderPeek()->GetPrimaryMainFrame());
  };
  // The link the preview opened over sits under `at` in `contents`.
  const auto link_under = [&](content::WebContents* contents, const gfx::Point& at) {
    window().SetHoverPreviewOriginForTesting(at + contents->GetContainerBounds().OffsetFromOrigin());
  };
  // An element's rect in the under-peek overlay.
  const auto rect_of = [&](const std::string& selector) {
    const std::string r =
        content::EvalJs(UnderPeek(), content::JsReplace(
                                         "(() => { const r = document.querySelector($1).getBoundingClientRect();"
                                         "return [r.x, r.y, r.width, r.height].map(Math.round).join() })()",
                                         selector))
            .ExtractString();
    std::vector<int> v;
    for (const std::string_view part : base::SplitStringPiece(r, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL)) {
      int n = 0;
      EXPECT_TRUE(base::StringToInt(part, &n));
      v.push_back(n);
    }
    return v.size() == 4 ? gfx::Rect(v[0], v[1], v[2], v[3]) : gfx::Rect();
  };
  const auto press = [&](content::WebContents* contents, int modifiers, const gfx::Point& at) {
    content::SimulateMouseClickAt(contents, modifiers, blink::WebMouseEvent::Button::kLeft, at);
  };
  // Kept: the same Peek (no reopen, no reload), now a clicked one that the cursor leaving the link leaves open.
  const auto expect_kept = [&](int seq) {
    EXPECT_FALSE(peek().from_hover());
    EXPECT_TRUE(multitask().has_peek());
    EXPECT_EQ(peek().seq_for_testing(), seq);
    EXPECT_EQ(peek().page()->GetLastCommittedURL(), link);
    window().CloseHoverPreviewIfLeft(gfx::Point(400, 300), gfx::Point(100, 300));
    EXPECT_TRUE(multitask().has_peek());
  };
  const auto close = [&] {
    peek().Close();
    ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  };

  // On the scrim, left of the card: kept, and the scrim's pointerdown (peek.close) never runs.
  open_preview();
  EXPECT_TRUE(content::ExecJs(
      UnderPeek(),
      "window.presses = [];"
      "addEventListener('pointerdown', (e) => window.presses.push(e.shiftKey), true);"));
  const gfx::Rect card = rect_of("[data-peek-card]");
  const gfx::Point scrim(card.x() - 20, card.CenterPoint().y());
  link_under(UnderPeek(), scrim);
  int seq = peek().seq_for_testing();
  // AppKit makes the clicked overlay the first responder before the press reaches it.
  views::WebView* const under = views::AsViewClass<views::WebView>(shell().peek_view()->children().front());
  ASSERT_TRUE(under && under->web_contents() == UnderPeek());
  under->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&] { return !peek().HasFocus(); }));
  press(UnderPeek(), blink::WebInputEvent::kShiftKey, scrim);
  expect_kept(seq);
  // The kept Peek's page has the keys back: Cmd+R, Cmd+[ and Space act on the Peek, not the tab behind it.
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().HasFocus(); }));
  EXPECT_TRUE(peek().TakesPageCommands());
  // Without Shift the scrim closes it, and that is the only press the overlay saw (input arrives in order).
  press(UnderPeek(), blink::WebInputEvent::kNoModifiers, scrim);
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  EXPECT_EQ("false", content::EvalJs(UnderPeek(), "window.presses.join()"));

  // On the card frame's top, where the summary strip sits and where every press lands before the page attaches: the
  // overlay's [data-peek-card], not the page.
  open_preview();
  const gfx::Point strip(card.CenterPoint().x(), card.y() + 20);
  link_under(UnderPeek(), strip);
  seq = peek().seq_for_testing();
  press(UnderPeek(), blink::WebInputEvent::kShiftKey, strip);
  expect_kept(seq);
  close();

  // On the rail's Open as tab over the link, still invisible for its first 108 ms: kept, no new tab.
  open_preview();
  const size_t today_rows = model().tree().Today(space()).size();
  const gfx::Point open_as_tab = rect_of("[aria-label=\"Open as tab\"]").CenterPoint();
  link_under(UnderPeek(), open_as_tab);
  seq = peek().seq_for_testing();
  press(UnderPeek(), blink::WebInputEvent::kShiftKey, open_as_tab);
  expect_kept(seq);
  EXPECT_EQ(model().tree().Today(space()).size(), today_rows);
  close();

  // On the rail's Close Peek over the link (a link by the page's right edge): it closes.
  open_preview();
  const gfx::Point rail = rect_of("[aria-label=\"Close Peek\"]").CenterPoint();
  EXPECT_FALSE(card.Contains(rail));
  link_under(UnderPeek(), rail);
  press(UnderPeek(), blink::WebInputEvent::kShiftKey, rail);
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));

  // On the page: the press and its release stay out of the Peek page.
  open_preview();
  seq = peek().seq_for_testing();
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(peek().page());
  content::WaitForHitTestData(peek().page()->GetPrimaryMainFrame());
  link_under(peek().page(), gfx::Point(10, 10));
  EXPECT_TRUE(content::ExecJs(
      peek().page(),
      "window.presses = [];"
      "for (const type of ['mousedown', 'mouseup'])"
      "  addEventListener(type, (e) => window.presses.push(e.shiftKey));"));
  press(peek().page(), blink::WebInputEvent::kShiftKey, gfx::Point(10, 10));
  expect_kept(seq);
  // A later press in the clicked Peek reaches its page as usual; the Shift press before it never did (input arrives
  // in order, so it would come first).
  press(peek().page(), blink::WebInputEvent::kNoModifiers, gfx::Point(10, 10));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(peek().page(), "window.presses.length").ExtractInt() >= 2;
  }));
  EXPECT_EQ("false,false", content::EvalJs(peek().page(), "window.presses.join()"));
  SetShiftKeyDownForTesting(-1);
}

// The cursor drifts past the link's reach while aiming, so the watch closes the hover preview, and the Shift+click
// comes right after: the preview goes at once (no 250 ms shrink over the page), so the click reaches the page and
// opens one Peek that stays.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekAShiftClickRightAfterAHoverPreviewClosesOpensOnePeekThatStays) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(page);
  content::WaitForHitTestData(page->GetPrimaryMainFrame());
  SetShiftKeyDownForTesting(1);
  CluWindowState::OnLinkHover(page, Url("multitask/target.html?same=1"));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
  WaitForPeek();
  // 13 pt right of where it opened.
  EXPECT_TRUE(window().CloseHoverPreviewIfLeft(gfx::Point(400, 300), gfx::Point(413, 300)));
  EXPECT_FALSE(multitask().has_peek());
  EXPECT_FALSE(shell().peek_shown());
  EXPECT_FALSE(peek().Surface());

  const int before = peek().seq_for_testing();
  Click(page, "same", blink::WebInputEvent::kShiftKey);
  WaitForPeek();
  const base::TimeTicks until = base::TimeTicks::Now() + base::Seconds(2);
  int closed = 0;
  while (base::TimeTicks::Now() < until) {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Milliseconds(20));
    loop.Run();
    closed += multitask().has_peek() ? 0 : 1;
  }
  EXPECT_EQ(closed, 0);
  EXPECT_EQ(peek().seq_for_testing(), before + 1);
  EXPECT_FALSE(peek().from_hover());
  EXPECT_EQ(peek().page()->GetLastCommittedURL(), Url("multitask/target.html?same=1"));
  SetShiftKeyDownForTesting(-1);
}

// The press that kept a hover preview starts a click sequence: a double-click's second press and its release stay
// out too, so the scrim does not close the Peek just kept. The next new click (click_count 1) is the user's again.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekADoubleClickOnAHoverPreviewKeepsIt) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  SetShiftKeyDownForTesting(1);
  CluWindowState::OnLinkHover(page, Url("multitask/target.html?same=1"));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
  WaitForPeek();
  const gfx::Point origin(400, 300);
  window().SetHoverPreviewOriginForTesting(origin);
  const int seq = peek().seq_for_testing();
  const auto event = [&](blink::WebInputEvent::Type type, int click_count) {
    blink::WebMouseEvent e(type, blink::WebInputEvent::kShiftKey, ui::EventTimeForNow());
    e.button = blink::WebMouseEvent::Button::kLeft;
    e.SetPositionInScreen(origin.x(), origin.y());
    e.SetPositionInWidget(origin.x(), origin.y());
    e.click_count = click_count;
    return e;
  };
  using Type = blink::WebInputEvent::Type;
  EXPECT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kChrome, event(Type::kMouseDown, 1)));
  EXPECT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kChrome, event(Type::kMouseUp, 1)));
  EXPECT_FALSE(peek().from_hover());
  // The second press may land on the page once it attached.
  EXPECT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kPage, event(Type::kMouseDown, 2)));
  EXPECT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kPage, event(Type::kMouseUp, 2)));
  EXPECT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kChrome, event(Type::kMouseDown, 3)));
  EXPECT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kChrome, event(Type::kMouseUp, 3)));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_EQ(peek().seq_for_testing(), seq);
  // A new click reaches the renderer.
  EXPECT_FALSE(peek().PreHandlePress(CluPeek::PressOn::kPage, event(Type::kMouseDown, 1)));
  EXPECT_FALSE(peek().PreHandlePress(CluPeek::PressOn::kPage, event(Type::kMouseUp, 1)));
  EXPECT_FALSE(peek().PreHandlePress(CluPeek::PressOn::kPage, event(Type::kMouseDown, 2)));
  SetShiftKeyDownForTesting(-1);
}

// A page that rewrites a link's href on mousedown (old.reddit.com's outbound links) sends the Shift+click for another
// URL than the one the hover reported. Arriving while the preview opens, from the same row, it keeps the preview; a
// later navigation to another link still replaces it.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekARewrittenLinkRacingItsHoverPreviewKeepsIt) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  SetShiftKeyDownForTesting(1);
  const auto open_preview = [&] {
    CluWindowState::OnLinkHover(page, Url("multitask/target.html?same=1"));
    ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
  };
  open_preview();
  int seq = peek().seq_for_testing();
  peek().Open(today, Url("multitask/target.html?n=rewritten"), content::Referrer());
  EXPECT_FALSE(peek().from_hover());
  EXPECT_EQ(peek().seq_for_testing(), seq);
  WaitForPeek();
  EXPECT_EQ(peek().page()->GetLastCommittedURL(), Url("multitask/target.html?same=1"));
  peek().Close();
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));

  // Past the race: another link replaces the preview.
  open_preview();
  WaitForPeek();
  base::RunLoop wait;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, wait.QuitClosure(), base::Milliseconds(kHoverPreviewRaceMs + 50));
  wait.Run();
  seq = peek().seq_for_testing();
  peek().Open(today, Url("multitask/target.html?n=2"), content::Referrer());
  EXPECT_EQ(peek().seq_for_testing(), seq + 1);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return peek().page()->GetLastCommittedURL() == Url("multitask/target.html?n=2"); }));
  SetShiftKeyDownForTesting(-1);
}

// A kept Shift press whose release never reached the Peek (Cmd+W closed it with the button still down) swallows
// nothing later: the next Peek's first click reaches its page whole.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekALostReleaseOfAKeptPressSwallowsNoLaterClick) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  SetShiftKeyDownForTesting(1);
  CluWindowState::OnLinkHover(page, Url("multitask/target.html?same=1"));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
  WaitForPeek();
  const gfx::Point origin(400, 300);
  window().SetHoverPreviewOriginForTesting(origin);
  blink::WebMouseEvent down(blink::WebInputEvent::Type::kMouseDown, blink::WebInputEvent::kShiftKey,
                            ui::EventTimeForNow());
  down.button = blink::WebMouseEvent::Button::kLeft;
  down.SetPositionInScreen(origin.x(), origin.y());
  down.click_count = 1;
  EXPECT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kPage, down));
  EXPECT_FALSE(peek().from_hover());
  // The page goes away with the button down; its release never comes.
  peek().Close();
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  SetShiftKeyDownForTesting(-1);

  Click(page, "same", blink::WebInputEvent::kShiftKey);
  WaitForPeek();
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(peek().page());
  content::WaitForHitTestData(peek().page()->GetPrimaryMainFrame());
  EXPECT_TRUE(content::ExecJs(
      peek().page(),
      "window.presses = [];"
      "for (const type of ['mousedown', 'mouseup'])"
      "  addEventListener(type, (e) => window.presses.push(e.type));"));
  content::SimulateMouseClickAt(peek().page(), blink::WebInputEvent::kNoModifiers,
                                blink::WebMouseEvent::Button::kLeft, gfx::Point(10, 10));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(peek().page(), "window.presses.length").ExtractInt() >= 2;
  }));
  EXPECT_EQ("mousedown,mouseup", content::EvalJs(peek().page(), "window.presses.join()"));
}

// Only a plain left Shift press keeps a hover preview. A right or middle button press with Shift (the page's context
// menu, Copy Link) and Control+, Command+ or Option+Shift presses reach the page as before, and the preview stays one.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekOnlyAPlainLeftShiftPressKeepsAHoverPreview) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  SetShiftKeyDownForTesting(1);
  CluWindowState::OnLinkHover(page, Url("multitask/target.html?same=1"));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
  WaitForPeek();
  const gfx::Point origin(400, 300);
  window().SetHoverPreviewOriginForTesting(origin);
  const auto down = [&](blink::WebMouseEvent::Button button, int modifiers) {
    blink::WebMouseEvent event(blink::WebInputEvent::Type::kMouseDown, modifiers, ui::EventTimeForNow());
    event.button = button;
    event.SetPositionInScreen(origin.x(), origin.y());
    event.click_count = 1;
    return event;
  };
  using Button = blink::WebMouseEvent::Button;
  for (const auto& [button, modifiers] : std::vector<std::pair<Button, int>>{
           {Button::kRight, blink::WebInputEvent::kShiftKey},
           {Button::kMiddle, blink::WebInputEvent::kShiftKey},
           {Button::kBack, blink::WebInputEvent::kShiftKey},
           {Button::kLeft, blink::WebInputEvent::kShiftKey | blink::WebInputEvent::kControlKey},
           {Button::kLeft, blink::WebInputEvent::kShiftKey | blink::WebInputEvent::kMetaKey},
           {Button::kLeft, blink::WebInputEvent::kShiftKey | blink::WebInputEvent::kAltKey},
       }) {
    EXPECT_FALSE(peek().PreHandlePress(CluPeek::PressOn::kPage, down(button, modifiers)));
    EXPECT_FALSE(peek().PreHandlePress(CluPeek::PressOn::kChrome, down(button, modifiers)));
    EXPECT_TRUE(peek().from_hover());
  }
  // Caps Lock is no key held: the plain Shift press still keeps it.
  EXPECT_TRUE(peek().PreHandlePress(
      CluPeek::PressOn::kPage,
      down(Button::kLeft, blink::WebInputEvent::kShiftKey | blink::WebInputEvent::kCapsLockOn |
                              blink::WebInputEvent::kLeftButtonDown)));
  EXPECT_FALSE(peek().from_hover());
  SetShiftKeyDownForTesting(-1);
}

// A hover preview kept before its summary came never gets the strip later: the page does not move 76 px down under
// the cursor seconds after the click. A preview left alone still shows its summary.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekAKeptHoverPreviewGetsNoLateSummary) {
  const std::string today = Open(Url("multitask/links.html"));
  content::WebContents* page = Contents(today);
  const GURL link = Url("multitask/target.html?same=1");
  SetShiftKeyDownForTesting(1);
  const auto open_preview = [&] {
    CluWindowState::OnLinkHover(page, link);
    ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
    WaitForPeek();
  };
  const gfx::Point origin(400, 300);
  blink::WebMouseEvent down(blink::WebInputEvent::Type::kMouseDown, blink::WebInputEvent::kShiftKey,
                            ui::EventTimeForNow());
  down.button = blink::WebMouseEvent::Button::kLeft;
  down.SetPositionInScreen(origin.x(), origin.y());
  down.click_count = 1;

  // Left alone: the model's answer shows in the strip and the page moves under it.
  const auto page_bounds = [&] {
    views::test::RunScheduledLayout(shell().peek_view());
    return shell().peek_view()->page_view()->bounds();
  };
  open_preview();
  const gfx::Rect card = page_bounds();
  // The page sits under the bar.
  EXPECT_EQ(card.y(), peek().card_rect().y() + CluPeek::kBarHeight);
  EXPECT_EQ(card.bottom(), peek().card_rect().bottom());
  peek().SummaryReplyForTesting().Run("A page about links.");
  EXPECT_EQ(peek().summary_for_testing(), "A page about links.");
  EXPECT_EQ(page_bounds().y(), card.y() + CluPeek::kSummaryStrip);
  peek().Close();
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));

  // Kept by the Shift+click while the model is still reading: its answer is dropped.
  open_preview();
  auto reply = peek().SummaryReplyForTesting();
  window().SetHoverPreviewOriginForTesting(origin);
  ASSERT_TRUE(peek().PreHandlePress(CluPeek::PressOn::kPage, down));
  ASSERT_FALSE(peek().from_hover());
  std::move(reply).Run("A page about links.");
  EXPECT_FALSE(peek().summary_for_testing());
  EXPECT_EQ(page_bounds(), card);
  SetShiftKeyDownForTesting(-1);
}

// A Shift+click on a target=_blank link makes a new page (AddNewContents) that the Peek adopts. When the hover preview
// of that link opened between the press and the click, the preview is kept: the same page, no second load, no replay,
// and the new page goes without a tab or window.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekAShiftClickOnABlankLinkKeepsItsHoverPreview) {
  const std::string today = Open(Url("multitask/opener.html"));
  content::WebContents* page = Contents(today);
  const size_t today_rows = model().tree().Today(space()).size();
  SetShiftKeyDownForTesting(1);
  CluWindowState::OnLinkHover(page, Url("multitask/target.html?n=blank"));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().from_hover(); }));
  WaitForPeek();
  content::WebContents* const preview = peek().page();
  const int seq = peek().seq_for_testing();
  NavigationCounter loads(preview);

  // The click reached the tab's page under the preview (mouse capture).
  Click(page, "blank", blink::WebInputEvent::kShiftKey);
  ASSERT_TRUE(base::test::RunUntil([&] { return !peek().from_hover(); }));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_EQ(peek().page(), preview);
  EXPECT_EQ(peek().seq_for_testing(), seq);
  EXPECT_EQ(peek().page()->GetLastCommittedURL(), Url("multitask/target.html?n=blank"));
  // Let a stray load or insert show up before counting.
  base::RunLoop settle;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(FROM_HERE, settle.QuitClosure(),
                                                                  base::Milliseconds(500));
  settle.Run();
  EXPECT_EQ(loads.count(), 0);
  EXPECT_EQ(peek().page(), preview);
  EXPECT_EQ(model().tree().Today(space()).size(), today_rows);
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), 1u);
  SetShiftKeyDownForTesting(-1);
}

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekEscTheScrimAndATabSwitchClose) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  // Esc in the Peek page.
  PressKey(peek().page(), ui::DomKey::ESCAPE, ui::DomCode::ESCAPE,
           ui::VKEY_ESCAPE, blink::WebInputEvent::kNoModifiers);
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  EXPECT_TRUE(WindowState().Find("peek")->is_none());
  // A click on the scrim (the under-peek overlay sends peek.scrimClose).
  Click(Contents(pinned), "cross");
  WaitForPeek();
  WaitForSelector(UnderPeek(), "[data-peek-scrim]");
  EXPECT_TRUE(content::ExecJs(
      UnderPeek(),
      "document.querySelector('[data-peek-scrim]').dispatchEvent("
      "new PointerEvent('pointerdown', {bubbles: true}))"));
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  // Switching tabs closes it too.
  Click(Contents(pinned), "cross");
  WaitForPeek();
  Open(Url("tabs/a.html"));
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
  // Cmd+W with a Peek open closes the Peek, not the tab.
  ASSERT_TRUE(window().ActivateRow(pinned));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  EXPECT_TRUE(window().RunCommand("tabs.close"));
  EXPECT_FALSE(multitask().has_peek());
  EXPECT_TRUE(Contents(pinned));
}

// The Peek page gets Esc first. Its own dialog closes, a page that keeps
// the key keeps the Peek, and a quick second Esc closes the Peek all the same.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekEscReachesThePageFirst) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  PeekWithFocus(pinned, Url("multitask/target.html"));
  content::WebContents* page = peek().page();
  const auto esc = [&] {
    PressKey(page, ui::DomKey::ESCAPE, ui::DomCode::ESCAPE, ui::VKEY_ESCAPE,
             blink::WebInputEvent::kNoModifiers);
  };
  const auto wait = [](base::TimeDelta delay) {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), delay);
    loop.Run();
  };

  // The page's own <dialog> closes, and the Peek stays.
  ASSERT_TRUE(content::ExecJs(
      page,
      "const d = document.createElement('dialog'); d.id = 'd';"
      "document.body.append(d); d.showModal();"
      "new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))"));
  esc();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(page, "!document.getElementById('d').open")
        .ExtractBool();
  }));
  wait(base::Milliseconds(kPeekEscAgainMs + 200));
  ASSERT_TRUE(multitask().has_peek());

  // The page keeps the key for its lightbox: it counts the press and the Peek stays.
  ASSERT_TRUE(content::ExecJs(
      page,
      "window.escs = 0; addEventListener('keydown', (e) => {"
      "  if (e.key === 'Escape') { window.escs++; e.preventDefault(); } });"));
  esc();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return content::EvalJs(page, "window.escs").ExtractInt() == 1; }));
  wait(base::Milliseconds(200));
  ASSERT_TRUE(multitask().has_peek());
  // The second one, right after, closes the Peek.
  esc();
  EXPECT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
}

// A link's hover preview closes when another overlay (here the theme editor) opens; a Peek the
// user clicked open stays.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekAHoverPreviewYieldsToAnotherOverlay) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  EXPECT_FALSE(peek().from_hover());
  window().OpenThemePicker(space(), std::nullopt);
  EXPECT_TRUE(multitask().has_peek());

  // The theme editor opening again (it replaces itself) closes a hover preview.
  peek().Summarize();
  EXPECT_TRUE(peek().from_hover());
  window().OpenThemePicker(space(), std::nullopt);
  EXPECT_FALSE(multitask().has_peek());
}

// A link's hover preview closes when the pointer leaves the link; a Peek the user clicked open stays.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekAHoverPreviewClosesWhenThePointerLeavesTheLink) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  EXPECT_FALSE(peek().from_hover());
  const gfx::Point link(400, 300);
  window().CloseHoverPreviewIfLeft(link, gfx::Point(100, 300));
  EXPECT_TRUE(multitask().has_peek());

  peek().Summarize();
  EXPECT_TRUE(peek().from_hover());
  EXPECT_FALSE(window().CloseHoverPreviewIfLeft(link, gfx::Point(408, 305)));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_TRUE(window().CloseHoverPreviewIfLeft(link, gfx::Point(100, 300)));
  EXPECT_FALSE(multitask().has_peek());
}

// Opening the command bar (Cmd+T) closes any open Peek, a clicked one too, so the bar shows alone.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekClosesWhenTheCommandBarOpens) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  EXPECT_FALSE(peek().from_hover());
  window().OpenCommandBar(CommandBarMode::kNewTab);
  EXPECT_TRUE(window().command_session().has_value());
  EXPECT_FALSE(multitask().has_peek());
  window().CloseCommandBar();
}

// The URL pill shows the Peek's host: a click on it (edit-url) edits the Peek's URL, and Enter loads in a Peek over the
// same row, never in the tab under it.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekEditUrlEditsThePeeksUrl) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  const GURL under = Contents(pinned)->GetLastCommittedURL();
  Click(Contents(pinned), "cross");
  WaitForPeek();
  const GURL peeked = peek().page()->GetVisibleURL();
  ASSERT_NE(peeked, under);
  window().OpenCommandBar(CommandBarMode::kEditUrl);
  ASSERT_TRUE(window().command_session().has_value());
  EXPECT_EQ(window().command_session()->mode, "edit-url");
  EXPECT_EQ(window().command_session()->initial_text, peeked.spec());
  EXPECT_FALSE(window().command_session()->target_tab_id.has_value());

  CluCommandHandler handler(window().GetWeakPtr(), browser()->GetProfile());
  const GURL next = Url("multitask/links.html?typed");
  CallFuture done;
  handler.Execute(
      mojom::CommandExecuteInput::New(
          window().command_session()->session_id,
          mojom::CommandResult::NewNavigate(
              mojom::CommandResultNavigate::New("navigate", next.spec())),
          mojom::CommandExecuteInputDisposition::kDefault, ""),
      done.GetCallback());
  ASSERT_TRUE(IsOk(done.Get()));
  WaitForPeek();
  EXPECT_EQ(peek().source_row_id(), pinned);
  EXPECT_EQ(peek().page()->GetVisibleURL(), next);
  EXPECT_EQ(Contents(pinned)->GetLastCommittedURL(), under);
}

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekOpenAsTabKeepsThePageWithoutAReload) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  content::WebContents* page = peek().page();
  // A second page in the Peek, so the history is worth keeping.
  content::TestNavigationObserver next(page);
  ASSERT_TRUE(content::ExecJs(page, "document.getElementById('next').click()"));
  next.Wait();
  const int entries = page->GetController().GetEntryCount();
  const std::string loads =
      content::EvalJs(page, "sessionStorage.getItem('loads')").ExtractString();
  NavigationCounter navigations(page);

  // Cmd+Shift+O, through Chromium's menu command as the key arrives.
  const CommandSpec* expand = FindCommand("peek.expand");
  ASSERT_TRUE(expand);
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), MenuTagFor(*expand)));
  ASSERT_FALSE(multitask().has_peek());

  // The same WebContents is the new top Today row, selected; nothing reloaded,
  // the history came along.
  const std::string row = window().ActiveRowId();
  EXPECT_EQ(Contents(row), page);
  EXPECT_EQ(model().tree().Today(space()).front(), row);
  EXPECT_EQ(navigations.count(), 0);
  EXPECT_EQ(page->GetController().GetEntryCount(), entries);
  EXPECT_EQ(
      loads,
      content::EvalJs(page, "sessionStorage.getItem('loads')").ExtractString());
}

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekOpenInSplitMakesTwoPanes) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  content::WebContents* page = peek().page();
  CluPeekHandler handler(window().GetWeakPtr());
  CallFuture split;
  handler.ToSplit(split.GetCallback());
  ASSERT_TRUE(IsOk(split.Get()));
  EXPECT_FALSE(multitask().has_peek());
  const SplitRow* made = model().SplitOf(pinned);
  ASSERT_TRUE(made);
  ASSERT_EQ(made->tab_ids.size(), 2u);
  EXPECT_EQ(Contents(made->tab_ids[1]), page);
  EXPECT_EQ(StripSplitOf(pinned).size(), 2u);
  EXPECT_TRUE(PaneView()->IsInSplitView());
}

// A Peek opened from a pane joins its split while there is room.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekOpenInSplitJoinsTheSourcesSplit) {
  const std::string other = Open(Url("tabs/a.html"));
  const std::string source = Open(Url("multitask/links.html"));
  ASSERT_TRUE(multitask().CreateSplit({source, other}, SplitDir::kRow, source).has_value());
  peek().Open(source, Url("multitask/target.html"), content::Referrer());
  WaitForPeek();
  content::WebContents* page = peek().page();
  EXPECT_TRUE(peek().ToSplit());
  EXPECT_FALSE(multitask().has_peek());
  const SplitRow* made = model().SplitOf(source);
  ASSERT_TRUE(made);
  ASSERT_EQ(made->tab_ids.size(), 3u);
  // Right of the pane that opened it.
  EXPECT_EQ(made->tab_ids[0], source);
  EXPECT_EQ(Contents(made->tab_ids[1]), page);
  EXPECT_EQ(made->tab_ids[2], other);
}

// A sign-in popup from a Peek stays a popup window and can answer the
// Peek page through window.opener.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekASignInPopupKeepsThePeek) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  const size_t rows = model().tree().Today(space()).size();
  peek().Open(pinned, Url("multitask/opener.html"), content::Referrer());
  WaitForPeek();
  content::WebContents* page = peek().page();
  ASSERT_TRUE(content::ExecJs(
      page, "addEventListener('message', (e) => { window.answer = e.data; })"));
  content::WebContentsAddedObserver added;
  Click(page, "popup");
  content::WebContents* popup = added.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(popup));
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_EQ(peek().page(), page);
  EXPECT_EQ(model().tree().Today(space()).size(), rows);
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), 2u);
  ASSERT_TRUE(content::ExecJs(popup, "window.opener.postMessage('signed in', '*')"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(page, "window.answer || ''").ExtractString() ==
           "signed in";
  }));
}

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekTheUnderPeekLayerStaysUnderToastsAndPrompts) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  Click(Contents(pinned), "cross");
  WaitForPeek();
  // The Peek layer is a view of the window; toasts and prompts are child
  // widgets over the window, so they show above it and the Peek stays.
  window().ShowToast("Copied URL", std::nullopt, base::Seconds(5));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return shell().IsPassiveVisible(0); }));
  window().OpenPrompt("pinned-url", base::DictValue());
  EXPECT_TRUE(shell().IsOverlayVisible());
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_TRUE(shell().peek_shown());
  EXPECT_FALSE(WindowState().Find("peek")->is_none());
  // The under-peek surface renders in its own layer, never the top one.
  WaitForSelector(UnderPeek(),
                  "[data-surface=\"peek\"][data-layer=\"under-peek\"]");
  EXPECT_EQ(false, content::EvalJs(
                       shell().overlay_contents(),
                       "!!document.querySelector('[data-surface=\"peek\"]')"));
}

IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekPageCommandsActOnThePeekWhenItHasFocus) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  content::WebContents* source = Contents(pinned);
  Click(source, "cross");
  WaitForPeek();
  NavigationCounter under(source);
  // Cmd+R in the Peek page reloads the Peek, not the pinned tab under it.
  content::TestNavigationObserver reloaded(peek().page());
  PressKey(peek().page(), ui::DomKey::FromCharacter('r'), ui::DomCode::US_R,
           ui::VKEY_R, blink::WebInputEvent::kMetaKey);
  reloaded.Wait();
  EXPECT_EQ(under.count(), 0);
  EXPECT_TRUE(multitask().has_peek());
  // From the menu, nav.reload acts on the Peek while it has focus.
  if (peek().HasFocus()) {
    content::TestNavigationObserver again(peek().page());
    EXPECT_TRUE(window().RunCommand("nav.reload"));
    again.Wait();
    EXPECT_EQ(under.count(), 0);
  }
}

// Chromium's own menu items for page commands,
// picked with the mouse, act on a focused Peek, and so does their enabled state:
// the History menu offers Back for the Peek's history, not the tab's.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekMenuBackForwardAndReloadActOnTheFocusedPeek) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  content::WebContents* source = Contents(pinned);
  ASSERT_FALSE(source->GetController().CanGoBack());
  PeekWithFocus(pinned, Url("multitask/target.html?n=1", "localhost"));
  peek().Open(pinned, Url("multitask/target.html?n=2", "localhost"),
              content::Referrer());
  ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().attached_for_testing(); }));
  shell().peek_view()->page_view()->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().TakesPageCommands(); }));
  ASSERT_TRUE(peek().page()->GetController().CanGoBack());
  NavigationCounter under(source);

  // The menu validates Back against the Peek, which has history; the tab under
  // it has none.
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_BACK));
  EXPECT_FALSE(chrome::IsCommandEnabled(browser(), IDC_FORWARD));
  {
    content::TestNavigationObserver back(peek().page());
    chrome::ExecuteCommand(browser(), IDC_BACK);
    back.Wait();
  }
  EXPECT_EQ(peek().page()->GetLastCommittedURL().query(), "n=1");
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_FORWARD));
  {
    content::TestNavigationObserver forward(peek().page());
    chrome::ExecuteCommand(browser(), IDC_FORWARD);
    forward.Wait();
  }
  EXPECT_EQ(peek().page()->GetLastCommittedURL().query(), "n=2");
  {
    content::TestNavigationObserver reloaded(peek().page());
    chrome::ExecuteCommand(browser(), IDC_RELOAD);
    reloaded.Wait();
  }
  EXPECT_EQ(under.count(), 0);
  EXPECT_TRUE(multitask().has_peek());

  // Once the Peek closes, the items follow the tab again.
  peek().Close();
  EXPECT_FALSE(chrome::IsCommandEnabled(browser(), IDC_BACK));
  content::TestNavigationObserver tab_reloaded(source);
  chrome::ExecuteCommand(browser(), IDC_RELOAD);
  tab_reloaded.Wait();
  EXPECT_EQ(under.count(), 1);
}

// Cmd+F and Chromium's find bar search the Peek
// page; closing the Peek hands the bar back to the tab.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekFindSearchesThePeekPage) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  content::WebContents* source = Contents(pinned);
  PeekWithFocus(pinned, Url("multitask/target.html?n=1", "localhost"));

  chrome::ExecuteCommand(browser(), IDC_FIND);
  EXPECT_EQ(Find().web_contents(), peek().page());
  EXPECT_TRUE(Find().find_bar()->IsFindBarVisible());
  EXPECT_TRUE(find_in_page::FindTabHelper::FromWebContents(peek().page())
                  ->find_ui_active());
  EXPECT_FALSE(
      find_in_page::FindTabHelper::FromWebContents(source)->find_ui_active());
  // The find bar's own text field has focus now; Find Next still goes to the
  // Peek.
  EXPECT_TRUE(peek().TakesPageCommands());
  chrome::ExecuteCommand(browser(), IDC_FIND_NEXT);
  EXPECT_EQ(Find().web_contents(), peek().page());

  // Closing the Peek ends its find session and gives the bar back to the tab.
  peek().Close();
  EXPECT_EQ(Find().web_contents(), source);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !Find().find_bar()->IsFindBarVisible(); }));
  // Cmd+F on the tab now finds in the tab.
  chrome::ExecuteCommand(browser(), IDC_FIND);
  EXPECT_EQ(Find().web_contents(), source);
  EXPECT_TRUE(
      find_in_page::FindTabHelper::FromWebContents(source)->find_ui_active());
}

// Cmd+plus, Cmd+minus and Cmd+0 zoom the Peek
// page (another host than the tab, so Chromium's per-host zoom keeps the tab
// at 100%).
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest, CluPeekZoomZoomsThePeekPage) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  content::WebContents* source = Contents(pinned);
  PeekWithFocus(pinned, Url("multitask/target.html?n=1", "localhost"));
  zoom::ZoomController* zoom =
      zoom::ZoomController::FromWebContents(peek().page());
  ASSERT_TRUE(zoom);
  const int tab_percent =
      zoom::ZoomController::FromWebContents(source)->GetZoomPercent();

  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_ZOOM_PLUS));
  chrome::ExecuteCommand(browser(), IDC_ZOOM_PLUS);
  ASSERT_TRUE(base::test::RunUntil([&] { return zoom->GetZoomPercent() > 100; }));
  EXPECT_EQ(zoom::ZoomController::FromWebContents(source)->GetZoomPercent(),
            tab_percent);
  // Through Clu's own command path too (the key table, the command bar).
  EXPECT_TRUE(window().RunCommand("zoom.out"));
  ASSERT_TRUE(base::test::RunUntil([&] { return zoom->GetZoomPercent() == 100; }));
  chrome::ExecuteCommand(browser(), IDC_ZOOM_MINUS);
  ASSERT_TRUE(base::test::RunUntil([&] { return zoom->GetZoomPercent() < 100; }));
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_ZOOM_NORMAL));
  chrome::ExecuteCommand(browser(), IDC_ZOOM_NORMAL);
  ASSERT_TRUE(base::test::RunUntil([&] { return zoom->GetZoomPercent() == 100; }));
  EXPECT_EQ(zoom::ZoomController::FromWebContents(source)->GetZoomPercent(),
            tab_percent);
}

// A site in a Peek asks for a permission with
// Chromium's prompt, on the window, and the answer is stored for the site.
IN_PROC_BROWSER_TEST_F(CluPeekBrowserTest,
                       CluPeekShowsPermissionPromptsAndStoresTheAnswer) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  const GURL url = Url("capabilities/permissions.html", "localhost");
  PeekWithFocus(pinned, url);
  content::WebContents* page = peek().page();
  permissions::PermissionRequestManager* requests =
      permissions::PermissionRequestManager::FromWebContents(page);
  ASSERT_TRUE(requests);
  HostContentSettingsMap* map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  EXPECT_EQ(map->GetContentSetting(url, url, ContentSettingsType::NOTIFICATIONS),
            CONTENT_SETTING_ASK);

  permissions::PermissionRequestObserver observer(page);
  ASSERT_TRUE(content::ExecJs(
      page, "window.answer = Notification.requestPermission()",
      content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  if (!requests->IsRequestInProgress()) {
    observer.Wait();
  }
  // The prompt is Chromium's bubble, made for a page with no tab.
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* prompt =
        test::PermissionRequestManagerTestApi(requests).GetPromptWindow();
    return prompt && prompt->IsVisible();
  }));
  EXPECT_TRUE(observer.request_shown());
  requests->Accept(PromptOptions(std::monostate()));
  EXPECT_EQ("granted", content::EvalJs(page, "window.answer"));
  EXPECT_EQ(map->GetContentSetting(url, url, ContentSettingsType::NOTIFICATIONS),
            CONTENT_SETTING_ALLOW);

  // Open as tab keeps the page and its prompt machinery: the tab's own
  // embedding context replaces the Peek's without a CHECK.
  const std::optional<std::string> row = peek().Expand();
  ASSERT_TRUE(row.has_value());
  EXPECT_EQ(Contents(*row), page);
  EXPECT_EQ(permissions::PermissionRequestManager::FromWebContents(page),
            requests);
  EXPECT_EQ("granted",
            content::EvalJs(page, "navigator.permissions.query({name: "
                                  "'notifications'}).then(s => s.state)"));
}

// A page in a Peek gets the mic, speakers and camera a tab gets, through Chromium's prompt.
class CluPeekMediaBrowserTest : public CluPeekBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    CluPeekBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kUseFakeDeviceForMediaStream);
  }

  // The devices of `kind` the page lists with a label and an id, which it only gets once it may capture.
  int Listed(content::WebContents* page, const std::string& kind) {
    return content::EvalJs(
               page, content::JsReplace(
                         "navigator.mediaDevices.enumerateDevices().then((list) => list.filter((d) => "
                         "d.kind === $1 && d.label && d.deviceId).length)",
                         kind))
        .ExtractInt();
  }

  void AllowCameraAndMic(const GURL& url) {
    HostContentSettingsMap* map =
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
    for (ContentSettingsType type : {ContentSettingsType::MEDIASTREAM_MIC,
                                     ContentSettingsType::MEDIASTREAM_CAMERA}) {
      map->SetContentSettingDefaultScope(url, url, type, CONTENT_SETTING_ALLOW);
    }
  }

  // A hover preview of `url`, a site already allowed the camera and mic, whose page has asked for both.
  content::WebContents* PreviewAsking(const GURL& url) {
    AllowCameraAndMic(url);
    peek().Open(OpenPinned(Url("multitask/links.html")), url,
                content::Referrer());
    WaitForPeek();
    peek().Summarize();
    EXPECT_TRUE(peek().from_hover());
    content::WebContents* page = peek().page();
    EXPECT_TRUE(content::ExecJs(
        page,
        "window.settled = false;"
        "window.answer = window.askMedia().then((r) => { window.settled = true; return r })",
        content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
    return page;
  }

  // Long enough for a request nothing holds to reach the page.
  void ExpectStillHeld(content::WebContents* page) {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Seconds(1));
    loop.Run();
    EXPECT_EQ(false, content::EvalJs(page, "window.settled"));
  }

  static constexpr char kAnsweredKinds[] =
      "window.answer.then((r) => (r.kinds || [r.name]).join())";
};

IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekListsDevicesAndAsksForTheCameraAndMic) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  const GURL url = Url("capabilities/permissions.html", "localhost");
  PeekWithFocus(pinned, url);
  content::WebContents* page = peek().page();
  permissions::PermissionRequestManager* requests =
      permissions::PermissionRequestManager::FromWebContents(page);
  ASSERT_TRUE(requests);

  permissions::PermissionRequestObserver observer(page);
  ASSERT_TRUE(content::ExecJs(page, "window.answer = window.askMedia()",
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  if (!requests->IsRequestInProgress()) {
    observer.Wait();
  }
  ASSERT_TRUE(base::test::RunUntil([&] {
    views::Widget* prompt =
        test::PermissionRequestManagerTestApi(requests).GetPromptWindow();
    return prompt && prompt->IsVisible();
  }));
  EXPECT_TRUE(observer.request_shown());
  requests->Accept(PromptOptions(std::monostate()));
  EXPECT_EQ("audio,video", content::EvalJs(page, kAnsweredKinds));

  EXPECT_GE(Listed(page, "audioinput"), 1);
  EXPECT_GE(Listed(page, "audiooutput"), 1);
  EXPECT_GE(Listed(page, "videoinput"), 1);
  HostContentSettingsMap* map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  EXPECT_EQ(map->GetContentSetting(url, url, ContentSettingsType::MEDIASTREAM_MIC),
            CONTENT_SETTING_ALLOW);
  EXPECT_EQ(map->GetContentSetting(url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ALLOW);
}

// A live call survives Open as tab, and closing a Peek that is capturing ends it cleanly.
IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekCaptureOutlivesOpenAsTabAndEndsWithClose) {
  const std::string pinned = OpenPinned(Url("multitask/links.html"));
  const GURL url = Url("capabilities/permissions.html", "localhost");
  AllowCameraAndMic(url);
  constexpr char kCapture[] =
      "navigator.mediaDevices.getUserMedia({audio: true, video: true}).then((s) => { window.stream = s; return "
      "s.getTracks().length })";
  constexpr char kLive[] = "window.stream.getTracks().every((t) => t.readyState === 'live')";

  PeekWithFocus(pinned, url);
  content::WebContents* page = peek().page();
  EXPECT_EQ(2, content::EvalJs(page, kCapture));
  ASSERT_TRUE(peek().Expand().has_value());
  EXPECT_EQ(true, content::EvalJs(page, kLive));

  ASSERT_TRUE(window().ActivateRow(pinned));
  PeekWithFocus(pinned, url);
  EXPECT_EQ(2, content::EvalJs(peek().page(), kCapture));
  peek().Close();
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));
}

// Holding Shift over a link must not start a camera the site was allowed before: the click that keeps the preview does.
IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekAHoverPreviewHoldsTheCameraUntilItIsKept) {
  content::WebContents* page =
      PreviewAsking(Url("capabilities/permissions.html", "localhost"));
  ExpectStillHeld(page);
  peek().Keep();
  EXPECT_EQ("audio,video", content::EvalJs(page, kAnsweredKinds));
}

IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekOpenAsTabAsksForWhatAHoverPreviewHeld) {
  content::WebContents* page =
      PreviewAsking(Url("capabilities/permissions.html", "localhost"));
  ExpectStillHeld(page);
  ASSERT_TRUE(peek().Expand().has_value());
  EXPECT_EQ("audio,video", content::EvalJs(page, kAnsweredKinds));
}

// A preview's page that opens a window by itself would get a tab outside the hold, where
// a site allowed the camera before starts it with no click. The same script opens the tab once the preview is kept.
IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekAHoverPreviewOpensNoWindowWithoutAClick) {
  const GURL url = Url("capabilities/permissions.html", "localhost");
  AllowCameraAndMic(url);
  peek().Open(OpenPinned(Url("multitask/links.html")), url,
              content::Referrer());
  WaitForPeek();
  peek().Summarize();
  ASSERT_TRUE(peek().from_hover());
  content::WebContents* page = peek().page();
  const size_t today_rows = model().tree().Today(space()).size();
  // From a timer, so the script's answer arrives before a kept Peek closes with its page.
  constexpr char kOpen[] = "setTimeout(() => window.open(location.href)); true";

  EXPECT_EQ(true, content::EvalJs(page, kOpen,
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  content::OpenURLParams params(url, content::Referrer(),
                                WindowOpenDisposition::kNewForegroundTab,
                                ui::PAGE_TRANSITION_LINK,
                                /*is_renderer_initiated=*/true);
  ASSERT_FALSE(params.user_gesture);
  EXPECT_EQ(peek().OpenURLFromTab(page, params, base::DoNothing()), nullptr);
  base::RunLoop settle;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, settle.QuitClosure(), base::Seconds(1));
  settle.Run();
  EXPECT_EQ(model().tree().Today(space()).size(), today_rows);
  EXPECT_TRUE(multitask().has_peek());
  EXPECT_TRUE(peek().from_hover());
  EXPECT_EQ(peek().page(), page);

  // A kept Peek opens the page's windows after a click; without one the pop-up is held back, as in a tab.
  peek().Keep();
  EXPECT_EQ(true, content::EvalJs(page, kOpen));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return model().tree().Today(space()).size() == today_rows + 1 &&
           !multitask().has_peek();
  }));
}

// A key press gives the preview's page a user activation but does not keep the preview, so the window it opens with
// that activation would still start outside the hold.
IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekAKeyPressInAHoverPreviewOpensNoWindow) {
  const GURL url = Url("capabilities/permissions.html", "localhost");
  AllowCameraAndMic(url);
  PeekWithFocus(OpenPinned(Url("multitask/links.html")), url);
  peek().Summarize();
  ASSERT_TRUE(peek().from_hover());
  content::WebContents* page = peek().page();
  const size_t today_rows = model().tree().Today(space()).size();
  // From a timer, so the script's answer arrives before a Peek that opened the window closes with its page.
  ASSERT_TRUE(content::ExecJs(
      page,
      "window.pressed = new Promise((resolve) => addEventListener('keydown', () => {"
      "  resolve(true);"
      "  setTimeout(() => {"
      "    window.activeAtOpen = navigator.userActivation.isActive;"
      "    window.open(location.href);"
      "  }, 200);"
      "}, {once: true}))",
      content::EXECUTE_SCRIPT_NO_USER_GESTURE |
          content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));

  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(page);
  PressKey(page, ui::DomKey::FromCharacter(' '), ui::DomCode::SPACE,
           ui::VKEY_SPACE, blink::WebInputEvent::kNoModifiers);
  EXPECT_EQ(true, content::EvalJs(page, "window.pressed",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  base::RunLoop settle;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, settle.QuitClosure(), base::Seconds(1));
  settle.Run();

  EXPECT_EQ(model().tree().Today(space()).size(), today_rows);
  ASSERT_TRUE(multitask().has_peek());
  EXPECT_TRUE(peek().from_hover());
  EXPECT_EQ(peek().page(), page);
  EXPECT_EQ(true, content::EvalJs(page, "window.activeAtOpen",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));
}

// A Cmd+click is the page's to report, so a preview refuses it. The context menu's Open Link in New Tab comes from the
// browser, no page can claim it, and it is the user's own choice.
IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekAHoverPreviewOpensATabOnlyFromTheContextMenu) {
  const GURL url = Url("capabilities/permissions.html", "localhost");
  peek().Open(OpenPinned(Url("multitask/links.html")), url,
              content::Referrer());
  WaitForPeek();
  peek().Summarize();
  ASSERT_TRUE(peek().from_hover());
  content::WebContents* page = peek().page();
  const size_t today_rows = model().tree().Today(space()).size();

  content::OpenURLParams from_page(url, content::Referrer(),
                                   WindowOpenDisposition::kNewBackgroundTab,
                                   ui::PAGE_TRANSITION_LINK,
                                   /*is_renderer_initiated=*/true);
  from_page.user_gesture = true;
  EXPECT_EQ(peek().OpenURLFromTab(page, from_page, base::DoNothing()), nullptr);
  EXPECT_EQ(model().tree().Today(space()).size(), today_rows);
  ASSERT_TRUE(multitask().has_peek());
  EXPECT_TRUE(peek().from_hover());

  EXPECT_EQ(peek().OpenURLFromTab(
                page,
                content::OpenURLParams::CreateBrowserInitiated(
                    url, WindowOpenDisposition::kNewBackgroundTab,
                    ui::PAGE_TRANSITION_LINK, content::Referrer(),
                    /*started_from_context_menu=*/true),
                base::DoNothing()),
            nullptr);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return model().tree().Today(space()).size() == today_rows + 1 &&
           !multitask().has_peek();
  }));
}

// The page that held the request goes with the preview, and the next Peek starts clean.
IN_PROC_BROWSER_TEST_F(CluPeekMediaBrowserTest,
                       CluPeekClosingAHoverPreviewDropsWhatItHeld) {
  const GURL url = Url("capabilities/permissions.html", "localhost");
  content::WebContents* page = PreviewAsking(url);
  ExpectStillHeld(page);
  peek().CloseNow();
  ASSERT_TRUE(base::test::RunUntil([&] { return !multitask().has_peek(); }));

  peek().Open(OpenPinned(Url("multitask/links.html?again")), url,
              content::Referrer());
  WaitForPeek();
  EXPECT_EQ("audio,video",
            content::EvalJs(peek().page(), "window.askMedia().then((r) => (r.kinds || [r.name]).join())"));
}

}  // namespace
}  // namespace clu
