// Copyright 2026 The Rio Authors. All rights reserved.

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "clu/browser/ui/views/frame/clu_layout.h"
#include "clu/browser/ui/views/frame/clu_look.h"
#include "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/widget/widget.h"

// AppKit's private reveal amount of a titlebar accessory, 0 (hidden) to 1 (shown), as
// components/remote_cocoa/app_shim/immersive_mode_controller_cocoa.mm declares it. AppKit sets it on every step of the
// full-screen titlebar's slide.
@interface NSTitlebarAccessoryViewController ()
- (double)revealAmount;
- (void)setRevealAmount:(double)revealAmount;
@end

// An empty accessory in the window's titlebar. In full screen the titlebar lives in its own window above the
// screen's top, and AppKit slides that window down with the menu bar when the pointer reaches the top; the accessory
// moves with it and hears each step. While it is there, the window keeps Rio's titlebar height on that bar
// (BrowserWindowFrame's _titlebarHeight, chromium/patches), so AppKit centers the window buttons 23.75 pt below the
// menu bar, on the top row's line, the same way it puts them on the row outside full screen.
@interface CluTitlebarRevealController : NSTitlebarAccessoryViewController
- (instancetype)initWithWindow:(NSWindow*)window
                      callback:(base::RepeatingCallback<void(int, int)>)callback;
- (void)stop;
- (void)report;
- (void)stopWatchingBar;
@end

namespace {

// AppKit draws the full-screen titlebar opaque (white in light mode, grey in dark) across the whole screen. The
// window's own content (the sidebar's tint, the page card) shows through instead, and the window buttons float on it.
void ClearBackground(NSView* view) {
  // The material view, and AppKit's private titlebar background and decoration views that draw the solid fill.
  NSString* name = NSStringFromClass([view class]);
  if ([view isKindOfClass:[NSVisualEffectView class]] ||
      [name containsString:@"TitlebarBackground"] ||
      [name containsString:@"TitlebarDecoration"]) {
    view.hidden = YES;
    return;
  }
  if (@available(macOS 26, *)) {
    if ([view isKindOfClass:[NSGlassEffectView class]]) {
      view.hidden = YES;
      return;
    }
  }
  for (NSView* child in view.subviews) {
    ClearBackground(child);
  }
}

// And AppKit's bar window reaches far below the buttons (104 pt under a 30 pt menu bar). Nothing of
// it may show as a band: no fill, no material, no separator and no shadow along its bottom edge, on every step of the
// slide (AppKit lays the titlebar out again as it moves).
void ClearFullScreenTitlebar(NSWindow* browser_window, NSWindow* bar) {
  browser_window.titlebarAppearsTransparent = YES;
  browser_window.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
  bar.opaque = NO;
  bar.backgroundColor = NSColor.clearColor;
  bar.hasShadow = NO;
  ClearBackground(bar.contentView);
}

// Where the window buttons' center sits below the browser window's top now, in points, or nullopt when they are not
// on the bar. AppKit slides the bar window down by the menu bar's height and the titlebar inside it at once, so only
// the button's place on screen tells where it is.
std::optional<CGFloat> ButtonCenterBelowTop(NSWindow* browser_window,
                                            NSWindow* bar) {
  NSButton* close = [browser_window standardWindowButton:NSWindowCloseButton];
  if (!close || close.window != bar) {
    return std::nullopt;
  }
  const NSRect on_screen =
      [bar convertRectToScreen:[close convertRect:close.bounds toView:nil]];
  return NSMaxY(browser_window.frame) - NSMidY(on_screen);
}

}  // namespace

@implementation CluTitlebarRevealController {
  NSWindow* __weak _browserWindow;
  NSWindow* __weak _clearedBar;
  id _barMoveObserver;
  base::RepeatingCallback<void(int, int)> _callback;
  double _reveal;
  int _covered;
  int _barBottom;
  // The menu bar's full height over this window, read from the bar window's top once a reveal
  // completes (AppKit's menu bar height before the first one), 0 while unknown.
  CGFloat _menuBarHeight;
}

