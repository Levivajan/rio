// Copyright 2026 The Rio Authors. All rights reserved.

#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/apple/scoped_objc_class_swizzler.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/app_controller_mac.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_keyboard_shortcuts_mac.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/cocoa/confirm_quit_panel_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "clu/browser/settings/clu_settings_hooks.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/base_window.h"
#include "ui/events/test/cocoa_test_event_utils.h"
#include "ui/gfx/native_ui_types.h"

// Records what clu::QuitCameFromAppleEvent() says while AppKit dispatches an Apple event, the way it dispatches the
// Dock's or AppleScript's quit.
@interface CluQuitEventProbe : NSObject
@property(nonatomic) BOOL sawAppleEvent;
- (void)handleEvent:(NSAppleEventDescriptor*)event withReplyEvent:(NSAppleEventDescriptor*)reply;
@end

@implementation CluQuitEventProbe
@synthesize sawAppleEvent = _sawAppleEvent;

- (void)handleEvent:(NSAppleEventDescriptor*)event withReplyEvent:(NSAppleEventDescriptor*)reply {
  _sawAppleEvent = clu::QuitCameFromAppleEvent();
}
@end

// The Cmd+Q key down stays the current event for the whole quit, as when the key goes up before AppKit takes its key
// up: the case where the second ask in -tryToTerminateApplication opened a second panel and cancelled the quit.
static NSEvent* g_clu_current_event = nil;

@interface NSApplication (CluQuitTesting)
- (NSEvent*)clu_currentEvent;
@end

@implementation NSApplication (CluQuitTesting)
- (NSEvent*)clu_currentEvent {
  return g_clu_current_event;
}
@end

namespace clu {
namespace {

// A test-only event class and id, so AppKit's own quit handler stays installed.
constexpr FourCharCode Code(char a, char b, char c, char d) {
  return (static_cast<FourCharCode>(a) << 24) | (static_cast<FourCharCode>(b) << 16) |
         (static_cast<FourCharCode>(c) << 8) | static_cast<FourCharCode>(d);
}
constexpr AEEventClass kProbeClass = Code('C', 'l', 'u', 'T');
constexpr AEEventID kProbeId = Code('q', 'u', 'i', 't');

using CluQuitBrowserTest = InProcessBrowserTest;
using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

bool IsOk(const mojom::CallResultPtr& result) {
  return result && result->is_value_json();
}

std::string ProfileIdOf(const mojom::CallResultPtr& result) {
  if (!IsOk(result)) {
    return std::string();
  }
  std::optional<base::Value> value =
      base::JSONReader::Read(result->get_value_json(), base::JSON_PARSE_RFC);
  const std::string* id =
      value && value->is_dict() ? value->GetDict().FindString("profileId")
                                : nullptr;
  return id ? *id : std::string();
}

NSWindow* NSWindowOf(BrowserWindowInterface* browser) {
  return browser->GetWindow()->GetNativeWindow().GetNativeNSWindow();
}

// Cmd+Q held down for `hold`: the key down is the current event, and the key reads as down until `hold` has passed.
class ScopedCmdQHold {
 public:
  explicit ScopedCmdQHold(base::TimeDelta hold) {
    g_clu_current_event = cocoa_test_event_utils::KeyEventWithKeyCode(
        kVK_ANSI_Q, 'q', NSEventTypeKeyDown, NSEventModifierFlagCommand);
    swizzler_ = std::make_unique<base::apple::ScopedObjCClassSwizzler>(
        [NSApplication class], @selector(currentEvent),
        @selector(clu_currentEvent));
    const base::TimeTicks released = base::TimeTicks::Now() + hold;
    ConfirmQuitPanelController.isKeyDownForKeyCodeMock = ^BOOL(unsigned short) {
      return base::TimeTicks::Now() < released;
    };
  }
  ~ScopedCmdQHold() {
    ConfirmQuitPanelController.isKeyDownForKeyCodeMock = nil;
    swizzler_.reset();
    g_clu_current_event = nil;
  }

 private:
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler> swizzler_;
};

// The quit test's setup: Rio with four profiles, one window each, the other profiles' windows hidden by the switches
// that opened the next one, as an import of four profiles leaves it.
class CluQuitHoldBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(CluSpacesService::Get());
    ASSERT_TRUE(base::test::RunUntil([] {
      return !CluSpacesService::Get()->list().spaces().empty();
    }));
    // "Warn before quitting" (General), on by default: Cmd+Q asks for the hold.
    g_browser_process->local_state()->SetBoolean(prefs::kConfirmToQuitEnabled,
                                                 true);
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }

