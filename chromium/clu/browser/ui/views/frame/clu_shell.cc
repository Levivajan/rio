// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/views/frame/clu_shell.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/string_escape.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "cc/paint/paint_flags.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_resize_area.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "clu/browser/commands/clu_command_routes.h"
#include "clu/browser/commands/clu_shortcuts.h"
#include "clu/browser/commands/command_table.h"
#include "clu/browser/multitask/clu_mini_rules.h"
#include "clu/browser/ui/views/frame/clu_anchor_view.h"
#include "clu/browser/ui/views/frame/clu_look.h"
#include "clu/browser/ui/views/frame/clu_peek_view.h"
#include "clu/browser/ui/views/frame/clu_key_equivalent.h"
#include "clu/browser/ui/views/frame/clu_layout.h"
#include "clu/browser/ui/views/frame/clu_live_preview.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/views/frame/clu_ui_zoom.h"
#include "clu/common/clu_urls.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/page_type.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/base_window.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_animation_observer.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animation_element.h"
#include "ui/compositor/layer_animator.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/gfx/animation/tween.h"
#include "ui/content_accelerators/accelerator_util.h"
#include "ui/events/blink/web_input_event.h"
#include "ui/events/event.h"
#include "ui/events/event_handler.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/draggable_region.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/background.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/controls/resize_area.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace clu {

namespace {

CluShell::ClientFactory g_client_factory = nullptr;

// ScopedCreatingMiniWindow nesting depth.
int g_creating_mini = 0;
int g_creating_blank = 0;

int64_t NowMs() {
  return base::Time::Now().InMillisecondsSinceUnixEpoch();
}

double NowMsF() {
  return base::Time::Now().InMillisecondsFSinceUnixEpochIgnoringNull();
}

// A tween whose frames never come lands this long after its end.
constexpr base::TimeDelta kTweenLandSlack = base::Milliseconds(100);

// Commands a held key repeats: the ones that step through something.
bool IsRepeatableCommand(std::string_view id) {
  static constexpr std::string_view kRepeatable[] = {
      "tabs.next",   "tabs.prev",   "archive.mruNext", "archive.mruPrev",
      "spaces.next", "spaces.prev", "nav.back",        "nav.forward",
      "zoom.in",     "zoom.out",    "find.next",       "find.prev",
  };
  return std::ranges::find(kRepeatable, id) != std::end(kRepeatable);
}

// Clu's own WebContents load only their own WebUI; the shell routes a fresh document to the bridge through the
// embedding context, which is how the WebUI controllers find this window. Rio's UI never zooms (CluUiZoomLock).
void LoadCluWebUi(views::WebView* view,
                  BrowserWindowInterface* browser,
                  content::WebContentsDelegate* delegate,
                  const char* url) {
  content::WebContents* contents = view->GetWebContents();
  contents->SetDelegate(delegate);
  webui::SetBrowserWindowInterface(contents, browser);
  CluUiZoomLock::Lock(contents);
  view->LoadInitialURL(GURL(url));
}

// The frame WebUI's view. When the focused view stops taking focus (the page's renderer crashed, so Chromium shows its
// crash card and the page view refuses focus), views moves focus on as if Tab were pressed, and the frame's first
// button would take it with a keyboard focus ring and its tooltip. The frame takes that focus as a document
// with nothing chosen, as a click on its background would; a real Tab still walks its buttons.
// Two-finger scrolls over the frame's app-region: drag areas (the sidebar's empty space and the bottom bar's gaps)
// never reach the frame's renderer: BridgedContentView hands them to the root view as ui::ScrollEvents, so a swipe
// there switched no space and slid no Library in. This hands them on to the frame document as wheels, the
// way its own view sends the rest. Each goes without a phase: Mac scroll events carry only part of theirs, and the
// swipe reducer reads momentum from the delta curve (swipeReducer.ts).
class CluFrameWheelForwarder : public ui::EventHandler {
 public:
  explicit CluFrameWheelForwarder(views::WebView* view) : view_(view) {}

  void OnScrollEvent(ui::ScrollEvent* event) override {
    if (event->type() != ui::EventType::kScroll ||
        (event->x_offset() == 0 && event->y_offset() == 0)) {
      return;
    }
    content::WebContents* contents = view_->GetWebContents();
    content::RenderWidgetHostView* host_view =
        contents ? contents->GetRenderWidgetHostView() : nullptr;
    if (!host_view || !host_view->GetRenderWidgetHost()) {
      return;
    }
    gfx::Point at = gfx::ToFlooredPoint(event->root_location_f());
    views::View::ConvertPointFromWidget(view_, &at);
    blink::WebMouseWheelEvent wheel = ui::MakeWebMouseWheelEvent(*event);
    wheel.phase = blink::WebMouseWheelEvent::kPhaseNone;
    wheel.momentum_phase = blink::WebMouseWheelEvent::kPhaseNone;
    wheel.SetPositionInWidget(at.x(), at.y());
    host_view->GetRenderWidgetHost()->ForwardWheelEvent(wheel);
    event->SetHandled();
  }

 private:
  const raw_ptr<views::WebView> view_;
};

class CluFrameWebView : public views::WebView {
  METADATA_HEADER(CluFrameWebView, views::WebView)

 public:
  explicit CluFrameWebView(content::BrowserContext* browser_context)
      : views::WebView(browser_context), wheels_(this) {
    AddPreTargetHandler(&wheels_);
  }
  ~CluFrameWebView() override { RemovePreTargetHandler(&wheels_); }

 protected:
  void AboutToRequestFocusFromTabTraversal(bool reverse) override {
    views::FocusManager* focus = GetFocusManager();
    views::View* from = focus ? focus->GetFocusedView() : nullptr;
    if (from && from != this && !from->IsFocusable()) {
      return;
    }
    views::WebView::AboutToRequestFocusFromTabTraversal(reverse);
  }

 private:
  CluFrameWheelForwarder wheels_;
};

BEGIN_METADATA(CluFrameWebView)
END_METADATA

// A two-pane split's gap is Chromium's MultiContentsResizeArea, whose
// own 4 x 24 handle shows only on hover or focus. This background paints the
// pill the frame draws for 3 and 4 panes there instead, at rest and unchanged
// on hover, in the frame's chrome set (`chrome`, shell.setChrome), else the
// window's color mode.
class CluSplitHandleBackground : public views::Background {
 public:
  explicit CluSplitHandleBackground(
      std::optional<ui::ColorProviderKey::ColorMode> chrome)
      : chrome_(chrome) {}

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    const ui::ColorProvider* provider = view->GetColorProvider();
    if (!provider) {
      return;
    }
    const auto* area = static_cast<const views::ResizeArea*>(view);
    const gfx::Rect pill = SplitHandleRect(
        view->size(), area->axis() == views::ResizeArea::Axis::kHorizontal);
    if (pill.IsEmpty()) {
      return;
    }
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(
        SplitHandleColor(chrome_, WindowColorMode(*provider)));
    canvas->DrawRoundRect(gfx::RectF(pill), 1, flags);
  }

  // The area paints to its own layer and keeps its recorded pill until it is
  // repainted, so a color mode change (Appearance, Auto following macOS)
  // repaints it.
  void OnViewThemeChanged(views::View* view) override { view->SchedulePaint(); }

 private:
  const std::optional<ui::ColorProviderKey::ColorMode> chrome_;
};

views::View* SplitResizeArea(MultiContentsView* view) {
  for (views::View* child : view->children()) {
    if (child->GetProperty(views::kElementIdentifierKey) ==
        MultiContentsResizeArea::kMultiContentsResizeAreaElementId) {
      return child;
    }
  }
  return nullptr;
}

void StyleSplitResizeArea(
    MultiContentsView* view,
    std::optional<ui::ColorProviderKey::ColorMode> chrome) {
  views::View* area = SplitResizeArea(view);
  if (!area) {
    return;
  }
  // Its own layer, so the pill paints above MultiContentsView's background
  // layer; the native handle keeps its focus ring and keys, without its fill.
  if (!area->layer()) {
    area->SetPaintToLayer();
    area->layer()->SetFillsBoundsOpaquely(false);
  }
  area->SetBackground(std::make_unique<CluSplitHandleBackground>(chrome));
  for (views::View* handle : area->children()) {
    if (handle->GetProperty(views::kElementIdentifierKey) ==
        MultiContentsResizeHandle::kMultiContentsResizeHandleElementId) {
      handle->SetBackground(nullptr);
    }
  }
}

}  // namespace

DEFINE_ELEMENT_IDENTIFIER_VALUE(kCluFrameWebViewElementId);
DEFINE_ELEMENT_IDENTIFIER_VALUE(kCluOverlayWebViewElementId);
DEFINE_USER_DATA(CluShell);

// Steps the page card's tween on every frame the window's compositor begins. viz begins them from the display link
// of the screen the window is on (ui/display/mac DisplayLinkMac: 120 Hz on ProMotion, 60 on most externals), so the
// card and the frame WebUI's sidebar, which draws on requestAnimationFrame, move on the same display frames.
// It never steps on a timer of its own.
class CluShell::TweenDriver : public ui::CompositorAnimationObserver {
 public:
  TweenDriver(CluShell* shell, ui::Compositor* compositor) : shell_(shell) {
    observation_.Observe(compositor);
  }

  // ui::CompositorAnimationObserver: `timestamp` is the frame's begin time, mapped onto the wall clock the browser
  // and the frame WebUI share for SidebarAnim::start_at_ms.
  void OnAnimationStep(base::TimeTicks timestamp) override {
    // May destroy this (the tween ends): nothing after it.
    shell_->StepTween(NowMsF() -
                      (base::TimeTicks::Now() - timestamp).InMillisecondsF());
  }
  void OnCompositingShuttingDown(ui::Compositor* compositor) override {
    observation_.Reset();
    shell_->StopTween();
  }

 private:
  const raw_ptr<CluShell> shell_;
  base::ScopedObservation<ui::Compositor, ui::CompositorAnimationObserver>
      observation_{this};
};

// One account's page for the hover card: its own hidden widget over the card, readiness checks on its
// current document and the local day it last drew. A sized page keeps rendering while hidden (a hidden capture), so
// its frames are never evicted and it opens drawn.
class CluShell::LivePage : public content::WebContentsObserver {
 public:
  LivePage(CluShell* shell, std::string page_key)
      : shell_(shell), key(std::move(page_key)) {}
  LivePage(const LivePage&) = delete;
  LivePage& operator=(const LivePage&) = delete;
  ~LivePage() override {
    Observe(nullptr);
    timer.Stop();
    retry.Stop();
    capture.RunAndReset();
    view = nullptr;
    widget.reset();
  }

  content::WebContents* contents() {
    return view ? view->GetWebContents() : nullptr;
  }
  // The shell points the observer at the page it builds (Observe() is protected since Chromium 158).
  using content::WebContentsObserver::Observe;

  // The day grid script's answers; one for an older document never arrives (weak_factory).
  void OnHeader(base::Value day) {
    shell_->OnLivePageHeader(
        this, LivePreviewDayOf(day.is_string() ? day.GetString() : ""));
  }
  void OnRetrim(base::Value day) {
    shell_->OnLivePageRetrim(
        this, LivePreviewDayOf(day.is_string() ? day.GetString() : ""));
  }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override {
    shell_->OnLivePageNewDocument(this);
  }
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    shell_->OnLivePageGone(this);
  }

 private:
  const raw_ptr<CluShell> shell_;

 public:
  // The account (LivePreviewPageKey()).
  const std::string key;
  GURL url;
  gfx::Size viewport;
  // The local midnight of the day it last passed the checks; null before.
  base::Time drawn_day;
  // When it last loaded again for showing another day than the account's (ReloadStaleLivePreview()).
  base::TimeTicks stale_reload_at;
  LivePreviewReadiness readiness;
  // Its day grid was scrolled to the current hour since it was last hidden, and a scroll is on its way.
  bool trimmed = false;
  // When the day grid script made its current document ready (LivePreviewAnswerFresh()).
  base::TimeTicks answered_at;
  bool trimming = false;
  base::RepeatingTimer timer;
  // A background page that failed or never became ready tries again (CluShell::RetryLivePage()),
  // `retries` times since its grid last drew.
  base::OneShotTimer retry;
  int retries = 0;
  base::ScopedClosureRunner capture;
  std::unique_ptr<views::Widget> widget;
  raw_ptr<views::WebView> view = nullptr;
  base::WeakPtrFactory<LivePage> weak_factory{this};
};

