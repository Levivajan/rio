// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/notch/clu_notch_controller.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include <string>
#include <utility>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "clu/browser/commands/clu_shortcuts.h"
#include "clu/browser/notch/clu_notch_rules.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/views/frame/clu_ui_zoom.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/mac/coordinate_conversion.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "url/gurl.h"

namespace clu {

namespace {

// The overlay WebUI as a notch host: the top layer of the window it binds to, rendering only its notch part
// (src/renderer/overlay/notch). `notch=0` tells the bar it dropped from the top center with no notch to grow from.
constexpr char kCommandUrl[] =
    "chrome://clu-overlay/?layer=top&host=notch&part=command&notch=";
constexpr char kNowPlayingUrl[] =
    "chrome://clu-overlay/?layer=top&host=notch&part=now-playing";

constexpr base::TimeDelta kNowPlayingInterval = base::Seconds(1);

CluNotchController*& Instance() {
  static CluNotchController* instance = nullptr;
  return instance;
}

NotchScreen NotchScreenFor(NSScreen* screen) {
  NotchScreen out;
  if (!screen) {
    return out;
  }
  out.bounds = gfx::ScreenRectFromNSRect(screen.frame);
  out.work_area = gfx::ScreenRectFromNSRect(screen.visibleFrame);
  if (@available(macOS 12.0, *)) {
    out.safe_area_top = static_cast<int>(screen.safeAreaInsets.top);
    out.aux_left_width =
        static_cast<int>(NSWidth(screen.auxiliaryTopLeftArea));
    out.aux_right_width =
        static_cast<int>(NSWidth(screen.auxiliaryTopRightArea));
  }
  return out;
}

// The screen whose notch shows now playing: the first with one (the built-in display), or nil.
NSScreen* NotchedScreen() {
  for (NSScreen* screen in NSScreen.screens) {
    if (ComputeNotch(NotchScreenFor(screen)).has_notch) {
      return screen;
    }
  }
  return nil;
}

// The frontmost app fills `screen`: a normal-level window on screen the size of its frame, or of the frame below the
// camera housing on a notched screen (IsFullScreenWindowRect). Bounds come without Screen Recording permission; names
// are never read.
bool ScreenHasFullScreenWindow(NSScreen* screen) {
  const NotchScreen notch_screen = NotchScreenFor(screen);
  base::apple::ScopedCFTypeRef<CFArrayRef> windows(CGWindowListCopyWindowInfo(
      kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements,
      kCGNullWindowID));
  NSArray* list = base::apple::CFToNSPtrCast(windows.get());
  for (NSDictionary* info in list) {
    NSNumber* layer =
        base::apple::ObjCCast<NSNumber>(info[base::apple::CFToNSPtrCast(kCGWindowLayer)]);
    NSDictionary* bounds = base::apple::ObjCCast<NSDictionary>(
        info[base::apple::CFToNSPtrCast(kCGWindowBounds)]);
    CGRect rect;
    if (!layer || layer.intValue != 0 || !bounds ||
        !CGRectMakeWithDictionaryRepresentation(
            base::apple::NSToCFPtrCast(bounds), &rect)) {
      continue;
    }
    if (IsFullScreenWindowRect(gfx::Rect(rect), notch_screen)) {
      return true;
    }
  }
  return false;
}

// The last active normal Rio window (never a Mini window), or null.
BrowserWindowInterface* LastNormalWindow() {
  BrowserWindowInterface* browser = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&browser](BrowserWindowInterface* candidate) {
        CluShell* shell = CluShell::From(candidate);
        if (shell && !shell->is_mini()) {
          browser = candidate;
          return false;
        }
        return true;
      });
  return browser;
}

}  // namespace

struct CluNotchController::Mac {
  // The app that was frontmost when the chord was pressed, unless it was Rio.
  NSRunningApplication* __strong previous_app;
  // NSEvent monitors (another app's pointer, and Rio's own) while the pill shows.
  id __strong global_mouse_monitor;
  id __strong local_mouse_monitor;
};