- (instancetype)initWithWindow:(NSWindow*)window
                      callback:(base::RepeatingCallback<void(int, int)>)callback {
  if ((self = [super init])) {
    _browserWindow = window;
    _callback = std::move(callback);
    self.view = [[NSView alloc] initWithFrame:NSZeroRect];
    self.layoutAttribute = NSLayoutAttributeBottom;
    self.fullScreenMinHeight = 0;
    // Recorded now, as Chromium's immersive mode does: an autohiding menu bar reads 0 once full screen settles.
    _menuBarHeight = std::max<CGFloat>(
        0, [[[NSApplication sharedApplication] mainMenu] menuBarHeight]);
  }
  return self;
}

- (void)stop {
  _callback.Reset();
  // An accessory left on a closing window does no more work when AppKit moves its bar.
  _browserWindow = nil;
  [self stopWatchingBar];
}

- (void)dealloc {
  [self stopWatchingBar];
}

- (void)stopWatchingBar {
  if (_barMoveObserver) {
    [NSNotificationCenter.defaultCenter removeObserver:_barMoveObserver];
    _barMoveObserver = nil;
  }
}

- (void)setRevealAmount:(double)revealAmount {
  [super setRevealAmount:revealAmount];
  _reveal = std::isfinite(revealAmount) ? std::clamp(revealAmount, 0.0, 1.0)
                                        : 0;
  NSWindow* bar = self.view.window;
  if (bar && bar != _browserWindow && _browserWindow &&
      (_reveal > 0 || bar != _clearedBar)) {
    ClearFullScreenTitlebar(_browserWindow, bar);
  }
  if (bar && bar != _browserWindow && bar != _clearedBar && _browserWindow) {
    _clearedBar = bar;
    // AppKit can move the bar after the last step of the reveal; the row follows it there.
    [self stopWatchingBar];
    __weak CluTitlebarRevealController* weak_self = self;
    _barMoveObserver = [NSNotificationCenter.defaultCenter
        addObserverForName:NSWindowDidMoveNotification
                    object:bar
                     queue:nil
                usingBlock:^(NSNotification* notification) {
                  [weak_self report];
                }];
  }
  [self report];
}

- (void)report {
  // How far the top row moves down is the menu bar's height on this screen at this step of the slide, read live
  // from the bar window's top edge (AppKit slides the menu bar and the bar window down together, the bar window right
  // under it: 24 pt, 30 pt, or taller under a camera housing). The bar is clear, so nothing else covers the row,
  // and the window buttons on it center on the moved row (Rio's titlebar height, above). A card with no sidebar row to
  // hold the window buttons also clears their row. Outside full screen the accessory sits in the browser window
  // itself, which covers nothing.
  NSWindow* bar = self.view.window;
  clu::TitlebarReveal reveal;
  if (bar && bar != _browserWindow && _browserWindow && _reveal > 0) {
    const std::optional<CGFloat> center =
        ButtonCenterBelowTop(_browserWindow, bar);
    const CGFloat edge = NSMaxY(_browserWindow.frame) - NSMaxY(bar.frame);
    // Mid-slide the bar window's top trails the menu bar (the bar 12 pt down over a row that had not
    // moved, the window buttons 8 pt off it), so the row follows the menu bar's own edge, the reveal amount times its
    // full height. Once the reveal completes the bar window's top is that edge, and gives the height for next time.
    if (_reveal >= 1 && std::isfinite(edge)) {
      _menuBarHeight = std::clamp<CGFloat>(edge, 0, 200);
    } else if (NSScreen* screen = _browserWindow.screen) {
      // A window placed under a camera housing has the menu bar above it, none of it over the window.
      _menuBarHeight = std::min(
          _menuBarHeight,
          std::max<CGFloat>(0, NSMaxY(_browserWindow.frame) -
                                   (NSMaxY(screen.frame) - _menuBarHeight)));
    }
    reveal = clu::MeasureTitlebarReveal(
        static_cast<float>(edge),
        center ? std::optional<float>(static_cast<float>(*center))
               : std::nullopt,
        _reveal, static_cast<float>(_menuBarHeight));
  }
  const int covered = reveal.row_shift;
  const int bar_bottom = reveal.bar_bottom;
  if (covered == _covered && bar_bottom == _barBottom) {
    return;
  }
  _covered = covered;
  _barBottom = bar_bottom;
  if (_callback) {
    _callback.Run(covered, bar_bottom);
  }
}