CluShell::CluShell(BrowserWindowInterface* browser, views::View* browser_view)
    : browser_(browser),
      browser_view_(browser_view),
      mini_(g_creating_mini > 0 &&
            browser->GetType() == BrowserWindowInterface::TYPE_POPUP),
      blank_(g_creating_blank > 0 &&
             browser->GetType() == BrowserWindowInterface::TYPE_NORMAL),
      scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this) {
  CHECK(browser_view_);
  layout_ = LayoutFor(gfx::Size());
  shown_page_rect_ = layout_.page_rect;

  // The frame WebUI fills the window under everything else, so it is the browser view's first child.
  auto frame = std::make_unique<CluFrameWebView>(browser_->GetProfile());
  frame->SetProperty(views::kElementIdentifierKey, kCluFrameWebViewElementId);
  frame_view_ = browser_view_->AddChildViewAt(std::move(frame), 0);
  // The frame's app-region: drag areas move the window (DraggableRegionsChanged()); Blink sends them only when asked.
  frame_view_->GetWebContents()->SetSupportsDraggableRegions(true);
  LoadCluWebUi(frame_view_, browser_, this,
               mini_ ? kCluMiniFrameUrl : kCluFrameUrl);

  anchor_view_ = browser_view_->AddChildView(std::make_unique<CluAnchorView>());
  extension_anchor_view_ =
      browser_view_->AddChildView(std::make_unique<CluAnchorView>());
  extension_anchor_view_->SetProperty(views::kElementIdentifierKey,
                                      kCluExtensionAnchorViewElementId);
  downloads_anchor_view_ =
      browser_view_->AddChildView(std::make_unique<CluAnchorView>());
  downloads_anchor_view_->SetProperty(views::kElementIdentifierKey,
                                      kCluDownloadsAnchorViewElementId);

  if (views::Widget* widget = browser_view_->GetWidget()) {
    browser_widget_observation_.Observe(widget);
    CreateOverlay();
    CreatePassiveOverlays();
    RegisterKeyTable(widget);
    // A change in Settings, Shortcuts registers the window's keys again.
    shortcuts_subscription_ = AddShortcutsChangedCallback(base::BindRepeating(
        &CluShell::RebindKeyTable, base::Unretained(this)));
  }

  if (g_client_factory) {
    g_client_factory(browser_);
  }
}

CluShell::Passive::Passive() = default;
CluShell::Passive::Passive(Passive&&) = default;
CluShell::Passive& CluShell::Passive::operator=(Passive&&) = default;
CluShell::Passive::~Passive() = default;

CluShell::~CluShell() {
  // The shell goes with its BrowserView, so this window's watch leaves its accessory in place (Abandon()). A
  // watch on the full-screen window this one joined takes its accessory off that window unless it is closing too.
  if (titlebar_watch_ && !joined_host_) {
    titlebar_watch_->Abandon();
  }
  titlebar_watch_.reset();
  tween_timer_.Stop();
  tween_driver_.reset();
  UnregisterAccelerators();
  // The WebUI documents call into the client, so they go first: the overlay widgets, then the frame view.
  for (Passive& passive : passive_) {
    passive.view = nullptr;
    passive.widget.reset();
  }
  CloseLivePreview();
  overlay_view_ = nullptr;
  overlay_widget_.reset();
  DropExtraViews();
  pane_observations_.RemoveAllObservations();
  if (peek_view_) {
    CluPeekView* peek = peek_view_;
    peek_view_ = nullptr;
    browser_view_->RemoveChildViewT(peek);
  }
  if (frame_view_) {
    views::WebView* frame = frame_view_;
    frame_view_ = nullptr;
    browser_view_->RemoveChildViewT(frame);
  }
  if (anchor_view_) {
    CluAnchorView* anchor = anchor_view_;
    anchor_view_ = nullptr;
    browser_view_->RemoveChildViewT(anchor);
  }
  if (extension_anchor_view_) {
    CluAnchorView* anchor = extension_anchor_view_;
    extension_anchor_view_ = nullptr;
    browser_view_->RemoveChildViewT(anchor);
  }
  if (downloads_anchor_view_) {
    CluAnchorView* anchor = downloads_anchor_view_;
    downloads_anchor_view_ = nullptr;
    browser_view_->RemoveChildViewT(anchor);
  }
  client_.reset();
}

void CluShell::SetExtensionAnchorRect(const std::string& id,
                                      const gfx::Rect& rect) {
  extension_anchor_id_ = id;
  extension_anchor_rect_ = rect;
  // The popup reads its anchor's bounds as it opens, before the next layout pass.
  if (extension_anchor_view_) {
    extension_anchor_view_->SetBoundsRect(rect);
  }
  browser_view_->InvalidateLayout();
}

views::View* CluShell::ExtensionPopupAnchorFor(const std::string& id) {
  return extension_anchor_rect_ && !id.empty() && id == extension_anchor_id_
             ? static_cast<views::View*>(extension_anchor_view_)
             : static_cast<views::View*>(anchor_view_);
}

void CluShell::SetDownloadsButtonRect(const std::optional<gfx::Rect>& rect) {
  if (rect == downloads_button_rect_) {
    return;
  }
  downloads_button_rect_ = rect;
  browser_view_->InvalidateLayout();
}

std::optional<gfx::Rect> CluShell::DownloadsAnchorRect() const {
  return DownloadsButtonAnchor(layout_, downloads_button_rect_,
                               anim_.has_value());
}

views::View* CluShell::DownloadBubbleAnchor() {
  const std::optional<gfx::Rect> button = DownloadsAnchorRect();
  if (!button || !downloads_anchor_view_) {
    return anchor_view_;
  }
  // The bubble reads its anchor's bounds as it opens, before the next layout pass.
  downloads_anchor_view_->SetBoundsRect(*button);
  return downloads_anchor_view_;
}

// static
std::vector<CluShell::KeyBinding> CluShell::KeyBindings(bool mini) {
  std::vector<KeyBinding> keys;
  for (const CommandSpec& spec : CommandTable()) {
    // Each window kind has its own variant; kBoth entries work in either
    // (the Mini variant).
    if (spec.variant ==
        (mini ? CommandVariant::kMain : CommandVariant::kMini)) {
      continue;
    }
    // The keys the user gave it in Settings, Shortcuts, else the table's (clu_shortcuts.h).
    const CommandKeys own = KeysFor(spec);
    if (own.primary) {
      keys.push_back(KeyBinding{
          .accelerator =
              ui::Accelerator(own.primary->key, own.primary->modifiers),
          .id = spec.id,
          .reserved = IsReservedEntry(spec),
          .chromium_command = MenuTagFor(spec) != spec.idc});
    }
    for (const CommandAlt& alt : own.alts) {
      if (IsPageOnlyAlt(spec, alt)) {
        continue;
      }
      keys.push_back(KeyBinding{
          .accelerator = ui::Accelerator(alt.accelerator.key,
                                         alt.accelerator.modifiers),
          .id = spec.id,
          .reserved =
              alt.route == CommandRoute::kRouter || IsReservedEntry(spec),
          .chromium_command = MenuTagFor(spec) != spec.idc});
    }
  }
  if (!mini) {
    // The keys pinned tabs and favorites have there. A window of another profile has no such row and declines, so the
    // key goes on as if nothing were bound.
    for (const TabKey& tab : TabKeys()) {
      keys.push_back(KeyBinding{
          .accelerator =
              ui::Accelerator(tab.accelerator.key, tab.accelerator.modifiers),
          .id = tab.id,
          .reserved = BrowserKeysFirst(),
          .declines_on = true});
    }
  }
  return keys;
}

void CluShell::RegisterKeyTable(views::Widget* widget) {
  views::FocusManager* focus_manager = widget->GetFocusManager();
  if (!focus_manager) {
    return;
  }
  focus_manager_ = focus_manager;
  for (KeyBinding& binding : KeyBindings(mini_)) {
    // An extension shortcut that already took the chord keeps it.
    if (focus_manager->HasPriorityHandler(binding.accelerator)) {
      LOG(WARNING) << "clu: a key of the key table is taken by another "
                      "shortcut: "
                   << binding.id;
      continue;
    }
    focus_manager->RegisterAccelerator(
        binding.accelerator,
        binding.reserved ? ui::AcceleratorManager::kHighPriority
                         : ui::AcceleratorManager::kNormalPriority,
        this);
    bindings_.push_back(std::move(binding));
  }
}

void CluShell::RebindKeyTable() {
  views::Widget* widget = browser_view_->GetWidget();
  if (!widget || !focus_manager_) {
    return;
  }
  UnregisterAccelerators();
  bindings_.clear();
  RegisterKeyTable(widget);
}

void CluShell::UnregisterAccelerators() {
  if (focus_manager_) {
    focus_manager_->UnregisterAccelerators(this);
    focus_manager_ = nullptr;
  }
}

bool CluShell::AcceleratorPressed(const ui::Accelerator& accelerator) {
  const auto it = std::ranges::find(bindings_, accelerator,
                                    &KeyBinding::accelerator);
  if (it == bindings_.end() || !client_) {
    return false;
  }
  // Holding a key repeats only the commands that step (rows, spaces, history, zoom, find); a held Cmd+T must not
  // open and close the bar over and over. The repeat is consumed whatever the route: a menu chord let go here would
  // reach the main menu item with the same chord, which runs the command anyway.
  if (accelerator.IsRepeat() && !IsRepeatableCommand(it->id)) {
    return true;
  }
  const std::string id = it->id;
  // A declined chord of a Chromium command goes on to Chromium (a private window's Cmd+Shift+T restores through
  // TabRestoreService); a declined Clu chord that is reserved is consumed, so the page never sees it.
  const bool consume_declined =
      it->reserved && !it->chromium_command && !it->declines_on;
  if (record_keys_for_testing_) {
    key_commands_for_testing_.push_back(id);
  }
  if (record_only_for_testing_) {
    return consume_declined || client_->CanRunCommand(id);
  }
  // Running the command may close the window and destroy this shell, so nothing here is used after it.
  const bool ran = client_->RunKeyCommand(id);
  return ran || consume_declined;
}

bool CluShell::CanHandleAccelerators() const {
  return client_ != nullptr;
}