// A borderless, transparent panel above the menu bar on every Space (and beside full screen apps), hosting one
// overlay document bound to a Rio window.
//
// The command panel is activatable (it takes the bar's keys) and tells `on_deactivated` when it loses key status, so
// a click into another app ends the session as Spotlight does. The now playing panel never activates: it floats as a
// nonactivating panel (activation independence), so its buttons work without taking focus from the app in front.
class CluNotchController::Panel : public views::WidgetDelegate,
                                  public views::WidgetObserver {
 public:
  Panel(BrowserWindowInterface* browser,
        const std::string& url,
        const gfx::Rect& bounds,
        bool activatable,
        base::RepeatingCallback<void(BrowserWindowInterface*)> on_closed,
        base::RepeatingClosure on_deactivated = {})
      : browser_(browser), url_(url), on_deactivated_(std::move(on_deactivated)) {
    SetCanResize(false);
    SetCanMaximize(false);
    SetCanMinimize(false);
    browser_close_subscription_ =
        browser->RegisterBrowserDidClose(std::move(on_closed));

    // The window's own profile, as CluShell's overlay: a private window's bar reads no regular history.
    Profile* profile = browser->GetProfile();
    web_view_ = SetContentsView(std::make_unique<views::WebView>(profile));

    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    params.delegate = this;
    params.name = "CluNotchPanel";
    params.bounds = bounds;
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
    params.z_order = activatable ? ui::ZOrderLevel::kFloatingUIElement
                                 : ui::ZOrderLevel::kFloatingWindow;
    params.visible_on_all_workspaces = true;
    params.activatable = activatable
                             ? views::Widget::InitParams::Activatable::kYes
                             : views::Widget::InitParams::Activatable::kNo;
    widget_ = std::make_unique<views::Widget>();
    widget_->Init(std::move(params));
    if (!activatable) {
      widget_->SetActivationIndependence(true);
    }
    widget_observation_.Observe(widget_.get());

    NSWindow* window = widget_->GetNativeWindow().GetNativeNSWindow();
    // Over the menu bar, so the panel meets the notch; on every Space and over full screen apps' Spaces.
    window.level = NSStatusWindowLevel + 1;
    window.collectionBehavior = window.collectionBehavior |
                                NSWindowCollectionBehaviorCanJoinAllSpaces |
                                NSWindowCollectionBehaviorFullScreenAuxiliary |
                                NSWindowCollectionBehaviorStationary;
    window.hasShadow = NO;
    // Out of screenshots and screen sharing where macOS honors it: the pill and the card name what plays.
    window.sharingType = NSWindowSharingNone;

    content::WebContents* contents = web_view_->GetWebContents();
    contents->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
    webui::SetBrowserWindowInterface(contents, browser);
    CluUiZoomLock::Lock(contents);
    web_view_->LoadInitialURL(GURL(url));
  }

  Panel(const Panel&) = delete;
  Panel& operator=(const Panel&) = delete;

  ~Panel() override {
    widget_observation_.Reset();
    browser_close_subscription_ = {};
    web_view_ = nullptr;
    widget_.reset();
  }

  BrowserWindowInterface* browser() { return browser_; }
  const std::string& url() const { return url_; }
  views::Widget* widget() { return widget_.get(); }
  content::WebContents* contents() {
    return web_view_ ? web_view_->web_contents() : nullptr;
  }
  void Focus() {
    if (web_view_) {
      web_view_->RequestFocus();
    }
  }

  // views::WidgetObserver:
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override {
    if (!active && on_deactivated_) {
      on_deactivated_.Run();
    }
  }

 private:
  const raw_ptr<BrowserWindowInterface> browser_;
  const std::string url_;
  base::RepeatingClosure on_deactivated_;
  base::CallbackListSubscription browser_close_subscription_;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::WebView> web_view_ = nullptr;
};

// static
CluNotchController* CluNotchController::Get() {
  return Instance();
}

// static
void CluNotchController::EnsureCreated() {
  if (!Instance() && CluAppSettings::Get()) {
    // Lives for the process, as CluAppSettings does.
    Instance() = new CluNotchController();
  }
}