@end

// What a guest that joined a full-screen window's space (clu::JoinFullScreenOf()) changes on that host, undone
// by -stop. Kept on the guest's NSWindow.
@interface CluFullScreenJoin : NSObject
- (instancetype)initWithHost:(NSWindow*)host
                       guest:(NSWindow*)guest
                  onHostExit:(base::OnceClosure)onHostExit;
- (BOOL)active;
- (void)releaseFocus;
- (void)hostClosing;
- (void)stop;
@end

namespace {

char kFullScreenJoinKey;

CluFullScreenJoin* JoinOn(NSWindow* guest) {
  return guest ? objc_getAssociatedObject(guest, &kFullScreenJoinKey) : nil;
}

// Another guest's join on `host`, other than `except` (a third profile joins before the one it replaces leaves).
CluFullScreenJoin* OtherJoinOn(NSWindow* host, CluFullScreenJoin* except) {
  for (NSWindow* child in host.childWindows) {
    CluFullScreenJoin* join = JoinOn(child);
    if (join && join != except && [join active]) {
      return join;
    }
  }
  return nil;
}

}  // namespace

@implementation CluFullScreenJoin {
  NSWindow* __weak _host;
  NSWindow* __weak _guest;
  base::OnceClosure _onHostExit;
  id _keyObserver;
  id _exitObserver;
  BOOL _focusReleased;
  BOOL _hostWasExcludedFromWindowsMenu;
  BOOL _hostIgnoredCycle;
  id __weak _closeTarget;
  SEL _closeAction;
}

- (instancetype)initWithHost:(NSWindow*)host
                       guest:(NSWindow*)guest
                  onHostExit:(base::OnceClosure)onHostExit {
  if ((self = [super init])) {
    _host = host;
    _guest = guest;
    _onHostExit = std::move(onHostExit);
    NSButton* close = [host standardWindowButton:NSWindowCloseButton];
    // The host's own settings, from a join already on it when there is one.
    if (CluFullScreenJoin* other = OtherJoinOn(host, self)) {
      _hostWasExcludedFromWindowsMenu = other->_hostWasExcludedFromWindowsMenu;
      _hostIgnoredCycle = other->_hostIgnoredCycle;
      _closeTarget = other->_closeTarget;
      _closeAction = other->_closeAction;
    } else {
      _hostWasExcludedFromWindowsMenu = host.excludedFromWindowsMenu;
      _hostIgnoredCycle = (host.collectionBehavior &
                           NSWindowCollectionBehaviorIgnoresCycle) != 0;
      _closeTarget = close.target;
      _closeAction = close.action;
    }
    // The host sits under the guest, out of sight: Cmd+', the Window menu and the Dock's window list skip it, and its
    // bar's close button (over the guest's top row) closes the guest the user sees.
    host.excludedFromWindowsMenu = YES;
    host.collectionBehavior |= NSWindowCollectionBehaviorIgnoresCycle;
    close.target = self;
    close.action = @selector(closeGuest:);
    __weak CluFullScreenJoin* weak_self = self;
    _keyObserver = [NSNotificationCenter.defaultCenter
        addObserverForName:NSWindowDidBecomeKeyNotification
                    object:host
                     queue:nil
                usingBlock:^(NSNotification* notification) {
                  [weak_self hostBecameKey];
                }];
    _exitObserver = [NSNotificationCenter.defaultCenter
        addObserverForName:NSWindowDidExitFullScreenNotification
                    object:host
                     queue:nil
                usingBlock:^(NSNotification* notification) {
                  [weak_self hostExitedFullScreen];
                }];
  }
  return self;
}