// static
CluShell* CluShell::From(BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

void CluShell::ToggleSidebar() {
  chrome_.sidebar_hidden = !chrome_.sidebar_hidden;
  Relayout(/*animate=*/true);
}

void CluShell::ToggleFocusMode() {
  chrome_.focus_mode = !chrome_.focus_mode;
  Relayout(/*animate=*/true);
}

void CluShell::ToggleToolbar() {
  chrome_.toolbar = !chrome_.toolbar;
  Relayout(/*animate=*/false);
}

void CluShell::SetToolbar(bool shown) {
  if (chrome_.toolbar == shown) {
    return;
  }
  chrome_.toolbar = shown;
  Relayout(/*animate=*/false);
}

void CluShell::SetDevStrip(bool shown) {
  if (chrome_.dev_strip == shown) {
    return;
  }
  chrome_.dev_strip = shown;
  Relayout(/*animate=*/false);
}

void CluShell::SetSidebarWidth(double width) {
  const int stored = StoredSidebarWidth(width);
  if (stored == chrome_.sidebar_width) {
    return;
  }
  chrome_.sidebar_width = stored;
  Relayout(/*animate=*/false);
}

void CluShell::SetLibraryOpen(bool open) {
  if (chrome_.library_open == open) {
    return;
  }
  chrome_.library_open = open;
  Relayout(/*animate=*/true, /*library=*/true);
}

void CluShell::SetLibraryWidth(int width) {
  width = std::max(0, width);
  if (chrome_.library_width == width) {
    return;
  }
  chrome_.library_width = width;
  if (chrome_.library_open) {
    Relayout(/*animate=*/true, /*library=*/true);
  }
}

void CluShell::ResetSidebarWidth() {
  SetSidebarWidth(kSidebarWidth);
}

void CluShell::RestoreSidebar(double width, bool hidden) {
  const int stored = StoredSidebarWidth(width);
  if (stored == chrome_.sidebar_width && hidden == chrome_.sidebar_hidden) {
    return;
  }
  chrome_.sidebar_width = stored;
  chrome_.sidebar_hidden = hidden;
  Relayout(/*animate=*/false);
}

void CluShell::UpdateForLayout(const gfx::Size& content_size,
                               bool fullscreen) {
  const gfx::Size size(std::max(0, content_size.width()),
                       std::max(0, content_size.height()));
  // A page or an extension that asked for full screen; the window's own ⌃⌘F full screen keeps the shell.
  ExclusiveAccessManager* access = ExclusiveAccessManager::From(browser_.get());
  const FullscreenController* controller =
      access ? access->fullscreen_controller() : nullptr;
  const bool content_fullscreen =
      controller && (controller->IsWindowFullscreenForTabOrPending() ||
                     controller->IsExtensionFullscreenOrPending());
  // A window in another's full screen covers the screen, so a page's full screen fills it as in its own.
  views::Widget* widget = browser_view_->GetWidget();
  views::Widget* host = FullScreenHostOf(widget);
  const bool shown_fullscreen =
      fullscreen || (content_fullscreen && host && host != widget);
  if (size == layout_.content_size && shown_fullscreen == chrome_.fullscreen &&
      content_fullscreen == chrome_.content_fullscreen) {
    return;
  }
  chrome_.fullscreen = shown_fullscreen;
  chrome_.content_fullscreen = content_fullscreen;
  // In the window's own full screen the top row follows the bar macOS reveals at the screen's top.
  if (fullscreen && !content_fullscreen) {
    if (!titlebar_watch_ || joined_host_) {
      joined_host_.reset();
      titlebar_watch_ = WatchTitlebarReveal(
          browser_view_->GetWidget(),
          base::BindRepeating(&CluShell::SetTitlebarReveal,
                              base::Unretained(this)));
    }
  } else if (joined_host_ && !content_fullscreen) {
    // A window in another's full screen follows that window's bar (again, after a page's full screen).
    if (!titlebar_watch_) {
      titlebar_watch_ = WatchTitlebarReveal(
          joined_host_.get(), base::BindRepeating(&CluShell::SetTitlebarReveal,
                                                  base::Unretained(this)));
    }
  } else {
    titlebar_watch_.reset();
    chrome_.titlebar_reveal = 0;
    chrome_.titlebar_cover = 0;
  }
  StopTween();
  layout_ = LayoutFor(size);
  shown_page_rect_ = layout_.page_rect;
  extension_anchor_id_.clear();
  UpdateOverlayBounds();
  NotifyChanged(/*urgent=*/false);
}

void CluShell::SetTitlebarReveal(int covered, int bar_bottom) {
  covered = std::clamp(covered, 0, 200);
  bar_bottom = std::clamp(bar_bottom, 0, 200);
  if ((!chrome_.fullscreen && !joined_host_) || chrome_.content_fullscreen) {
    covered = 0;
    bar_bottom = 0;
  }
  if (covered == chrome_.titlebar_reveal &&
      bar_bottom == chrome_.titlebar_cover) {
    return;
  }
  chrome_.titlebar_reveal = covered;
  chrome_.titlebar_cover = bar_bottom;
  // The row moves with each step of the bar's slide. The docked card and the one under the floating sidebar
  // move with the row, and with the sidebar hidden or in focus mode with the bar's bottom edge, at once.
  RelayoutForTitlebar();
}

void CluShell::SetSidebarPeeking(bool peeking) {
  if (peeking == chrome_.sidebar_peeking) {
    return;
  }
  chrome_.sidebar_peeking = peeking;
  // The card moves only while the bar shows; otherwise the layout is the same and nothing is sent.
  const ShellLayout layout = LayoutFor(layout_.content_size);
  if (layout.page_rect != layout_.page_rect) {
    RelayoutForTitlebar();
  }
}

void CluShell::RelayoutForTitlebar() {
  const ShellLayout layout = LayoutFor(layout_.content_size);
  if (layout.page_rect != layout_.page_rect) {
    layout_ = layout;
    if (anim_) {
      anim_->to = layout_.page_rect.x();
      anim_->to_rect = layout_.page_rect;
    } else {
      shown_page_rect_ = layout_.page_rect;
    }
    UpdateOverlayBounds();
    browser_view_->InvalidateLayout();
  }
  NotifyChanged(/*urgent=*/true);
}

void CluShell::FollowFullScreenOf(views::Widget* host) {
  views::Widget* widget = browser_view_->GetWidget();
  if (host == widget) {
    host = nullptr;
  }
  if (host == joined_host_.get()) {
    return;
  }
  const bool was_joined = joined_host_ || joined_fullscreen_subscription_;
  joined_host_ = host ? host->GetWeakPtr() : base::WeakPtr<views::Widget>();
  titlebar_watch_.reset();
  joined_fullscreen_subscription_ = {};
  ExclusiveAccessManager* access = ExclusiveAccessManager::From(browser_.get());
  FullscreenController* controller =
      access ? access->fullscreen_controller() : nullptr;
  if (host) {
    titlebar_watch_ = WatchTitlebarReveal(
        host, base::BindRepeating(&CluShell::SetTitlebarReveal,
                                  base::Unretained(this)));
    if (controller) {
      joined_fullscreen_subscription_ =
          controller->RegisterOnFullscreenStateChanged(base::BindRepeating(
              [](CluShell* shell) { shell->browser_view_->InvalidateLayout(); },
              base::Unretained(this)));
    }
  } else if (chrome_.fullscreen && !chrome_.content_fullscreen) {
    titlebar_watch_ = WatchTitlebarReveal(
        widget, base::BindRepeating(&CluShell::SetTitlebarReveal,
                                    base::Unretained(this)));
  }
  if (!host && !chrome_.fullscreen) {
    SetTitlebarReveal(0, 0);
  }
  // Out of the host's full screen and in none of its own: the controller, which counted the window as full screen
  // (IsInJoinedFullScreen()), sees it leave. A page's full screen ends, and a ⌃⌘F handed to the host completes.
  if (!host && was_joined && controller && widget &&
      !widget->IsFullscreen()) {
    controller->WindowFullscreenStateChanged();
  }
  browser_view_->InvalidateLayout();
  NotifyChanged(/*urgent=*/false);
}

content::WebContents* CluShell::frame_contents() {
  return frame_view_ ? frame_view_->GetWebContents() : nullptr;
}

content::WebContents* CluShell::overlay_contents() {
  return overlay_view_ ? overlay_view_->GetWebContents() : nullptr;
}

void CluShell::ShowOverlay(bool focus, const std::optional<gfx::Rect>& rect) {
  if (!overlay_widget_) {
    return;
  }
  top_overlay_rect_ = rect;
  UpdateOverlayBounds();
  if (!focus) {
    overlay_widget_->ShowInactive();
    return;
  }
  overlay_widget_->Show();
  overlay_view_->RequestFocus();
  if (content::WebContents* contents = overlay_contents()) {
    contents->Focus();
  }
}

void CluShell::HideOverlay() {
  top_overlay_rect_.reset();
  if (!overlay_widget_ || !overlay_widget_->IsVisible()) {
    return;
  }
  overlay_widget_->Hide();
  if (views::Widget* widget = browser_view_->GetWidget()) {
    widget->Activate();
  }
}

bool CluShell::IsOverlayVisible() const {
  return overlay_widget_ && overlay_widget_->IsVisible();
}

void CluShell::ShowPassive(int slot,
                           const gfx::Rect& rect,
                           bool click_through,
                           bool focus) {
  if (slot < 0 || slot >= kPassiveSlots || !passive_[slot].widget ||
      rect.IsEmpty()) {
    return;
  }
  Passive& passive = passive_[slot];
  passive.rect = rect;
  const gfx::Rect window = browser_view_->GetBoundsInScreen();
  if (!window.IsEmpty()) {
    passive.widget->SetBounds(
        gfx::Rect(window.origin() + rect.OffsetFromOrigin(), rect.size()));
  }
  SetWidgetIgnoresMouse(passive.widget.get(), click_through);
  if (focus) {
    // The folder popover takes typing at once: the slot may activate while it shows.
    passive.widget->widget_delegate()->SetCanActivate(true);
    passive.view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
    passive.widget->Show();
    passive.view->RequestFocus();
    if (content::WebContents* contents = passive.view->GetWebContents()) {
      contents->Focus();
    }
  } else {
    if (passive.widget->IsActive()) {
      if (views::Widget* widget = browser_view_->GetWidget()) {
        widget->Activate();
      }
    }
    passive.widget->widget_delegate()->SetCanActivate(false);
    passive.view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
    // Shown without activation: the page or the frame keeps focus.
    passive.widget->ShowInactive();
  }
  // The top overlay stays above every passive one: a toast or the switcher that shows while the command bar is open
  // sits under its scrim. Mac orders a child window it shows above its siblings.
  if (IsOverlayVisible()) {
    overlay_widget_->StackAboveWidget(passive.widget.get());
  }
}

void CluShell::HidePassive(int slot) {
  if (slot < 0 || slot >= kPassiveSlots || !passive_[slot].widget) {
    return;
  }
  passive_[slot].rect = gfx::Rect();
  const bool active = passive_[slot].widget->IsActive();
  passive_[slot].widget->Hide();
  passive_[slot].widget->widget_delegate()->SetCanActivate(false);
  passive_[slot].view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  // A focused folder popover hands the keyboard back to the window, as the top overlay does.
  if (active) {
    if (views::Widget* widget = browser_view_->GetWidget()) {
      widget->Activate();
    }
  }
}

bool CluShell::IsPassiveVisible(int slot) const {
  return slot >= 0 && slot < kPassiveSlots && passive_[slot].widget &&
         passive_[slot].widget->IsVisible();
}

namespace {

// Runs in an isolated world on the card's Calendar companion page (Google's narrow day view of today).
// The day grid is found by its shape, never by its words, so it reads every language and clock Google Calendar ships
// ("11 AM", "13:00", "11 Uhr", Korean's and Chinese's hour words around the number): short labels with a digit in one scroller, at least 12 of them on
// evenly spaced rows (at most 26 steps, three quarters of the steps labeled). The first label's hour comes from the
// numbers in the labels, counted in steps from it modulo 12 (so am/pm words never matter), else from its distance to
// the top of the scroller's content. The current hour is the account's, as Google draws it in the account's own time
// zone: the row Google's now line sits in, found by its shape (the one thin, painted line at least
// half the grid wide among the hour rows, unlike the hour lines, which repeat), less the minutes past the hour, which
// every whole-hour zone shares with the Mac. With no such line it is the Mac's hour. It then scrolls the grid so that
// hour's label sits 26 pt below the card's top, its row line about 20 pt, with the red now line under it. Runs before
// every show, so a page kept since the morning opens on the current hour.
// Answers "grid" once scrolled, "page" for a page drawn without such a grid (LivePreviewReadiness shows it after
// kLivePreviewFallbackChecks), "" for an empty one.
constexpr char16_t kLivePreviewDayScript[] = uR"JS((() => {
  const top = 26;
  // The line over the top of the day view when nothing is left today, in the page's own colors; '' takes
  // it away. `nothingLeft` is kLivePreviewNothingLeft (LivePreviewDayScript()).
  const say = (text) => {
    let note = document.querySelector('[data-clu-nothing-left]');
    if (!text) {
      note?.remove();
      return;
    }
    if (!note) {
      note = document.createElement('div');
      note.setAttribute('data-clu-nothing-left', '');
      note.setAttribute('role', 'status');
      document.documentElement.appendChild(note);
    }
    const bg = getComputedStyle(document.body || document.documentElement).backgroundColor;
    const paper = /^(transparent|rgba\(.*, 0\))$/.test(bg) ? 'rgb(255, 255, 255)' : bg;
    const [r, g, b] = (paper.match(/[\d.]+/g) || []).map(Number);
    const dark = 0.299 * r + 0.587 * g + 0.114 * b < 128;
    note.style.cssText = 'all:initial;position:fixed;left:0;right:0;top:0;z-index:2147483647;display:block;' +
      'box-sizing:border-box;height:20px;padding:0 10px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;' +
      'pointer-events:none;font:500 11px/20px -apple-system,BlinkMacSystemFont,system-ui,sans-serif;background:' +
      paper + ';color:' + (dark ? '#e3e3e3' : '#3c4043') + ';box-shadow:0 1px 0 ' +
      (dark ? 'rgb(255 255 255 / 12%)' : 'rgb(0 0 0 / 8%)');
    note.textContent = text;
  };
  const groups = new Map();
  let seen = 0;
  for (const el of document.querySelectorAll('body *')) {
    if (++seen > 6000) break;
    if (el.childElementCount) continue;
    const text = String(el.textContent || '').trim();
    if (!text || text.length > 12 || !/\p{Nd}/u.test(text)) continue;
    const r = el.getBoundingClientRect();
    if (!r.width || !r.height) continue;
    let grid = el.parentElement;
    for (; grid && grid !== document.body; grid = grid.parentElement) {
      const y = getComputedStyle(grid).overflowY;
      if ((y === 'auto' || y === 'scroll') && grid.scrollHeight > grid.clientHeight + 1) break;
    }
    if (!grid || grid === document.body) grid = document.scrollingElement;
    const labels = groups.get(grid) || [];
    labels.push({ top: r.top, text });
    groups.set(grid, labels);
  }
  let best = null;
  for (const [grid, labels] of groups) {
    labels.sort((a, b) => a.top - b.top);
    const rows = labels.filter((l, i) => !i || l.top - labels[i - 1].top > 2);
    if (rows.length < 12 || rows.length > 80) continue;
    const steps = new Set();
    for (let i = 1; i < rows.length; i++) {
      const d = rows[i].top - rows[i - 1].top;
      if (d >= 12) steps.add(Math.round(d * 2) / 2);
    }
    for (const step of steps) {
      for (const anchor of rows) {
        const on = new Map();
        for (const l of rows) {
          const k = (l.top - anchor.top) / step;
          const n = Math.round(k);
          if (Math.abs(k - n) <= 0.15 && !on.has(n)) on.set(n, l);
        }
        const ks = [...on.keys()];
        const k0 = Math.min(...ks);
        const span = Math.max(...ks) - k0 + 1;
        if (on.size < 12 || span > 26 || on.size < span * 0.75) continue;
        if (!best || on.size > best.on.size || (on.size === best.on.size && step > best.step)) {
          best = { grid, step, on, k0, k1: Math.max(...ks) };
        }
      }
    }
  }
  if (!best) {
    say('');
    const body = document.body;
    if (!body) return '';
    const media = [...body.querySelectorAll('img, svg, canvas, video')].some((e) => e.getBoundingClientRect().width > 0);
    return String(body.innerText || '').trim() || media ? 'page' : '';
  }
  const { grid, on, k0, k1 } = best;
  const first = on.get(k0);
  const step = (on.get(k1).top - first.top) / (k1 - k0);
  const scroller = grid === document.scrollingElement;
  const from = scroller ? 0 : grid.getBoundingClientRect().top + grid.clientTop;
  let h0 = Math.min(11, Math.max(0, Math.round((first.top - from + grid.scrollTop) / step)));
  const votes = new Map();
  for (const [k, l] of on) {
    const m = /\d+/.exec(l.text);
    if (!m || Number(m[0]) > 24) continue;
    const v = (((Number(m[0]) - (k - k0)) % 12) + 12) % 12;
    votes.set(v, (votes.get(v) || 0) + 1);
  }
  let most = 0;
  for (const [v, n] of votes) if (n > most) { most = n; h0 = v; }
  const last = on.get(k1);
  const wide = (scroller ? innerWidth : grid.clientWidth) / 2;
  const lines = new Map();
  let looked = 0;
  for (const el of (scroller ? document.body : grid).querySelectorAll('*')) {
    if (++looked > 6000) break;
    const r = el.getBoundingClientRect();
    if (r.height < 1 || r.height > 4 || r.width < wide) continue;
    if (r.top < first.top - step || r.top > last.top + step) continue;
    const css = getComputedStyle(el);
    const painted = !/^(transparent|rgba\(.*, 0\))$/.test(css.backgroundColor) || css.backgroundImage !== 'none' ||
      parseFloat(css.borderTopWidth) > 0 || parseFloat(css.borderBottomWidth) > 0;
    if (!painted) continue;
    const shape = Math.round(r.height) + ' ' + Math.round(r.width) + ' ' + Math.round(r.left);
    lines.set(shape, [...(lines.get(shape) || []), r.top]);
  }
  const alone = [...lines.values()].filter((tops) => tops.length === 1);
  const hours = alone.length === 1
    ? Math.round((alone[0][0] - first.top) / step - new Date().getMinutes() / 60)
    : new Date().getHours() - h0;
  // The account's zone in minutes from the Mac's, for the day events script in this isolated world
  // (kCalendarDayEventsScript): the card's hour rows and now line follow the account's clock, not the Mac's.
  // The hours between the two clocks give the zone only up to a whole day. Of the two offsets they
  // allow, the account's is the one that puts it in a zone places use: UTC-10 to UTC+13 first, else UTC-12 to UTC+14.
  // A Mac at UTC-1 with the account at UTC+11 is 12 hours behind it, never 12 ahead.
  let zone;
  if (alone.length === 1) {
    const ahead = ((((h0 + hours - new Date().getHours()) % 24) + 24) % 24) * 60;
    const mac = -new Date().getTimezoneOffset();
    const fits = (lo, hi) => [ahead, ahead - 1440].find((o) => mac + o >= lo && mac + o <= hi);
    zone = fits(-600, 780) ?? fits(-720, 840) ?? (ahead >= 720 ? ahead - 1440 : ahead);
    // The account's date when this document first drew its grid by the account's clock, the day
    // Google drew; the day events script tells a page left from before the account's midnight by it.
    if (!Number.isFinite(window.__cluPageDay)) {
      const day = new Date(Date.now() + zone * 60000);
      window.__cluPageDay = new Date(day.getFullYear(), day.getMonth(), day.getDate()).getTime();
    }
  }
  window.__cluZoneOffset = zone;
  const at = first.top + hours * step;
  const was = grid.scrollTop;
  grid.scrollTop += at - (scroller ? 0 : Math.max(0, grid.getBoundingClientRect().top)) - top;
  // Anything left today is an event chip in the grid that ends below the now line (Google's, else the
  // Mac's time on the grid), whatever language it is written in.
  const now = (alone.length === 1 ? alone[0][0] : at + (new Date().getMinutes() / 60) * step) -
    (grid.scrollTop - was);
  const chips = [...(scroller ? document : grid).querySelectorAll('[data-eventchip], [data-eventid]')].slice(0, 300);
  say(chips.some((chip) => chip.getBoundingClientRect().bottom > now + 1) ? '' : nothingLeft);
  return 'grid';
})())JS";