// static
BrowserWindowInterface* CluNotchController::BrowserFor(
    content::WebContents* contents) {
  CluNotchController* self = Instance();
  if (!self || !contents) {
    return nullptr;
  }
  for (Panel* panel :
       {self->command_panel_.get(), self->now_playing_panel_.get()}) {
    if (panel && panel->contents() == contents) {
      return panel->browser();
    }
  }
  return nullptr;
}

CluNotchController::CluNotchController() : mac_(std::make_unique<Mac>()) {
  settings_observation_.Observe(CluAppSettings::Get());
  Apply();
}

CluNotchController::~CluNotchController() {
  SetChord(std::nullopt);
  HideNowPlaying();
  CloseCommandPanel();
  if (Instance() == this) {
    Instance() = nullptr;
  }
}

void CluNotchController::OnAppSettingsChanged() {
  Apply();
}

void CluNotchController::Apply() {
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings) {
    return;
  }
  if (settings->GetBool(kBetaNotchCommandBarKey)) {
    const base::DictValue global = settings->Global();
    const base::DictValue* custom = global.FindDict(kShortcutsCustomKey);
    const base::DictValue none;
    SetChord(NotchCommandBarChord(custom ? *custom : none));
    // Warm the panel after this task, so the first press finds the bar loaded (no window may be done yet).
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&CluNotchController::WarmCommandPanel,
                                  weak_ptr_factory_.GetWeakPtr()));
  } else {
    SetChord(std::nullopt);
    // The session the panel shows ends with it, so no window keeps a bar nobody can see.
    if (command_showing_ && command_panel_) {
      if (CluWindowState* state =
              CluWindowState::GetOrCreate(command_panel_->browser())) {
        state->CloseCommandBar();
      }
    }
    CloseCommandPanel();
  }
  if (settings->GetBool(kBetaNotchNowPlayingKey)) {
    if (!now_playing_timer_.IsRunning()) {
      now_playing_timer_.Start(FROM_HERE, kNowPlayingInterval, this,
                               &CluNotchController::UpdateNowPlaying);
      UpdateNowPlaying();
    }
  } else {
    now_playing_timer_.Stop();
    HideNowPlaying();
  }
}

void CluNotchController::SetChord(std::optional<CommandAccelerator> chord) {
  const bool same =
      chord.has_value() == registered_.has_value() &&
      (!chord || (chord->key == registered_->key &&
                  chord->modifiers == registered_->modifiers));
  if (same) {
    return;
  }
  ui::GlobalAcceleratorListener* listener =
      ui::GlobalAcceleratorListener::GetInstance();
  if (!listener) {
    registered_.reset();
    return;
  }
  if (registered_) {
    listener->UnregisterAccelerator(
        ui::Accelerator(registered_->key, registered_->modifiers), this);
    registered_.reset();
  }
  // Another app holding the chord leaves the bar without one; Rio keeps working.
  if (chord && listener->RegisterAccelerator(
                   ui::Accelerator(chord->key, chord->modifiers), this)) {
    registered_ = chord;
  }
}

void CluNotchController::OnKeyPressed(const ui::Accelerator& accelerator) {
  ToggleCommandBar();
}

void CluNotchController::ExecuteCommand(const std::string& accelerator_group_id,
                                        const std::string& command_id) {}