  // Three more profiles with a space each. Each switch opens the profile's window and hides the one before it.
  void OpenProfilesWithHiddenWindows() {
    CluWindowState* showing = &window();
    for (const char* name : {"Work", "Side", "Client"}) {
      CluProfilesHandler handler(window().GetWeakPtr());
      CallFuture created;
      handler.Create(mojom::ProfilesCreateInput::New(name),
                     created.GetCallback());
      const std::string profile = ProfileIdOf(created.Get());
      ASSERT_FALSE(profile.empty()) << name;
      const std::string space = CluSpacesService::Get()
                                    ->CreateSpace(name, std::nullopt, "violet",
                                                  profile)
                                    .value();
      CluWindowState* from = showing;
      space_actions::SwitchWindowToSpace(from, space, false);
      ASSERT_TRUE(base::test::RunUntil([&] { return from->hidden_by_switch(); }));
      showing = nullptr;
      ASSERT_TRUE(base::test::RunUntil([&] {
        for (CluWindowState* w : space_actions::AllWindows()) {
          if (w->space_id() == space && !w->hidden_by_switch() &&
              w->browser()->GetWindow()->IsVisible() && w->model()) {
            showing = w;
          }
        }
        return showing != nullptr;
      }));
    }
    shown_ = showing->browser();
    ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 4u);
    EXPECT_FALSE(browser()->GetWindow()->IsVisible());
  }

  // A Cmd+N window, closed again with its close button.
  void OpenAndCloseAWindow() {
    ui_test_utils::BrowserCreatedObserver created;
    chrome::ExecuteCommand(shown_, IDC_NEW_WINDOW);
    BrowserWindowInterface* opened = created.Wait();
    ASSERT_TRUE(opened);
    ui_test_utils::BrowserDestroyedObserver closed(opened);
    [NSWindowOf(opened) performClose:nil];
    closed.Wait();
    ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 4u);
  }

  std::vector<bool> closing_;
  base::CallbackListSubscription closing_subscription_ =
      chrome::AddClosingAllBrowsersCallback(base::BindRepeating(
          [](std::vector<bool>* closing, bool value) {
            closing->push_back(value);
          },
          base::Unretained(&closing_)));
  raw_ptr<BrowserWindowInterface> shown_ = nullptr;
};

// "Hold ⌘Q to quit" is for the Cmd+Q key only. A quit that arrives as an Apple event (the Dock, AppleScript,
// a logout or a restart) reads as one, so AppController quits at once; outside one (the key) it still asks.
IN_PROC_BROWSER_TEST_F(CluQuitBrowserTest, CluQuitFromAppleEventSkipsHoldToQuit) {
  EXPECT_FALSE(QuitCameFromAppleEvent());

  CluQuitEventProbe* probe = [[CluQuitEventProbe alloc] init];
  NSAppleEventManager* manager = NSAppleEventManager.sharedAppleEventManager;
  [manager setEventHandler:probe
               andSelector:@selector(handleEvent:withReplyEvent:)
             forEventClass:kProbeClass
                andEventID:kProbeId];
  NSAppleEventDescriptor* event =
      [NSAppleEventDescriptor appleEventWithEventClass:kProbeClass
                                               eventID:kProbeId
                                      targetDescriptor:NSAppleEventDescriptor.currentProcessDescriptor
                                              returnID:kAutoGenerateReturnID
                                         transactionID:kAnyTransactionID];
  AppleEvent reply = {typeNull, nullptr};
  // The SDK marks the refcon nonnull; the handler ignores it.
  int ref_con = 0;
  EXPECT_EQ([manager dispatchRawAppleEvent:event.aeDesc withRawReply:&reply handlerRefCon:&ref_con], noErr);
  AEDisposeDesc(&reply);
  [manager removeEventHandlerForEventClass:kProbeClass andEventID:kProbeId];

  EXPECT_TRUE(probe.sawAppleEvent);
  EXPECT_FALSE(QuitCameFromAppleEvent());
}