- (void)dealloc {
  [self stop];
}

// App reactivation, a Dock click or anything else that makes the hidden host key hands the keys to the guest on top.
- (void)hostBecameKey {
  NSWindow* guest = _guest;
  if (!_focusReleased && guest && guest.visible &&
      guest.parentWindow == _host) {
    [guest makeKeyAndOrderFront:nil];
  }
}

- (void)hostExitedFullScreen {
  CluFullScreenJoin* keep = self;
  if (keep->_onHostExit) {
    std::move(keep->_onHostExit).Run();
  }
}

// The host is about to close (a space rule closing the hidden host, its profile going): the guest leaves its space
// first and takes the host's windowed bounds, then gets the same `onHostExit` as when the host leaves full screen.
- (void)hostClosing {
  CluFullScreenJoin* keep = self;
  base::OnceClosure on_host_exit = std::move(keep->_onHostExit);
  NSWindow* host = _host;
  NSWindow* guest = _guest;
  views::Widget* host_widget =
      host ? views::Widget::GetWidgetForNativeWindow(gfx::NativeWindow(host))
           : nullptr;
  views::Widget* guest_widget =
      guest ? views::Widget::GetWidgetForNativeWindow(gfx::NativeWindow(guest))
            : nullptr;
  const gfx::Rect windowed =
      host_widget ? host_widget->GetRestoredBounds() : gfx::Rect();
  // A guest already closing goes with its own window; only its join ends.
  if (guest_widget && !guest_widget->IsClosed() && JoinOn(guest) == keep) {
    clu::LeaveFullScreenOf(guest_widget);
    if (!windowed.IsEmpty()) {
      guest_widget->SetBounds(windowed);
    }
  } else {
    [keep stop];
  }
  if (on_host_exit) {
    std::move(on_host_exit).Run();
  }
}

- (void)closeGuest:(id)sender {
  NSWindow* guest = _guest;
  if (views::Widget* widget = guest ? views::Widget::GetWidgetForNativeWindow(
                                          gfx::NativeWindow(guest))
                                    : nullptr) {
    widget->Close();
  }
}

- (BOOL)active {
  return _host != nil;
}

- (void)releaseFocus {
  _focusReleased = YES;
}

- (void)stop {
  if (_keyObserver) {
    [NSNotificationCenter.defaultCenter removeObserver:_keyObserver];
    _keyObserver = nil;
  }
  if (_exitObserver) {
    [NSNotificationCenter.defaultCenter removeObserver:_exitObserver];
    _exitObserver = nil;
  }
  _onHostExit.Reset();
  NSWindow* host = _host;
  _host = nil;
  if (!host) {
    return;
  }
  NSButton* close = [host standardWindowButton:NSWindowCloseButton];
  if (CluFullScreenJoin* other = OtherJoinOn(host, self)) {
    if (close.target == self) {
      close.target = other;
    }
    return;
  }
  host.excludedFromWindowsMenu = _hostWasExcludedFromWindowsMenu;
  if (!_hostIgnoredCycle) {
    host.collectionBehavior &= ~NSWindowCollectionBehaviorIgnoresCycle;
  }
  if (close.target == self) {
    close.target = _closeTarget;
    close.action = _closeAction;
  }
}

@end