// The day grid check as the browser runs it: kLivePreviewDayScript with the nothing-left line's copy.
std::u16string LivePreviewDayScript() {
  return base::StrCat(
      {u"((nothingLeft) => ", kLivePreviewDayScript, u")(",
       base::UTF8ToUTF16(base::GetQuotedJSONString(kLivePreviewNothingLeft)),
       u")"});
}

LivePreviewDocument DocumentOf(content::WebContents* contents) {
  LivePreviewDocument document;
  document.crashed = contents->IsCrashed();
  content::NavigationEntry* entry =
      contents->GetController().GetLastCommittedEntry();
  document.error = contents->GetPrimaryMainFrame()->IsErrorDocument() ||
                   (entry && entry->GetPageType() == content::PAGE_TYPE_ERROR);
  document.committed_url = contents->GetLastCommittedURL().spec();
  return document;
}

}  // namespace

void CluShell::ShowLivePreview(content::BrowserContext* context,
                               const GURL& url,
                               const gfx::Rect& rect,
                               const gfx::Size& viewport,
                               bool grown) {
  if (!context || !url.is_valid() || !url.SchemeIs(url::kHttpsScheme) ||
      rect.IsEmpty()) {
    HideLivePreview();
    return;
  }
  // A card that opens grows in, and its page lands once the overlay reports the grow. Moving the open card to another
  // account's row, or a title change redrawing it, keeps its grow: the page lands at once. So does the plain card
  // turning into the day view, which never grows (LivePreviewPlaceDelay() is zero with neither time).
  if (live_preview_rect_.IsEmpty()) {
    live_preview_opened_at_ =
        grown ? base::TimeTicks() : base::TimeTicks::Now();
    live_preview_grow_at_ = base::TimeTicks();
  }
  LivePage* page = PrepareLivePage(context, url, viewport);
  // The script that made the page ready a moment ago scrolled it; it lands without running again first.
  if (grown &&
      LivePreviewAnswerFresh(page->answered_at, base::TimeTicks::Now())) {
    page->trimmed = true;
  }
  live_preview_rect_ = rect;
  PlaceLivePreview();
}

void CluShell::PrepareLivePreview(content::BrowserContext* context,
                                  const GURL& url,
                                  const gfx::Size& viewport) {
  if (!context || !url.is_valid() || !url.SchemeIs(url::kHttpsScheme)) {
    return;
  }
  PrepareLivePage(context, url, viewport);
}

CluShell::LivePage* CluShell::PrepareLivePage(content::BrowserContext* context,
                                              const GURL& url,
                                              const gfx::Size& viewport) {
  const std::string key = LivePreviewPageKey(url.spec());
  live_preview_key_ = key;
  // One kept page per Calendar account; past the cap the account hovered longest ago closes.
  for (const std::string& old : UseLivePreviewKey(live_preview_recent_, key)) {
    CloseLivePages(old);
  }
  LivePage* page = FindLivePage(key);
  // Another profile's page for the same account is never shown.
  if (page && page->contents()->GetBrowserContext() != context) {
    CloseLivePages(key);
    page = nullptr;
  }
  const KeptLivePreview kept = page ? KeptLivePage(page) : KeptLivePreview();
  switch (NextLivePreviewStep(page ? &kept : nullptr, url.spec(),
                              !viewport.IsEmpty(), base::Time::Now())) {
    case LivePreviewStep::kBuild:
      // None yet, or its renderer died: the card is plain until a fresh one is ready.
      CloseLivePages(key);
      page = BuildLivePage(context, url, viewport, key);
      break;
    case LivePreviewStep::kKeep:
      break;
    case LivePreviewStep::kLoad:
      // Another view, a new day, or a document that never became ready: the same page loads `url`, and the card is
      // plain until it is ready. A hover's try leaves the background's retry count alone (LivePreviewRetries()).
      page->retry.Stop();
      LoadLivePage(page, url);
      break;
    case LivePreviewStep::kCheck:
      // Checks that ran out on a loaded document that may show check it again, never reload it.
      if (!page->viewport.IsEmpty()) {
        page->retry.Stop();
        StartLivePageChecks(page);
      }
      break;
  }
  // A resized window lays the page out at its new size in place (LivePreviewViewport()).
  if (!viewport.IsEmpty() && !page->viewport.IsEmpty() &&
      page->viewport != viewport) {
    page->viewport = viewport;
    page->view->SetBoundsRect(gfx::Rect(viewport));
  }
  return page;
}

void CluShell::OnLivePreviewCardGrow() {
  if (live_preview_rect_.IsEmpty() || !live_preview_grow_at_.is_null()) {
    return;
  }
  live_preview_grow_at_ = base::TimeTicks::Now();
  PlaceLivePreview();
}

void CluShell::RefreshLivePreviews() {
  const base::Time now = base::Time::Now();
  for (const std::unique_ptr<LivePage>& page : live_pages_) {
    // A new day gives a background page that stopped retrying its tries again (LivePreviewRetries()).
    page->retries = 0;
    if (page->readiness.ready() &&
        LivePreviewDayChanged(page->drawn_day, now)) {
      LoadLivePage(page.get(), page->url);
    }
  }
  PlaceLivePreview();
}

void CluShell::ReloadStaleLivePreview(std::string_view key, int64_t document) {
  LivePage* page = FindLivePage(key);
  const base::TimeTicks now = base::TimeTicks::Now();
  if (!page ||
      page->contents()->GetPrimaryMainFrame()->GetNavigationId() != document ||
      !LivePreviewStaleReloadDue(page->stale_reload_at, now)) {
    return;
  }
  page->stale_reload_at = now;
  LoadLivePage(page, page->url);
}