void CluNotchController::ToggleCommandBar() {
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings || !settings->GetBool(kBetaNotchCommandBarKey)) {
    return;
  }
  if (command_showing_ && command_panel_) {
    CluWindowState* state =
        CluWindowState::GetOrCreate(command_panel_->browser());
    if (state && state->command_session() && state->command_in_notch()) {
      // Closing the session lands in OnCommandBarClosed, which hides the panel and returns focus.
      state->CloseCommandBar();
    } else {
      HideCommandPanel();
    }
    return;
  }

  BrowserWindowInterface* browser = LastNormalWindow();
  if (!browser) {
    // Rio runs with no window (the last one closed): a new window of the last used profile takes the session. A
    // profile that isn't loaded loads off the UI thread first (loading it here would block on its disk checks). A
    // profile forced sign-in locked gets no window: Chromium's Profile Picker opens instead.
    ProfileManager* profile_manager = g_browser_process->profile_manager();
    if (profile_manager &&
        profiles::IsProfileLocked(profile_manager->GetLastUsedProfileDir())) {
      CluSpacesService::ShowLockedProfilePicker();
      return;
    }
    Profile* profile = ProfileManager::GetLastUsedProfileIfLoaded();
    if (!profile) {
      if (ProfileManager* profiles = profile_manager) {
        profiles->LoadProfileByPath(
            profiles->GetLastUsedProfileDir(), /*incognito=*/false,
            base::BindOnce(
                [](base::WeakPtr<CluNotchController> self, Profile* loaded) {
                  if (!self || !loaded || LastNormalWindow()) {
                    return;
                  }
                  if (!CluSpacesService::CanOpenWindow(*loaded)) {
                    if (profiles::IsProfileLocked(loaded->GetPath())) {
                      CluSpacesService::ShowLockedProfilePicker();
                    }
                    return;
                  }
                  chrome::OpenEmptyWindow(
                      loaded, /*should_trigger_session_restore=*/false);
                  if (LastNormalWindow()) {
                    self->ToggleCommandBar();
                  }
                },
                weak_ptr_factory_.GetWeakPtr()));
      }
      return;
    }
    if (!profile->IsOffTheRecord()) {
      browser = chrome::OpenEmptyWindow(profile,
                                        /*should_trigger_session_restore=*/false);
    }
    if (!browser || !CluShell::From(browser)) {
      return;
    }
  }
  CluWindowState* state = CluWindowState::GetOrCreate(browser);
  if (!state) {
    return;
  }

  NSRunningApplication* front = NSWorkspace.sharedWorkspace.frontmostApplication;
  mac_->previous_app =
      front && ![front isEqual:NSRunningApplication.currentApplication] ? front
                                                                        : nil;

  // The screen the user is on: the one with the key window, else the pointer's.
  const NotchScreen notch_screen = NotchScreenFor(NSScreen.mainScreen);
  EnsureCommandPanel(browser, ComputeNotch(notch_screen).has_notch);
  command_panel_->widget()->SetBounds(CommandPanelBounds(notch_screen));
  command_showing_ = true;
  state->OpenCommandBarInNotch(base::BindOnce(
      &CluNotchController::OnCommandBarClosed, weak_ptr_factory_.GetWeakPtr(),
      ++command_generation_));

  // The panel takes the keys at once; Rio's own windows stay where they are (the session stays out of their overlay).
  [NSApp activateIgnoringOtherApps:YES];
  command_panel_->widget()->Show();
  command_panel_->widget()->Activate();
  command_panel_->Focus();
}

void CluNotchController::WarmCommandPanel() {
  CluAppSettings* settings = CluAppSettings::Get();
  if (!settings || !settings->GetBool(kBetaNotchCommandBarKey) ||
      command_panel_) {
    return;
  }
  if (BrowserWindowInterface* browser = LastNormalWindow()) {
    EnsureCommandPanel(
        browser,
        ComputeNotch(NotchScreenFor(NSScreen.mainScreen)).has_notch);
  }
}

void CluNotchController::EnsureCommandPanel(BrowserWindowInterface* browser,
                                            bool has_notch) {
  const std::string url = std::string(kCommandUrl) + (has_notch ? "1" : "0");
  // The warm panel serves the press when it shows the same window's document for the same kind of screen.
  if (command_panel_ && command_panel_->browser() == browser &&
      command_panel_->url() == url) {
    return;
  }
  CloseCommandPanel();
  base::WeakPtr<CluNotchController> weak = weak_ptr_factory_.GetWeakPtr();
  // Hidden until a press shows it: its document loads now, so the first keys reach the bar's input.
  command_panel_ = std::make_unique<Panel>(
      browser, url, CommandPanelBounds(NotchScreenFor(NSScreen.mainScreen)),
      /*activatable=*/true,
      base::BindRepeating(&CluNotchController::OnBrowserClosed, weak),
      base::BindRepeating(&CluNotchController::OnCommandPanelDeactivated,
                          weak));
}