namespace clu {

namespace {

class TitlebarRevealWatchMac : public TitlebarRevealWatch {
 public:
  TitlebarRevealWatchMac(NSWindow* window,
                         base::RepeatingCallback<void(int, int)> on_reveal)
      : window_(window),
        controller_([[CluTitlebarRevealController alloc]
            initWithWindow:window
                  callback:std::move(on_reveal)]) {
    [window addTitlebarAccessoryViewController:controller_];
  }
  TitlebarRevealWatchMac(const TitlebarRevealWatchMac&) = delete;
  TitlebarRevealWatchMac& operator=(const TitlebarRevealWatchMac&) = delete;
  ~TitlebarRevealWatchMac() override {
    [controller_ stop];
    NSWindow* window = window_;
    if (!window) {
      return;
    }
    // A window that is closing keeps the accessory; the relayout its removal runs would reach the frame code of
    // a window being torn down.
    views::Widget* widget =
        views::Widget::GetWidgetForNativeWindow(gfx::NativeWindow(window));
    if (!widget || widget->IsClosed()) {
      return;
    }
    const NSUInteger index =
        [window.titlebarAccessoryViewControllers indexOfObject:controller_];
    if (index != NSNotFound) {
      [window removeTitlebarAccessoryViewControllerAtIndex:index];
    }
  }

  void Abandon() override {
    [controller_ stop];
    window_ = nil;
  }