content::WebContents* CluShell::ReadyLivePreviewPage(std::string_view live_url) {
  LivePage* page = FindLivePage(LivePreviewPageKey(live_url));
  if (!page || !page->readiness.grid() ||
      LivePreviewDayChanged(page->drawn_day, base::Time::Now()) ||
      !LivePreviewDocumentOk(DocumentOf(page->contents()), page->key)) {
    return nullptr;
  }
  return page->contents();
}

content::WebContents* CluShell::DrawnLivePreviewPage(
    content::BrowserContext* context,
    std::string_view live_url,
    bool* grid) {
  LivePage* page = FindLivePage(LivePreviewPageKey(live_url));
  if (!page || page->contents()->GetBrowserContext() != context ||
      !page->readiness.ready() ||
      LivePreviewDayChanged(page->drawn_day, base::Time::Now()) ||
      !LivePreviewDocumentOk(DocumentOf(page->contents()), page->key)) {
    return nullptr;
  }
  *grid = page->readiness.grid();
  return page->contents();
}

bool CluShell::LivePreviewPageElsewhere(content::BrowserContext* context,
                                        std::string_view live_url) {
  LivePage* page = FindLivePage(LivePreviewPageKey(live_url));
  return page && page->contents()->GetBrowserContext() == context &&
         LivePreviewElsewhere(DocumentOf(page->contents()), page->key);
}

void CluShell::KeepLivePreviewPage(content::BrowserContext* context,
                                   const GURL& url,
                                   const gfx::Size& viewport) {
  if (!context || !url.is_valid() || !url.SchemeIs(url::kHttpsScheme) ||
      viewport.IsEmpty() || !browser_view_->GetWidget()) {
    return;
  }
  const std::string key = LivePreviewPageKey(url.spec());
  // An account that has a page keeps it (a crashed one is built again by the next hover); one that failed or never
  // became ready tries again as a hover would, 30 s after it gave up and then every 60 s, so a dead network never
  // loops, and one Google sends to its sign-in stops after a few tries (LivePreviewRetries()). A new one takes a free
  // place among the kept pages, last in line, and never closes a page a card showed.
  if (LivePage* page = FindLivePage(key)) {
    if (page->retry.IsRunning() || page->viewport.IsEmpty() ||
        page->contents()->GetBrowserContext() != context) {
      return;
    }
    const KeptLivePreview kept = KeptLivePage(page);
    const LivePreviewStep step = NextLivePreviewStep(
        &kept, page->url.spec(), kept.sized, base::Time::Now());
    if ((step == LivePreviewStep::kLoad || step == LivePreviewStep::kCheck) &&
        LivePreviewRetries(page->retries, DocumentOf(page->contents()),
                           page->key)) {
      page->retry.Start(FROM_HERE, LivePreviewRetryDelay(page->retries),
                        base::BindOnce(&CluShell::RetryLivePage,
                                       base::Unretained(this),
                                       base::Unretained(page)));
    }
    return;
  }
  if (!std::ranges::contains(live_preview_recent_, key)) {
    if (live_preview_recent_.size() >= kLivePreviewKeptPages) {
      return;
    }
    live_preview_recent_.push_back(key);
  }
  BuildLivePage(context, url, viewport, key);
}

KeptLivePreview CluShell::KeptLivePage(LivePage* page) {
  KeptLivePreview kept;
  kept.crashed = page->contents()->IsCrashed();
  kept.ready = page->readiness.ready();
  kept.checking = page->readiness.checking();
  kept.loading = page->contents()->IsLoading();
  kept.failed = !page->viewport.IsEmpty() && !kept.loading &&
                !LivePreviewDocumentOk(DocumentOf(page->contents()), page->key);
  kept.url = page->url.spec();
  kept.sized = !page->viewport.IsEmpty();
  kept.drawn_day = page->drawn_day;
  kept.gave_up = page->readiness.gave_up();
  return kept;
}

void CluShell::RetryLivePage(LivePage* page) {
  // The open card's page is the hover's to load or check (ShowLivePreview()).
  if (OnLiveCard(page)) {
    return;
  }
  const KeptLivePreview kept = KeptLivePage(page);
  switch (NextLivePreviewStep(&kept, page->url.spec(), kept.sized,
                              base::Time::Now())) {
    case LivePreviewStep::kLoad:
      LoadLivePage(page, page->url);
      break;
    case LivePreviewStep::kCheck:
      StartLivePageChecks(page);
      break;
    case LivePreviewStep::kBuild:
    case LivePreviewStep::kKeep:
      return;
  }
  ++page->retries;
}

CluShell::LivePage* CluShell::FindLivePage(std::string_view key) {
  for (const std::unique_ptr<LivePage>& page : live_pages_) {
    if (page->key == key) {
      return page.get();
    }
  }
  return nullptr;
}

CluShell::LivePage* CluShell::BuildLivePage(content::BrowserContext* context,
                                            const GURL& url,
                                            const gfx::Size& viewport,
                                            const std::string& key) {
  auto owned = std::make_unique<LivePage>(this, key);
  LivePage* page = owned.get();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.parent = browser_view_->GetWidget()->GetNativeView();
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.activatable = views::Widget::InitParams::Activatable::kNo;
  params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
  params.bounds = gfx::Rect();
  params.name = "CluLivePreview";
  page->widget = std::make_unique<views::Widget>();
  page->widget->Init(std::move(params));
  auto view = std::make_unique<views::WebView>(context);
  view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  if (viewport.IsEmpty()) {
    page->view = page->widget->SetContentsView(std::move(view));
  } else {
    // The companion view lays out at `viewport`, the card's page; this layer clips it to the card's
    // corners.
    auto clip = std::make_unique<views::View>();
    clip->SetPaintToLayer();
    clip->layer()->SetFillsBoundsOpaquely(false);
    clip->layer()->SetMasksToBounds(true);
    clip->layer()->SetRoundedCornerRadius(
        gfx::RoundedCornersF(kLivePreviewCornerRadius));
    view->SetBoundsRect(gfx::Rect(viewport));
    page->view = clip->AddChildView(std::move(view));
    page->widget->SetContentsView(std::move(clip));
  }
  page->url = url;
  page->viewport = viewport;
  content::WebContents* contents = page->view->GetWebContents();
  page->Observe(contents);
  // Built for the card or in the background for an asleep row, it renders while hidden, so Calendar
  // draws its chips (in requestAnimationFrame) and the row reads them.
  CaptureLivePage(page);
  // A glance, never a sound: Meet's or Calendar's page stays muted.
  contents->SetAudioMuted(true);
  // The card's corners (tabs.css .clu-live-card); the host exists once the page is in the widget.
  if (viewport.IsEmpty() && page->view->holder()->native_view()) {
    page->view->holder()->SetNativeViewCornerRadii(
        gfx::RoundedCornersF(kLivePreviewCornerRadius));
  }
  // A glance too: the pointer stays with the row under it, as with the card (click_through).
  SetWidgetIgnoresMouse(page->widget.get(), true);
  live_pages_.push_back(std::move(owned));
  // A page sized to the card shows at once; Calendar's shows once the readiness checks pass.
  if (!viewport.IsEmpty()) {
    StartLivePageChecks(page);
  }
  // The default user agent: Google's companion view is its desktop side-panel page; a phone user agent gets
  // Calendar's "get the app" page instead.
  contents->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(url));
  return page;
}

void CluShell::CaptureLivePage(LivePage* page) {
  // A hidden capture keeps the hidden page producing frames (and its saved frame from eviction), so
  // a page shown again draws in its first frame. The page still reads as hidden.
  if (page->viewport.IsEmpty() || page->capture) {
    return;
  }
  page->capture = page->contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
      /*is_activity=*/false);
}

void CluShell::LoadLivePage(LivePage* page, const GURL& url) {
  page->url = url;
  if (!page->viewport.IsEmpty()) {
    StartLivePageChecks(page);
  }
  page->contents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(url));
}

void CluShell::CloseLivePages(std::string_view key) {
  std::erase_if(live_pages_, [key](const std::unique_ptr<LivePage>& page) {
    return page->key == key;
  });
}

void CluShell::StartLivePageChecks(LivePage* page) {
  // Answers for an earlier document never count.
  page->weak_factory.InvalidateWeakPtrs();
  page->trimming = false;
  page->answered_at = base::TimeTicks();
  page->readiness.Restart();
  HideLivePage(page);
  // The open day view's page is not ready any more (Calendar redrawing it, a new day, a retrim that lost the
  // grid): the card turns plain until it is, never a bare frame.
  if (OnLiveCard(page) && on_live_preview_change_) {
    on_live_preview_change_.Run();
  }
  page->timer.Start(FROM_HERE, kLivePreviewCheckEvery,
                    base::BindRepeating(&CluShell::CheckLivePage,
                                        base::Unretained(this),
                                        base::Unretained(page)));
}

void CluShell::CheckLivePage(LivePage* page) {
  content::WebContents* contents = page->contents();
  if (!contents) {
    page->timer.Stop();
    return;
  }
  const LivePreviewReadiness::Step step = page->readiness.Check(
      contents->IsLoading(),
      LivePreviewDocumentOk(DocumentOf(contents), page->key));
  if (step.stop) {
    // Never ready on this document (an error page, a sign-in page, nothing drawn): the next hover checks it again, or
    // loads it again if it is still loading or may not show. Ready through the fallback, its grid never drew: it stays
    // as drawn, and rechecked while the card shows it.
    page->timer.Stop();
    if (OnLiveCard(page)) {
      PlaceLivePreview();
    }
    // The window state asks again for an asleep row's page that never became ready, which retries
    // it (KeepLivePreviewPage()).
    if (!page->readiness.ready() && on_live_preview_change_) {
      on_live_preview_change_.Run();
    }
    return;
  }
  if (step.ask) {
    contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
        LivePreviewDayScript(),
        base::BindOnce(&LivePage::OnHeader, page->weak_factory.GetWeakPtr()),
        ISOLATED_WORLD_ID_CHROME_INTERNAL);
  }
}

void CluShell::OnLivePageHeader(LivePage* page, LivePreviewDay day) {
  if (!page->readiness.OnDay(
          day,
          LivePreviewDocumentOk(DocumentOf(page->contents()), page->key))) {
    return;
  }
  // Ready through the fallback, the checks go on until the grid draws late.
  if (!page->readiness.checking()) {
    page->timer.Stop();
  }
  page->drawn_day = base::Time::Now().LocalMidnight();
  // The script that found the day grid just scrolled it to the current hour (a page shown by the fallback has no grid
  // to scroll until it draws); that counts for the card open on this page, and, for a second, for the plain card
  // turning into the day view.
  page->trimmed = OnLiveCard(page);
  page->answered_at = base::TimeTicks::Now();
  PlaceLivePreview();
  if (page->readiness.grid()) {
    OnLivePageGrid(page);
  } else if (on_live_preview_change_) {
    // Ready through the fallback, a plain card for this account may become the day view.
    on_live_preview_change_.Run();
  }
}

void CluShell::OnLivePageGrid(LivePage* page) {
  page->drawn_day = base::Time::Now().LocalMidnight();
  page->retries = 0;
  if (on_live_preview_change_) {
    on_live_preview_change_.Run();
  }
}