void CluNotchController::OnCommandPanelDeactivated() {
  if (!command_showing_ || !command_panel_) {
    return;
  }
  // A click into another app or window: the session ends, as Spotlight's does. Focus stays where the click put it.
  mac_->previous_app = nil;
  CluWindowState* state =
      CluWindowState::GetOrCreate(command_panel_->browser());
  if (state && state->command_session() && state->command_in_notch()) {
    state->CloseCommandBar();
  } else {
    HideCommandPanel();
  }
}

void CluNotchController::OnCommandBarClosed(int generation, bool ran_result) {
  // A newer press opened another session since this one ended.
  if (generation != command_generation_ || !command_panel_) {
    return;
  }
  BrowserWindowInterface* browser = command_panel_->browser();
  NSRunningApplication* previous_app = mac_->previous_app;
  mac_->previous_app = nil;
  HideCommandPanel();
  if (ran_result) {
    // The result already ran (the session closes first, then acts): its window comes forward.
    browser->GetWindow()->Activate();
  } else if (previous_app) {
    [previous_app activateWithOptions:0];
  }
}

void CluNotchController::HideCommandPanel() {
  command_showing_ = false;
  if (command_panel_) {
    command_panel_->widget()->Hide();
  }
}

void CluNotchController::CloseCommandPanel() {
  command_showing_ = false;
  DisposePanel(std::move(command_panel_));
}

// static
void CluNotchController::DisposePanel(std::unique_ptr<Panel> panel) {
  if (!panel) {
    return;
  }
  // The close may come from the panel's own document (Escape in the bar), so its WebContents goes after this task.
  panel->widget()->Hide();
  base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                             std::move(panel));
}

// static
bool CluNotchController::SharesScreen(BrowserWindowInterface* browser) {
  scoped_refptr<MediaStreamCaptureIndicator> capture =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  if (!capture) {
    return false;
  }
  const auto sharing = [&capture](content::WebContents* contents) {
    return contents && (capture->IsCapturingDisplay(contents) ||
                        capture->IsCapturingWindow(contents));
  };
  TabStripModel* tabs = browser->GetTabStripModel();
  for (int i = 0; i < tabs->count(); ++i) {
    if (sharing(tabs->GetWebContentsAt(i))) {
      return true;
    }
  }
  // A Peek's page has no tab.
  CluWindowState* state = CluWindowState::GetOrCreate(browser);
  return state && state->has_multitask() && state->multitask().has_peek() &&
         sharing(state->multitask().peek().page());
}