 private:
  NSWindow* __weak window_;
  CluTitlebarRevealController* __strong controller_;
};

}  // namespace

std::unique_ptr<TitlebarRevealWatch> WatchTitlebarReveal(
    views::Widget* widget,
    base::RepeatingCallback<void(int, int)> on_reveal) {
  NSWindow* window =
      widget ? widget->GetNativeWindow().GetNativeNSWindow() : nil;
  if (!window) {
    return nullptr;
  }
  return std::make_unique<TitlebarRevealWatchMac>(window, std::move(on_reveal));
}

void SetWindowButtonsVisible(views::Widget* widget, bool visible) {
  if (!widget) {
    return;
  }
  // A normal browser window lives in the browser process, so its NSWindow is reachable here (no app shim).
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  if (!window) {
    return;
  }
  for (NSWindowButton kind :
       {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
    NSButton* button = [window standardWindowButton:kind];
    if (button.hidden == visible) {
      button.hidden = !visible;
    }
  }
}

bool IsSecondaryClickEvent() {
  NSEvent* event = [NSApp currentEvent];
  if (!event) {
    return false;
  }
  switch (event.type) {
    case NSEventTypeRightMouseDown:
    case NSEventTypeRightMouseUp:
    case NSEventTypeRightMouseDragged:
      return true;
    case NSEventTypeLeftMouseDown:
    case NSEventTypeLeftMouseUp:
      return (event.modifierFlags & NSEventModifierFlagControl) != 0;
    default:
      return false;
  }
}

namespace {

NSWindow* NSWindowOf(views::Widget* widget) {
  return widget ? widget->GetNativeWindow().GetNativeNSWindow() : nil;
}

bool InOwnFullScreen(NSWindow* window) {
  return window && (window.styleMask & NSWindowStyleMaskFullScreen) != 0;
}

}  // namespace

bool JoinFullScreenOf(views::Widget* host,
                      views::Widget* guest,
                      base::OnceClosure on_host_exit) {
  NSWindow* host_window = NSWindowOf(host);
  NSWindow* guest_window = NSWindowOf(guest);
  // A guest already in a full screen of its own is a space of its own; it is never folded into another.
  if (!InOwnFullScreen(host_window) || !guest_window ||
      guest_window == host_window || InOwnFullScreen(guest_window)) {
    return false;
  }
  NSWindow* old_host = guest_window.parentWindow;
  if (old_host && old_host != host_window) {
    LeaveFullScreenOf(guest);
  }
  // Auxiliary, not primary: the guest shows in the host's space and can never open a full-screen space of its own.
  guest->SetCanAppearInExistingFullscreenSpaces(true);
  guest->SetBounds(host->GetWindowBoundsInScreen());
  if (guest_window.parentWindow != host_window) {
    [host_window addChildWindow:guest_window ordered:NSWindowAbove];
    // Again as a child: AppKit keeps a visible window with no parent below the menu bar, so one that rejoins at launch
    // left a strip of the host over it.
    guest->SetBounds(host->GetWindowBoundsInScreen());
  }
  [JoinOn(guest_window) stop];
  objc_setAssociatedObject(
      guest_window, &kFullScreenJoinKey,
      [[CluFullScreenJoin alloc] initWithHost:host_window
                                        guest:guest_window
                                   onHostExit:std::move(on_host_exit)],
      OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  SetWindowButtonsVisible(guest, false);
  return true;
}

views::Widget* FullScreenHostOf(views::Widget* widget) {
  NSWindow* window = NSWindowOf(widget);
  if (!window) {
    return nullptr;
  }
  if (InOwnFullScreen(window)) {
    return widget;
  }
  NSWindow* parent = window.parentWindow;
  if (!InOwnFullScreen(parent) ||
      (window.collectionBehavior &
       NSWindowCollectionBehaviorFullScreenAuxiliary) == 0) {
    return nullptr;
  }
  return views::Widget::GetWidgetForNativeWindow(gfx::NativeWindow(parent));
}

bool InSettledFullScreen(views::Widget* widget) {
  NSWindow* window = NSWindowOf(widget);
  if (!InOwnFullScreen(window)) {
    return false;
  }
  // AppKit sets the style mask as the transition starts; the bridge knows when it ends.
  remote_cocoa::NativeWidgetNSWindowBridge* bridge =
      remote_cocoa::NativeWidgetNSWindowBridge::GetFromNSWindow(window);
  return bridge && !bridge->in_fullscreen_transition();
}

void ReleaseFullScreenGuestsOf(views::Widget* host) {
  NSWindow* host_window = NSWindowOf(host);
  for (NSWindow* child in [host_window.childWindows copy]) {
    CluFullScreenJoin* join = JoinOn(child);
    if (join && [join active] && child.parentWindow == host_window) {
      [join hostClosing];
    }
  }
}

void DetachFullScreenGuestsOf(views::Widget* host) {
  NSWindow* host_window = NSWindowOf(host);
  // The guest takes the host's windowed bounds, as -hostClosing gives it, and not the host's full-screen frame
  // (JoinFullScreenOf() sized it to that). A quit saves those bounds to the guest's session earlier, while the session
  // services still run (space_actions::PrepareSessionForQuit()).
  const gfx::Rect windowed = host ? host->GetRestoredBounds() : gfx::Rect();
  for (NSWindow* child in [host_window.childWindows copy]) {
    CluFullScreenJoin* join = JoinOn(child);
    if (join && [join active] && child.parentWindow == host_window) {
      [join stop];
      objc_setAssociatedObject(child, &kFullScreenJoinKey, nil,
                               OBJC_ASSOCIATION_RETAIN_NONATOMIC);
      [host_window removeChildWindow:child];
      views::Widget* guest =
          views::Widget::GetWidgetForNativeWindow(gfx::NativeWindow(child));
      if (guest && !guest->IsClosed() && !windowed.IsEmpty()) {
        guest->SetBounds(windowed);
      }
    }
  }
}

void ReleaseFullScreenFocus(views::Widget* guest) {
  [JoinOn(NSWindowOf(guest)) releaseFocus];
}

void LeaveFullScreenOf(views::Widget* guest) {
  NSWindow* guest_window = NSWindowOf(guest);
  if (CluFullScreenJoin* join = JoinOn(guest_window)) {
    [join stop];
    objc_setAssociatedObject(guest_window, &kFullScreenJoinKey, nil,
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  }
  if (!guest_window ||
      (guest_window.collectionBehavior &
       NSWindowCollectionBehaviorFullScreenAuxiliary) == 0) {
    return;
  }
  if (NSWindow* parent = guest_window.parentWindow) {
    [parent removeChildWindow:guest_window];
  }
  guest->SetCanAppearInExistingFullscreenSpaces(false);
}

bool WindowButtonsShownForTesting(views::Widget* widget) {
  NSWindow* window = NSWindowOf(widget);
  NSButton* close = [window standardWindowButton:NSWindowCloseButton];
  return close && !close.hidden;
}

bool SkippedByWindowCyclingForTesting(views::Widget* widget) {
  NSWindow* window = NSWindowOf(widget);
  return window && window.excludedFromWindowsMenu &&
         (window.collectionBehavior & NSWindowCollectionBehaviorIgnoresCycle) !=
             0;
}

void ClickCloseButtonForTesting(views::Widget* widget) {
  NSWindow* window = NSWindowOf(widget);
  NSButton* close = [window standardWindowButton:NSWindowCloseButton];
  // AppKit keeps a full-screen window's bar buttons disabled while the bar is out of sight above the screen; the user
  // brings it down with the pointer first, and a test has no pointer. The bar hidden, the click's action is sent.
  const std::optional<CGFloat> below =
      close.window != window ? ButtonCenterBelowTop(window, close.window)
                             : std::nullopt;
  if (!close.enabled && below && *below < 0) {
    [NSApp sendAction:close.action to:close.target from:close];
    return;
  }
  [close performClick:nil];
}

}  // namespace clu

// Counts the key-value changes ProbeWindowChromeForTesting() watches.
@interface CluWindowChromeObserver : NSObject
@property(nonatomic) int appearanceSets;
@property(nonatomic) int buttonChanges;
@end

@implementation CluWindowChromeObserver
@synthesize appearanceSets = _appearanceSets;
@synthesize buttonChanges = _buttonChanges;

- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id>*)change
                       context:(void*)context {
  if ([keyPath isEqualToString:@"appearance"]) {
    ++self.appearanceSets;
  } else {
    ++self.buttonChanges;
  }
}
@end

namespace clu {

namespace {

class WindowChromeProbeMac : public WindowChromeProbe {
 public:
  explicit WindowChromeProbeMac(NSWindow* window)
      : window_(window), observer_([[CluWindowChromeObserver alloc] init]) {
    [window addObserver:observer_ forKeyPath:@"appearance" options:0 context:nullptr];
    for (NSWindowButton kind :
         {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
      if (NSButton* button = [window standardWindowButton:kind]) {
        [button addObserver:observer_ forKeyPath:@"hidden" options:0 context:nullptr];
        [button addObserver:observer_ forKeyPath:@"alphaValue" options:0 context:nullptr];
        buttons_.push_back(button);
      }
    }
  }
  ~WindowChromeProbeMac() override {
    if (NSWindow* window = window_) {
      [window removeObserver:observer_ forKeyPath:@"appearance"];
    }
    for (NSButton* button : buttons_) {
      [button removeObserver:observer_ forKeyPath:@"hidden"];
      [button removeObserver:observer_ forKeyPath:@"alphaValue"];
    }
  }
  int appearance_sets() const override { return observer_.appearanceSets; }
  int button_changes() const override { return observer_.buttonChanges; }

 private:
  NSWindow* __weak window_;
  CluWindowChromeObserver* __strong observer_;
  std::vector<NSButton* __strong> buttons_;
};

}  // namespace

std::unique_ptr<WindowChromeProbe> ProbeWindowChromeForTesting(
    views::Widget* widget) {
  NSWindow* window = NSWindowOf(widget);
  return window ? std::make_unique<WindowChromeProbeMac>(window) : nullptr;
}

void SetWidgetIgnoresMouse(views::Widget* widget, bool ignore) {
  NSWindow* window = widget ? widget->GetNativeWindow().GetNativeNSWindow() : nil;
  if (window && window.ignoresMouseEvents != ignore) {
    window.ignoresMouseEvents = ignore;
  }
}

}  // namespace clu