// One Cmd+Q hold quits. Cmd+Q in a window runs IDC_EXIT, whose BrowserProcessPlatformPart::AttemptExit() asks
// with the panel and then calls -[NSApp terminate:] into -tryToTerminateApplication, which asked again: with the key
// up and the key down still the current event, the second panel cancelled the quit the first had confirmed, so the
// faded windows stayed and Rio kept running until a second hold. The second ask now takes the first one's answer.
IN_PROC_BROWSER_TEST_F(CluQuitHoldBrowserTest,
                       CluQuitOneHoldQuitsWithSeveralProfilesAndHiddenWindows) {
  ASSERT_NO_FATAL_FAILURE(OpenProfilesWithHiddenWindows());
  ASSERT_NO_FATAL_FAILURE(OpenAndCloseAWindow());
  closing_.clear();
  {
    // Longer than the panel's 1.5 s, and than the 1 s in which a second Cmd+Q counts as a double tap.
    ScopedCmdQHold hold(base::Seconds(2));
    ASSERT_EQ(CommandForKeyEvent([NSApp currentEvent]).chrome_command,
              IDC_EXIT);
    chrome::ExecuteCommand(shown_, IDC_EXIT);
  }
  shown_ = nullptr;
  // The quit reached BrowserCloseManager: AttemptExit() and -tryToTerminateApplication both started closing, and
  // nothing cancelled it.
  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());
  EXPECT_EQ(closing_, std::vector<bool>({true, true}));
  // Every window closes, the hidden ones too, which ends the process.
  ASSERT_TRUE(base::test::RunUntil(
      [] { return GlobalBrowserCollection::GetInstance()->IsEmpty(); }));
}

// The menu's Quit and a Cmd+Q the main menu takes go straight to -[NSApp terminate:]: one hold quits there too.
IN_PROC_BROWSER_TEST_F(CluQuitHoldBrowserTest,
                       CluQuitOneHoldThroughTerminateQuits) {
  ASSERT_NO_FATAL_FAILURE(OpenProfilesWithHiddenWindows());
  {
    ScopedCmdQHold hold(base::Seconds(2));
    [NSApp terminate:nil];
  }
  shown_ = nullptr;
  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());
  ASSERT_TRUE(base::test::RunUntil(
      [] { return GlobalBrowserCollection::GetInstance()->IsEmpty(); }));
}

// A quit cancelled after the hold (a page answering beforeunload with Stay) fades the windows back in, and the next
// Cmd+Q asks again.
IN_PROC_BROWSER_TEST_F(CluQuitHoldBrowserTest,
                       CluQuitCancelledAfterTheHoldShowsTheWindowsAgain) {
  ASSERT_NO_FATAL_FAILURE(OpenProfilesWithHiddenWindows());
  BrowserWindowInterface* private_window =
      CreateIncognitoBrowser(shown_->GetProfile());
  ASSERT_TRUE(private_window);
  content::WebContents* page =
      private_window->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      page, embedded_test_server()->GetURL("/tabs/a.html")));
  ASSERT_TRUE(content::ExecJs(
      page,
      "window.keep = true; window.addEventListener('beforeunload', e => { "
      "if (window.keep) { e.preventDefault(); e.returnValue = ''; } });"));
  content::PrepContentsForBeforeUnloadTest(page);

  {
    ScopedCmdQHold hold(base::Seconds(2));
    chrome::ExecuteCommand(shown_, IDC_EXIT);
  }
  // Confirmed: the windows faded and closing started.
  EXPECT_EQ(NSWindowOf(shown_).alphaValue, 0.0);
  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());

  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  ASSERT_TRUE(dialog);
  dialog->view()->CancelAppModalDialog();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !closing_.empty() && !closing_.back() &&
           NSWindowOf(shown_).alphaValue == 1.0;
  }));
  EXPECT_FALSE(browser_shutdown::IsTryingToQuit());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 5u);
  EXPECT_EQ(NSWindowOf(private_window).alphaValue, 1.0);

  // The next Cmd+Q asks again: a tap too short for the hold quits nothing.
  closing_.clear();
  {
    ScopedCmdQHold tap(base::Milliseconds(100));
    EXPECT_EQ([AppController.sharedController confirmQuitIfNeeded],
              ConfirmQuitResultAborted);
  }
  EXPECT_FALSE(browser_shutdown::IsTryingToQuit());
  EXPECT_EQ(NSWindowOf(shown_).alphaValue, 1.0);
  // The test's teardown closes every window; the page lets it go.
  ASSERT_TRUE(content::ExecJs(page, "window.keep = false"));
}

}  // namespace
}  // namespace clu