void CluNotchController::UpdateNowPlaying() {
  CluAppSettings* settings = CluAppSettings::Get();
  NSScreen* screen = NotchedScreen();
  const NotchScreen notch_screen = NotchScreenFor(screen);

  NowPlayingInputs inputs;
  inputs.switch_on = settings && settings->GetBool(kBetaNotchNowPlayingKey);
  inputs.has_notch = screen != nil;
  BrowserWindowInterface* playing = nullptr;
  std::string playing_tab_id;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        CluShell* shell = CluShell::From(browser);
        if (!shell) {
          return true;
        }
        if (browser->GetWindow()->IsFullscreen()) {
          inputs.full_screen = true;
        }
        // The document's rule, in C++: a normal window's media card state (playing heard media, or paused from the
        // card), the most recently active window first. Mini windows publish no tabs to their documents.
        CluWindowState* state = CluWindowState::GetOrCreate(browser);
        if (!playing && !shell->is_mini() && state && state->has_multitask()) {
          const std::optional<std::string> tab_id =
              state->multitask().media_cards().NowPlaying(
                  [state](std::string_view id) {
                    tabs::TabInterface* tab = state->FindTab(id);
                    return tab && tab->GetContents()->IsAudioMuted();
                  });
          if (tab_id && state->FindTab(*tab_id)) {
            playing = browser;
            playing_tab_id = *tab_id;
          }
        }
        if (SharesScreen(browser)) {
          inputs.screen_sharing = true;
        }
        return true;
      });
  inputs.playing = playing != nullptr;
  if (screen && !inputs.full_screen) {
    inputs.full_screen = ScreenHasFullScreenWindow(screen);
  }

  if (!ShouldShowNowPlaying(inputs)) {
    HideNowPlaying();
    return;
  }
  const gfx::Rect pill = NowPlayingPillBounds(notch_screen);
  // The document shows this tab (host.ts reads `tab`), the one C++ picked, so it never renders an empty panel.
  const std::string url = base::StrCat(
      {kNowPlayingUrl, "&pw=", base::NumberToString(pill.width()),
       "&ph=", base::NumberToString(pill.height()), "&tab=",
       base::EscapeQueryParamValue(playing_tab_id, /*use_plus=*/false)});
  // Another tab plays, or the screen changed size (a resolution switch): the pill starts over there.
  if (now_playing_panel_ && (now_playing_panel_->browser() != playing ||
                             now_playing_panel_->url() != url)) {
    HideNowPlaying();
  }
  pill_bounds_ = pill;
  expanded_bounds_ = NowPlayingExpandedBounds(notch_screen);
  if (!now_playing_panel_) {
    now_playing_expanded_ = false;
    // The document keeps the pill this size when the card opens under it.
    now_playing_panel_ = std::make_unique<Panel>(
        playing, url, pill_bounds_, /*activatable=*/false,
        base::BindRepeating(&CluNotchController::OnBrowserClosed,
                            weak_ptr_factory_.GetWeakPtr()));
    now_playing_panel_->widget()->ShowInactive();
    base::WeakPtr<CluNotchController> weak = weak_ptr_factory_.GetWeakPtr();
    mac_->global_mouse_monitor = [NSEvent
        addGlobalMonitorForEventsMatchingMask:NSEventMaskMouseMoved
                                      handler:^(NSEvent* event) {
                                        if (weak) {
                                          weak->OnMouseMoved();
                                        }
                                      }];
    mac_->local_mouse_monitor = [NSEvent
        addLocalMonitorForEventsMatchingMask:NSEventMaskMouseMoved
                                     handler:^NSEvent*(NSEvent* event) {
                                       if (weak) {
                                         weak->OnMouseMoved();
                                       }
                                       return event;
                                     }];
    return;
  }
  // The pill moved with its screen (a display arrangement change): follow the notch.
  now_playing_panel_->widget()->SetBounds(now_playing_expanded_ ? expanded_bounds_
                                                                : pill_bounds_);
}

void CluNotchController::HideNowPlaying() {
  if (mac_->global_mouse_monitor) {
    [NSEvent removeMonitor:mac_->global_mouse_monitor];
    mac_->global_mouse_monitor = nil;
  }
  if (mac_->local_mouse_monitor) {
    [NSEvent removeMonitor:mac_->local_mouse_monitor];
    mac_->local_mouse_monitor = nil;
  }
  now_playing_expanded_ = false;
  DisposePanel(std::move(now_playing_panel_));
}

void CluNotchController::OnMouseMoved() {
  if (!now_playing_panel_) {
    return;
  }
  const gfx::Point point = gfx::ScreenPointFromNSPoint(NSEvent.mouseLocation);
  const bool expand = now_playing_expanded_ ? expanded_bounds_.Contains(point)
                                            : pill_bounds_.Contains(point);
  if (expand == now_playing_expanded_) {
    return;
  }
  now_playing_expanded_ = expand;
  // The document reads its own height to show the pill or the card (src/renderer/overlay/notch).
  now_playing_panel_->widget()->SetBounds(expand ? expanded_bounds_
                                                 : pill_bounds_);
}

void CluNotchController::OnBrowserClosed(BrowserWindowInterface* browser) {
  if (command_panel_ && command_panel_->browser() == browser) {
    CloseCommandPanel();
  }
  if (now_playing_panel_ && now_playing_panel_->browser() == browser) {
    HideNowPlaying();
  }
}

views::Widget* CluNotchController::command_panel_for_testing() {
  return command_showing_ && command_panel_ ? command_panel_->widget()
                                            : nullptr;
}

views::Widget* CluNotchController::warm_command_panel_for_testing() {
  return command_panel_ ? command_panel_->widget() : nullptr;
}

views::Widget* CluNotchController::now_playing_panel_for_testing() {
  return now_playing_panel_ ? now_playing_panel_->widget() : nullptr;
}

}  // namespace clu