void CluShell::RetrimLivePage(LivePage* page) {
  if (page->trimming) {
    return;
  }
  page->trimming = true;
  page->contents()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      LivePreviewDayScript(),
      base::BindOnce(&LivePage::OnRetrim, page->weak_factory.GetWeakPtr()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluShell::OnLivePageRetrim(LivePage* page, LivePreviewDay day) {
  page->trimming = false;
  // Ready through the fallback, its grid drew after the checks ended; the script just scrolled it.
  const bool late_grid = page->readiness.OnLateGrid(
      day, LivePreviewDocumentOk(DocumentOf(page->contents()), page->key));
  if (page->readiness.Keeps(day)) {
    page->trimmed = OnLiveCard(page);
  } else {
    // The day grid is gone from the document (Calendar redrawing it), or the page drew nothing: hidden until the
    // checks find it again.
    StartLivePageChecks(page);
  }
  PlaceLivePreview();
  if (late_grid) {
    OnLivePageGrid(page);
  }
}

void CluShell::RecheckLivePreview() {
  LivePage* page = live_preview_rect_.IsEmpty()
                       ? nullptr
                       : FindLivePage(live_preview_key_);
  if (!page || !page->widget->IsVisible() ||
      !(page->readiness.Rechecks() || page->readiness.grid())) {
    live_preview_recheck_timer_.Stop();
    return;
  }
  RetrimLivePage(page);
}

void CluShell::OnLivePageNewDocument(LivePage* page) {
  // A page sized to the card has no checks.
  if (page->viewport.IsEmpty()) {
    return;
  }
  // Calendar reloading itself or a sign-in redirect takes the scrolled day grid with the old document,
  // so the page hides until the new one passes the checks.
  StartLivePageChecks(page);
  PlaceLivePreview();
}

void CluShell::OnLivePageGone(LivePage* page) {
  // A dead renderer is never shown; the next hover builds a fresh page (kBuild).
  page->weak_factory.InvalidateWeakPtrs();
  page->timer.Stop();
  page->trimming = false;
  page->answered_at = base::TimeTicks();
  page->readiness.Reset();
  HideLivePage(page);
  // The open day view turns plain, and builds its page again behind the plain card.
  if (OnLiveCard(page) && on_live_preview_change_) {
    on_live_preview_change_.Run();
  }
}

void CluShell::HideLivePage(LivePage* page) {
  page->widget->Hide();
  page->trimmed = false;
}

bool CluShell::OnLiveCard(const LivePage* page) const {
  return !live_preview_rect_.IsEmpty() && page->key == live_preview_key_;
}

void CluShell::HideOtherLivePages() {
  LivePage* shown = live_preview_rect_.IsEmpty()
                        ? nullptr
                        : FindLivePage(live_preview_key_);
  for (const std::unique_ptr<LivePage>& page : live_pages_) {
    if (page.get() != shown && page->widget->IsVisible()) {
      HideLivePage(page.get());
    }
  }
}

bool CluShell::live_preview_shown_for_testing() const {
  return std::ranges::any_of(live_pages_,
                             [](const std::unique_ptr<LivePage>& page) {
                               return page->widget->IsVisible();
                             });
}

void CluShell::PlaceLivePreview() {
  live_preview_place_timer_.Stop();
  LivePage* page = live_preview_rect_.IsEmpty()
                       ? nullptr
                       : FindLivePage(live_preview_key_);
  LivePreviewPlacement placement;
  if (page) {
    placement.page = true;
    placement.sized = !page->viewport.IsEmpty();
    placement.ready =
        page->readiness.ready() &&
        !LivePreviewDayChanged(page->drawn_day, base::Time::Now()) &&
        LivePreviewDocumentOk(DocumentOf(page->contents()), page->key);
    placement.shown = page->widget->IsVisible();
    placement.trimmed = page->trimmed;
    // The page lands only once the card has grown in, counted from the overlay's animation start.
    placement.wait = LivePreviewPlaceDelay(
        live_preview_opened_at_, live_preview_grow_at_, base::TimeTicks::Now());
  }
  const LivePreviewPlaceStep step = NextLivePreviewPlaceStep(placement);
  // Another account's page never stays while this one is hidden, trimmed or waiting: it would show
  // the wrong account where the card was.
  if (!LivePreviewOthersStay(step)) {
    HideOtherLivePages();
  }
  switch (step) {
    case LivePreviewPlaceStep::kHide:
      // Only a page whose current document passed the checks today shows; the card is its bare frame meanwhile.
      if (page && page->widget->IsVisible()) {
        HideLivePage(page);
      }
      return;
    case LivePreviewPlaceStep::kTrim:
      // A page shown again has its day grid scrolled to the current hour first (the script is idempotent), so
      // a page kept since the morning never opens on the morning. The card is its bare frame until then.
      RetrimLivePage(page);
      return;
    case LivePreviewPlaceStep::kWait:
      live_preview_place_timer_.Start(
          FROM_HERE, placement.wait,
          base::BindOnce(&CluShell::PlaceLivePreview, base::Unretained(this)));
      return;
    case LivePreviewPlaceStep::kShow:
      break;
  }
  const gfx::Rect& rect = live_preview_rect_;
  const gfx::Rect window = browser_view_->GetBoundsInScreen();
  if (!window.IsEmpty()) {
    page->widget->SetBounds(
        gfx::Rect(window.origin() + rect.OffsetFromOrigin(), rect.size()));
  }
  page->widget->ShowInactive();
  // Above the card it fills (a redraw reshows the card over an open page), under the top overlay (the command bar).
  for (Passive& passive : passive_) {
    if (passive.widget && passive.widget->IsVisible()) {
      page->widget->StackAboveWidget(passive.widget.get());
    }
  }
  if (IsOverlayVisible()) {
    overlay_widget_->StackAboveWidget(page->widget.get());
  }
  // A page shown by its grid runs the day script again too, so meetings Google draws after the hour rows
  // take the nothing-left line away while the card is open.
  if ((page->readiness.Rechecks() || page->readiness.grid()) &&
      !live_preview_recheck_timer_.IsRunning()) {
    live_preview_recheck_timer_.Start(
        FROM_HERE, kLivePreviewRecheckEvery,
        base::BindRepeating(&CluShell::RecheckLivePreview,
                            base::Unretained(this)));
  }
  // Another account's page the card showed goes in a later task, so the card never shows its bare frame between
  // them.
  if (std::ranges::any_of(live_pages_,
                          [page](const std::unique_ptr<LivePage>& other) {
                            return other.get() != page &&
                                   other->widget->IsVisible();
                          })) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&CluShell::HideOtherLivePages,
                                  live_preview_weak_factory_.GetWeakPtr()));
  }
}

void CluShell::HideLivePreview() {
  // The pages stay loaded and rendering behind hidden widgets for the next hover; a page still on its checks
  // keeps them and shows only once a card asks for it again (an empty rect never places it).
  live_preview_rect_ = gfx::Rect();
  live_preview_opened_at_ = base::TimeTicks();
  live_preview_grow_at_ = base::TimeTicks();
  live_preview_place_timer_.Stop();
  live_preview_recheck_timer_.Stop();
  for (const std::unique_ptr<LivePage>& page : live_pages_) {
    HideLivePage(page.get());
  }
}

void CluShell::CloseLivePreview() {
  live_preview_place_timer_.Stop();
  live_preview_recheck_timer_.Stop();
  live_preview_rect_ = gfx::Rect();
  live_preview_key_.clear();
  live_preview_recent_.clear();
  live_pages_.clear();
}

gfx::Size CluShell::live_preview_viewport_for_testing() const {
  for (const std::unique_ptr<LivePage>& page : live_pages_) {
    if (page->key == live_preview_key_) {
      return page->view->size();
    }
  }
  return gfx::Size();
}

content::WebContents* CluShell::live_preview_contents_for_testing() {
  LivePage* page = FindLivePage(live_preview_key_);
  return page ? page->contents() : nullptr;
}

content::WebContents* CluShell::live_preview_page_for_testing(
    std::string_view live_url) {
  LivePage* page = FindLivePage(LivePreviewPageKey(live_url));
  return page ? page->contents() : nullptr;
}

std::vector<content::WebContents*>
CluShell::live_preview_visible_for_testing() {
  std::vector<content::WebContents*> visible;
  for (const std::unique_ptr<LivePage>& page : live_pages_) {
    if (page->widget->IsVisible()) {
      visible.push_back(page->contents());
    }
  }
  return visible;
}

bool CluShell::live_preview_gave_up_for_testing(std::string_view live_url) {
  LivePage* page = FindLivePage(LivePreviewPageKey(live_url));
  return page && page->readiness.gave_up();
}

void CluShell::set_live_preview_day_for_testing(base::Time day) {
  if (LivePage* page = FindLivePage(live_preview_key_)) {
    page->drawn_day = day;
  }
}

content::WebContents* CluShell::passive_contents(int slot) {
  if (slot < 0 || slot >= kPassiveSlots || !passive_[slot].view) {
    return nullptr;
  }
  return passive_[slot].view->GetWebContents();
}

std::optional<int> CluShell::OverlaySlotOf(content::WebContents* contents) {
  if (!contents) {
    return std::nullopt;
  }
  if (contents == overlay_contents()) {
    return -1;
  }
  if (peek_view_ && contents == peek_view_->under_contents()) {
    return kUnderPeekSlot;
  }
  for (int slot = 0; slot < kPassiveSlots; ++slot) {
    if (contents == passive_contents(slot)) {
      return slot;
    }
  }
  return std::nullopt;
}

CluShell::ScopedCreatingMiniWindow::ScopedCreatingMiniWindow() {
  ++g_creating_mini;
}

CluShell::ScopedCreatingMiniWindow::~ScopedCreatingMiniWindow() {
  --g_creating_mini;
}

CluShell::ScopedCreatingBlankWindow::ScopedCreatingBlankWindow() {
  ++g_creating_blank;
}

CluShell::ScopedCreatingBlankWindow::~ScopedCreatingBlankWindow() {
  --g_creating_blank;
}

void CluShell::SetMiniConfirming(bool confirming) {
  if (!mini_ || mini_confirming_ == confirming) {
    return;
  }
  mini_confirming_ = confirming;
  layout_.page_rect = MiniPageRect(layout_.content_size, mini_confirming_,
                                   chrome_.dev_strip);
  shown_page_rect_ = layout_.page_rect;
  browser_view_->InvalidateLayout();
  NotifyChanged(/*urgent=*/false);
}

CluPeekView* CluShell::EnsurePeekView() {
  if (!peek_view_) {
    // Added last, so it sits over the page contents; the overlay widgets stay
    // above it.
    peek_view_ = browser_view_->AddChildView(
        std::make_unique<CluPeekView>(browser_, this));
    peek_view_->SetVisible(false);
  }
  return peek_view_;
}

void CluShell::SetPeekShown(bool shown) {
  if (shown == peek_shown_ || (shown && !peek_view_)) {
    return;
  }
  peek_shown_ = shown;
  browser_view_->InvalidateLayout();
}

void CluShell::SetMultiContentsView(MultiContentsView* view) {
  pane_observations_.RemoveAllObservations();
  multi_contents_view_ = view;
  if (!view) {
    return;
  }
  // The panes sit flush with the page card the frame draws; the 10 DIP resize
  // area between them is the gap.
  view->SetSplitViewInsets(gfx::Insets());
  StyleSplitResizeArea(view, split_chrome_);
  for (ContentsContainerView* container : view->contents_container_views()) {
    if (container) {
      pane_observations_.AddObservation(container);
    }
  }
}

void CluShell::SetSplitChrome(ui::ColorProviderKey::ColorMode chrome) {
  if (split_chrome_ == chrome) {
    return;
  }
  split_chrome_ = chrome;
  if (multi_contents_view_) {
    StyleSplitResizeArea(multi_contents_view_, split_chrome_);
  }
}

void CluShell::SetExtraPanes(std::vector<content::WebContents*> panes,
                             std::vector<double> shares,
                             size_t active,
                             bool stacked) {
  ClearExtraPanes();
  if (panes.size() < 3 || shares.size() != panes.size() ||
      active >= panes.size() || !multi_contents_view_) {
    return;
  }
  // The hosted views sit right above the page so the Peek and the anchors stay
  // over them.
  const std::optional<size_t> page_index =
      browser_view_->GetIndexOf(multi_contents_view_.get());
  size_t insert_at =
      page_index ? *page_index + 1 : browser_view_->children().size();
  // Set before any view attaches: attaching shows its page at once, and a page asleep then loads again
  // (CluWindowMultitask::OnPageDiscarded), which reads SplitPaneRects() while the views are still being added.
  extra_shares_ = std::move(shares);
  extra_active_ = active;
  extra_stacked_ = stacked;
  for (size_t i = 0; i < panes.size(); ++i) {
    extra_panes_.push_back(panes[i]);
    if (i == active || !panes[i]) {
      extra_views_.push_back(nullptr);
      continue;
    }
    auto view = std::make_unique<views::WebView>(panes[i]->GetBrowserContext());
    view->SetWebContents(panes[i]);
    views::WebView* added = browser_view_->AddChildViewAt(std::move(view),
                                                          insert_at++);
    pane_observations_.AddObservation(added);
    extra_views_.push_back(added);
  }
  browser_view_->InvalidateLayout();
  NotifyChanged(/*urgent=*/false);
}

void CluShell::ClearExtraPanes() {
  if (extra_panes_.empty()) {
    return;
  }
  DropExtraViews();
  browser_view_->InvalidateLayout();
  NotifyChanged(/*urgent=*/false);
}

void CluShell::DropExtraViews() {
  std::vector<raw_ptr<views::WebView>> hosted = std::move(extra_views_);
  extra_views_.clear();
  extra_panes_.clear();
  extra_shares_.clear();
  extra_active_ = 0;
  for (raw_ptr<views::WebView>& view : hosted) {
    if (!view) {
      continue;
    }
    views::WebView* webview = view.get();
    view = nullptr;
    // The page leaves this view before Chromium shows it anywhere else.
    webview->SetWebContents(nullptr);
    if (pane_observations_.IsObservingSource(webview)) {
      pane_observations_.RemoveObservation(webview);
    }
    browser_view_->RemoveChildViewT(webview);
  }
}

void CluShell::SetExtraShares(std::vector<double> shares) {
  if (shares.size() != extra_panes_.size() || shares == extra_shares_) {
    return;
  }
  extra_shares_ = std::move(shares);
  browser_view_->InvalidateLayout();
  NotifyChanged(/*urgent=*/false);
}

int CluShell::ExtraPaneRoom(const gfx::Rect& card) const {
  const int count = static_cast<int>(extra_panes_.size());
  const int length = extra_stacked_ ? card.height() : card.width();
  return std::max(0, length - kExtraPaneGap * std::max(0, count - 1));
}

std::vector<gfx::Rect> CluShell::ExtraPaneRects(const gfx::Rect& card) const {
  std::vector<gfx::Rect> rects;
  const int count = static_cast<int>(extra_panes_.size());
  if (count < 3) {
    return rects;
  }
  const int room = ExtraPaneRoom(card);
  int start = 0;
  int used = 0;
  for (int i = 0; i < count; ++i) {
    // Each pane its share; the last pane takes the rounding.
    const int size =
        i == count - 1
            ? std::max(0, room - used)
            : std::clamp(static_cast<int>(room * extra_shares_[i] + 0.5), 0,
                         std::max(0, room - used));
    used += size;
    gfx::Rect pane = extra_stacked_
                         ? gfx::Rect(card.x(), card.y() + start, card.width(),
                                     size)
                         : gfx::Rect(card.x() + start, card.y(), size,
                                     card.height());
    pane.Inset(gfx::Insets::TLBR(std::min(kPaneBarHeight, pane.height()), 0,
                                 0, 0));
    pane.set_width(std::max(pane.width(), 1));
    pane.set_height(std::max(pane.height(), 1));
    rects.push_back(pane);
    start += size + kExtraPaneGap;
  }
  return rects;
}

views::WebView* CluShell::ExtraPaneView(size_t index) const {
  return index < extra_views_.size() ? extra_views_[index].get() : nullptr;
}

std::vector<CluShell::PaneRect> CluShell::SplitPaneRects() {
  std::vector<PaneRect> panes;
  if (!multi_contents_view_ || !frame_view_) {
    return panes;
  }
  if (!extra_panes_.empty()) {
    // Three or four panes: the active page in MultiContentsView, the rest in
    // the hosted views.
    for (size_t i = 0; i < extra_panes_.size(); ++i) {
      // ExtraPaneView(), never extra_views_[i]: while SetExtraPanes() attaches the views, a pane is listed before its
      // view (indexing past the end aborted as a 3-pane split came back on screen with a pane asleep).
      views::View* view = ExtraPaneView(i);
      if (i == extra_active_) {
        view = multi_contents_view_->GetActiveContentsView();
      }
      if (!view || !extra_panes_[i]) {
        continue;
      }
      panes.push_back(PaneRect{.contents = extra_panes_[i].get(),
                               .rect = views::View::ConvertRectToTarget(
                                   view, frame_view_, view->GetLocalBounds())});
    }
    return panes;
  }
  if (!multi_contents_view_->IsInSplitView()) {
    return panes;
  }
  for (ContentsContainerView* container :
       multi_contents_view_->contents_container_views()) {
    ContentsWebView* view = container ? container->contents_view() : nullptr;
    // web_contents(), never GetWebContents(): while a replacing discard swaps a pane's page, its view holds none, and
    // GetWebContents() would build a stray WebContents that is no tab (the actor UI then crashed reading it as one).
    content::WebContents* contents = view ? view->web_contents() : nullptr;
    if (!contents || !container->GetVisible()) {
      continue;
    }
    panes.push_back(PaneRect{.contents = contents,
                             .rect = views::View::ConvertRectToTarget(
                                 view, frame_view_, view->GetLocalBounds())});
  }
  return panes;
}

void CluShell::ShowSplitPage(content::WebContents* contents, size_t index) {
  if (!contents || !multi_contents_view_ || !extra_panes_.empty() ||
      !multi_contents_view_->IsInSplitView() ||
      index >= multi_contents_view_->contents_container_views().size()) {
    return;
  }
  ContentsContainerView* container =
      multi_contents_view_->contents_container_views()[index];
  if (!container || container->contents_view()->web_contents() == contents) {
    return;
  }
  multi_contents_view_->SetWebContentsAtIndex(contents,
                                              static_cast<int>(index));
  NotifyChanged(/*urgent=*/false);
}

void CluShell::OnViewBoundsChanged(views::View* observed_view) {
  NotifyChanged(/*urgent=*/false);
}

void CluShell::OnViewIsDeleting(views::View* observed_view) {
  pane_observations_.RemoveObservation(observed_view);
}

void CluShell::SetPageShown(bool shown) {
  if (page_shown_ == shown) {
    return;
  }
  page_shown_ = shown;
  browser_view_->InvalidateLayout();
  // The hover peek pins open while a hidden sidebar has no page beside it.
  NotifyChanged(/*urgent=*/false);
}

std::vector<ui::Layer*> CluShell::PageLayers() {
  // Each page view draws into its own layer (the ContentsWebView's, the page's renderer layer under it; on Mac too,
  // through NativeViewHostMac's ui::Layer), so its opacity fades the page and its background, never the frame.
  std::vector<ui::Layer*> layers;
  if (multi_contents_view_) {
    for (ContentsContainerView* container :
         multi_contents_view_->contents_container_views()) {
      ContentsWebView* view = container ? container->contents_view() : nullptr;
      if (view && view->layer()) {
        layers.push_back(view->layer());
      }
    }
  }
  for (const raw_ptr<views::WebView>& view : extra_views_) {
    if (view && view->holder() && view->holder()->layer()) {
      layers.push_back(view->holder()->layer());
    }
  }
  return layers;
}

float CluShell::PageLayerOpacityForTesting() {
  float lowest = 1.f;
  for (ui::Layer* layer : PageLayers()) {
    lowest = std::min(lowest, layer->opacity());
  }
  return lowest;
}

void CluShell::SetPageOpacity(float opacity, base::TimeDelta fade) {
  page_opacity_ = std::clamp(std::isfinite(opacity) ? opacity : 1.f,
                             kHiddenPageOpacity, 1.f);
  for (ui::Layer* layer : PageLayers()) {
    ui::LayerAnimator* animator = layer->GetAnimator();
    if (fade.is_zero()) {
      animator->StopAnimatingProperty(ui::LayerAnimationElement::OPACITY);
      layer->SetOpacity(page_opacity_);
      continue;
    }
    ui::ScopedLayerAnimationSettings settings(animator);
    settings.SetTransitionDuration(fade);
    settings.SetTweenType(gfx::Tween::EASE_OUT);
    settings.SetPreemptionStrategy(
        ui::LayerAnimator::IMMEDIATELY_ANIMATE_TO_NEW_TARGET);
    layer->SetOpacity(page_opacity_);
  }
}

void CluShell::SetClient(std::unique_ptr<Client> client) {
  CHECK(!client_);
  client_ = std::move(client);
}

// static
void CluShell::SetClientFactory(ClientFactory factory) {
  g_client_factory = factory;
}

void CluShell::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void CluShell::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

content::KeyboardEventProcessingResult CluShell::PreHandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (event.GetType() != blink::WebInputEvent::Type::kRawKeyDown ||
      !focus_manager_) {
    return content::KeyboardEventProcessingResult::NOT_HANDLED;
  }
  if (under_peek_keys_ && peek_view_ &&
      source == peek_view_->under_contents() && under_peek_keys_.Run(event)) {
    return content::KeyboardEventProcessingResult::HANDLED;
  }
  const ui::Accelerator accelerator =
      ui::GetAcceleratorFromNativeWebKeyboardEvent(event);
  if (focus_manager_->HasPriorityHandler(accelerator) &&
      focus_manager_->ProcessAccelerator(accelerator)) {
    return content::KeyboardEventProcessingResult::HANDLED;
  }
  return content::KeyboardEventProcessingResult::NOT_HANDLED;
}

bool CluShell::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  // Keys the WebUI did not handle go to the browser window's accelerators, as they do from a tab.
  return unhandled_keyboard_event_handler_.HandleKeyboardEvent(
      event, browser_view_->GetFocusManager());
}

void CluShell::DraggableRegionsChanged(
    const std::vector<blink::mojom::DraggableRegionPtr>& regions,
    content::WebContents* contents) {
  if (contents == frame_contents()) {
    drag_region_ = gfx::DraggableRegionsToSkRegion(regions);
  }
}

bool CluShell::IsWindowDragArea(const gfx::Point& point) {
  views::Widget* widget = browser_view_->GetWidget();
  if (!frame_view_ || !frame_view_->GetVisible() || drag_region_.isEmpty() ||
      !widget || widget->IsFullscreen()) {
    return false;
  }
  const gfx::Point in_frame =
      views::View::ConvertPointToTarget(browser_view_, frame_view_, point);
  if (!frame_view_->GetLocalBounds().Contains(in_frame) ||
      !drag_region_.contains(in_frame.x(), in_frame.y())) {
    return false;
  }
  // Only where the frame WebUI itself takes the click: the page view, a Peek or a pane bar over it keep theirs.
  views::View* root = widget->GetRootView();
  views::View* target = root->GetEventHandlerForPoint(
      views::View::ConvertPointToTarget(browser_view_, root, point));
  return target && frame_view_->Contains(target);
}

bool CluShell::HandleContextMenu(content::RenderFrameHost& render_frame_host,
                                 const content::ContextMenuParams& params) {
  // Clu's WebUIs draw their own menus; the page context menu never opens over the sidebar or an overlay. A text field
  // (a rename field, the command bar input) keeps the standard Cut, Copy and Paste menu, as a native field does.
  return !params.is_editable;
}

bool CluShell::PreHandleMouseEvent(content::WebContents* source,
                                   const blink::WebMouseEvent& event) {
  return peek_view_ && client_ && source == peek_view_->under_contents() &&
         client_->PreHandlePeekChromeMouseEvent(event);
}

void CluShell::OnWidgetBoundsChanged(views::Widget* widget,
                                     const gfx::Rect& new_bounds) {
  UpdateOverlayBounds();
}

void CluShell::OnWidgetDestroying(views::Widget* widget) {
  shortcuts_subscription_ = {};
  UnregisterAccelerators();
  browser_widget_observation_.Reset();
}

ShellLayout CluShell::LayoutFor(const gfx::Size& size) const {
  ShellLayout layout = ComputeShellLayout(size, chrome_);
  if (mini_) {
    layout.page_rect =
        MiniPageRect(size, mini_confirming_, chrome_.dev_strip);
    layout.traffic_lights = true;
    layout.hot_zone = std::nullopt;
  }
  return layout;
}

void CluShell::Relayout(bool animate, bool library) {
  const gfx::Rect before = shown_page_rect_;
  StopTween();
  layout_ = LayoutFor(layout_.content_size);
  extension_anchor_id_.clear();
  // The sidebar docks in kSidebarShowMs and leaves in kSidebarHideMs with a page loaded; the Library widens and
  // narrows it over kLibraryMs. With no page open the hide snaps: the sidebar floats in place at once.
  const int ms = library                ? kLibraryMs
                 : layout_.traffic_lights ? kSidebarShowMs
                 : page_shown_          ? kSidebarHideMs
                                        : 0;
  if (animate && ms > 0 && !gfx::Animation::PrefersReducedMotion() &&
      !before.IsEmpty() && before != layout_.page_rect) {
    StartTween(before, layout_.page_rect, ms, /*exponential=*/library);
  } else {
    shown_page_rect_ = layout_.page_rect;
    NotifyChanged(/*urgent=*/false);
  }
  browser_view_->InvalidateLayout();
}

void CluShell::StartTween(const gfx::Rect& from,
                          const gfx::Rect& to,
                          int ms,
                          bool exponential) {
  anim_ = SidebarAnim{.from = from.x(),
                      .to = to.x(),
                      .start_at_ms = NowMs(),
                      .ms = ms,
                      .from_rect = from,
                      .to_rect = to,
                      .exponential = exponential};
  tween_steps_ = 0;
  shown_page_rect_ = from;
  NotifyChanged(/*urgent=*/true);
  views::Widget* widget = browser_view_->GetWidget();
  if (ui::Compositor* compositor = widget ? widget->GetCompositor() : nullptr) {
    tween_driver_ = std::make_unique<TweenDriver>(this, compositor);
  }
  tween_timer_.Start(
      FROM_HERE, base::Milliseconds(ms) + kTweenLandSlack,
      base::BindOnce([](CluShell* shell) { shell->StepTween(NowMsF()); },
                     base::Unretained(this)));
}

void CluShell::StepTween(double now_ms) {
  if (!anim_) {
    return;
  }
  ++tween_steps_;
  const double progress = TweenProgress(*anim_, now_ms);
  shown_page_rect_ = LerpRect(anim_->from_rect, anim_->to_rect, progress);
  browser_view_->InvalidateLayout();
  if (progress >= 1) {
    StopTween();
    NotifyChanged(/*urgent=*/false);
  }
}

void CluShell::StopTween() {
  tween_timer_.Stop();
  tween_driver_.reset();
  if (anim_) {
    anim_.reset();
    shown_page_rect_ = layout_.page_rect;
  }
}

void CluShell::NotifyChanged(bool urgent) {
  // The window buttons follow the sidebar: hidden with it and in focus mode. In the window's own full
  // screen they stay, on the bar macOS slides down (the only close and exit buttons with the sidebar hidden). A
  // window in another's full screen shows none; that window's bar buttons sit over its top row.
  views::Widget* widget = browser_view_->GetWidget();
  views::Widget* host = FullScreenHostOf(widget);
  SetWindowButtonsVisible(
      widget, host ? host == widget : layout_.traffic_lights);
  for (Observer& observer : observers_) {
    observer.OnShellChanged(urgent);
  }
}

void CluShell::CreateOverlay() {
  views::Widget* parent = browser_view_->GetWidget();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.parent = parent->GetNativeView();
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.activatable = views::Widget::InitParams::Activatable::kYes;
  params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
  // The browser view has no size before its first layout, and Mac refuses an empty rect away from the origin. All
  // zeros is allowed; the first layout sets the real bounds (UpdateOverlayBounds).
  const gfx::Rect bounds = browser_view_->GetBoundsInScreen();
  params.bounds = bounds.IsEmpty() ? gfx::Rect() : bounds;
  params.name = "CluTopOverlay";
  overlay_widget_ = std::make_unique<views::Widget>();
  overlay_widget_->Init(std::move(params));

  auto view = std::make_unique<views::WebView>(browser_->GetProfile());
  view->SetProperty(views::kElementIdentifierKey, kCluOverlayWebViewElementId);
  overlay_view_ = overlay_widget_->SetContentsView(std::move(view));
  overlay_view_->GetWebContents()->SetPageBaseBackgroundColor(
      SK_ColorTRANSPARENT);
  LoadCluWebUi(overlay_view_, browser_, this, kCluTopOverlayUrl);
}

void CluShell::CreatePassiveOverlays() {
  views::Widget* parent = browser_view_->GetWidget();
  for (int slot = 0; slot < kPassiveSlots; ++slot) {
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.parent = parent->GetNativeView();
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    params.activatable = views::Widget::InitParams::Activatable::kNo;
    params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
    // All zeros until the first surface opens: Mac refuses an empty rect away from the origin.
    params.bounds = gfx::Rect();
    params.name = "CluPassiveOverlay";
    Passive& passive = passive_[slot];
    passive.widget = std::make_unique<views::Widget>();
    passive.widget->Init(std::move(params));
    auto view = std::make_unique<views::WebView>(browser_->GetProfile());
    view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
    passive.view = passive.widget->SetContentsView(std::move(view));
    passive.view->GetWebContents()->SetPageBaseBackgroundColor(
        SK_ColorTRANSPARENT);
    const std::string url = base::StrCat(
        {kCluPassiveOverlayUrlPrefix, base::NumberToString(slot)});
    LoadCluWebUi(passive.view, browser_, this, url.c_str());
  }
}

void CluShell::UpdateOverlayBounds() {
  const gfx::Rect bounds = browser_view_->GetBoundsInScreen();
  // Mac widgets cannot be zero-sized; a minimized or not yet laid out window keeps the last bounds.
  if (bounds.IsEmpty()) {
    return;
  }
  if (overlay_widget_) {
    // A rect-sized top overlay keeps its place in the window; the overlay WebUI draws its surfaces from that origin
    // (windows[id].overlay.topRect).
    overlay_widget_->SetBounds(
        top_overlay_rect_
            ? gfx::Rect(bounds.origin() + top_overlay_rect_->OffsetFromOrigin(),
                        top_overlay_rect_->size())
            : bounds);
  }
  for (Passive& passive : passive_) {
    if (passive.widget && !passive.rect.IsEmpty()) {
      passive.widget->SetBounds(gfx::Rect(
          bounds.origin() + passive.rect.OffsetFromOrigin(), passive.rect.size()));
    }
  }
  LivePage* live = FindLivePage(live_preview_key_);
  if (live && !live_preview_rect_.IsEmpty()) {
    live->widget->SetBounds(
        gfx::Rect(bounds.origin() + live_preview_rect_.OffsetFromOrigin(),
                  live_preview_rect_.size()));
  }
}

bool HandleBrowserCommand(BrowserWindowInterface* browser, int command_id) {
  CluShell* shell = CluShell::From(browser);
  if (!shell) {
    // Cmd+T in a window without Clu's layout (an undocked DevTools window, a popup): the bar opens in the profile's
    // last active Clu window, where Chromium's own New Tab would add a blank tab.
    if (!browser || command_id != IDC_NEW_TAB) {
      return false;
    }
    // The most recently active one is the point here, as for Chromium's own New Tab.
    BrowserWindowInterface* target = nullptr;
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&](BrowserWindowInterface* other) {
          CluShell* other_shell = CluShell::From(other);
          if (other_shell && other_shell->client() &&
              other->GetProfile() == browser->GetProfile() &&
              other->GetWindow()->IsVisible()) {
            target = other;
          }
          return !target;
        });
    if (!target) {
      return false;
    }
    target->GetWindow()->Activate();
    return CluShell::From(target)->client()->RunCommand("commandbar.newTab");
  }
  // Back, Forward, Reload, Stop, Find and Zoom from Chromium's menu items (picked with the mouse, or their key
  // equivalents) act on a Peek that has focus, not on the tab under it.
  if (const std::string_view page = PageCommandForChromeCommand(command_id);
      !page.empty() && shell->client()) {
    if (std::optional<bool> ran =
            shell->client()->PeekPageCommand(page, /*run=*/true)) {
      return *ran;
    }
  }
  // Chromium runs its own Reload item; on a site whose reloads skip the cache (Developer Mode) Clu runs it instead.
  if (command_id == IDC_RELOAD && shell->client() &&
      shell->client()->ReloadsWithoutCache()) {
    return shell->client()->RunCommand("nav.reload");
  }
  // A Chromium command Clu replaces (Cmd+T from the Dock menu or AppleScript, Chromium's own Ctrl+Tab binding), or
  // an IDC_CLU_* id from Clu's main menu.
  std::string_view id = CluCommandForChromeCommand(command_id);
  // Chromium's Ctrl+Tab and Ctrl+Shift+Tab come from the held chord; Clu's menu items carry IDC_CLU_* ids, and one
  // fired by its key equivalent (the overlay window is key while the command bar is open) is the chord too.
  const bool from_key = command_id == IDC_CYCLE_TO_NEXT_TAB ||
                        command_id == IDC_CYCLE_TO_PREV_TAB ||
                        IsKeyEquivalentInFlight();
  if (id.empty()) {
    if (const CommandSpec* spec = FindCommandByIdc(command_id)) {
      id = spec->id;
    }
  }
  if (id.empty()) {
    return false;
  }
  // The shell's own commands work before the frame WebUI has connected. A Mini window has no sidebar: its client
  // refuses them (MiniCommandOwnerFor()).
  if (id == "sidebar.toggle" && !shell->is_mini()) {
    shell->ToggleSidebar();
    return true;
  }
  if (id == "shell.focusMode" && !shell->is_mini()) {
    shell->ToggleFocusMode();
    return true;
  }
  if (id == "shell.toolbar" && !shell->is_mini()) {
    shell->ToggleToolbar();
    return true;
  }
  if (!shell->client()) {
    return false;
  }
  return from_key ? shell->client()->RunKeyCommand(id)
                  : shell->client()->RunCommand(id);
}

bool IsReservedCommand(BrowserWindowInterface* browser, int command_id) {
  // Router keys Chromium leaves to the page (Cmd+1..9, Cmd+L and Clu's own ids).
  return CluShell::From(browser) && IsReservedChromeCommand(command_id);
}

bool SupportsCluCommand(BrowserWindowInterface* browser, int command_id) {
  // Asked while the Browser is built too, before its window (and shell) exist:
  // every normal window gets the Clu layout, and so does the popup Clu makes as
  // a Mini window.
  if (!browser || !FindCommandByIdc(command_id)) {
    return false;
  }
  if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL) {
    return true;
  }
  const CluShell* shell = CluShell::From(browser);
  return browser->GetType() == BrowserWindowInterface::TYPE_POPUP &&
         ((shell && shell->is_mini()) || IsCreatingMiniWindow());
}

bool IsCluCommandEnabled(BrowserWindowInterface* browser, int command_id) {
  CluShell* shell = CluShell::From(browser);
  const CommandSpec* spec = FindCommandByIdc(command_id);
  return shell && spec && shell->client() &&
         shell->client()->CanRunCommand(spec->id);
}

bool OverrideCommandEnabled(BrowserWindowInterface* browser,
                            int command_id,
                            bool* enabled) {
  const std::string_view page = PageCommandForChromeCommand(command_id);
  CluShell* shell = page.empty() ? nullptr : CluShell::From(browser);
  if (!shell || !shell->client()) {
    return false;
  }
  const std::optional<bool> can =
      shell->client()->PeekPageCommand(page, /*run=*/false);
  if (!can) {
    return false;
  }
  *enabled = *can;
  return true;
}

bool KeepsCommandEnabled(BrowserWindowInterface* browser, int command_id) {
  // Asked while the Browser is built too, before its window (and shell) exist: every normal window gets the Clu
  // layout.
  return browser && command_id == IDC_RESTORE_TAB &&
         browser->GetType() == BrowserWindowInterface::TYPE_NORMAL;
}

views::View* GetBubbleAnchorView(BrowserWindowInterface* browser) {
  CluShell* shell = CluShell::From(browser);
  return shell ? shell->anchor_view() : nullptr;
}

views::View* GetDownloadBubbleAnchorView(BrowserWindowInterface* browser) {
  CluShell* shell = CluShell::From(browser);
  return shell ? shell->DownloadBubbleAnchor() : nullptr;
}

views::View* GetExtensionPopupAnchorView(BrowserWindowInterface* browser,
                                         const std::string& action_id) {
  CluShell* shell = CluShell::From(browser);
  return shell ? shell->ExtensionPopupAnchorFor(action_id) : nullptr;
}

bool IsCreatingMiniWindow() {
  return g_creating_mini > 0;
}

}  // namespace clu
