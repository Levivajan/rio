// Copyright 2026 The Rio Authors. All rights reserved.

// The notch (beta): both switches off by default and inert, the chord registered only while
// beta.notchCommandBar is on, the bar opening in the notch panel bound to the window (and not in the window's own
// overlay), Escape closing it, and the now playing watch running only while beta.notchNowPlaying is on.

#include <optional>

#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/commands/clu_shortcuts.h"
#include "clu/browser/notch/clu_notch_controller.h"
#include "clu/browser/notch/clu_notch_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_command_bar.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/common/mojom/bridge.mojom.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "media/mojo/mojom/display_media_information.mojom.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/base_window.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/widget.h"

namespace clu {
namespace {

constexpr char kWaitForNotchBar[] = R"(
  new Promise(resolve => {
    const check = () => {
      const input = document.querySelector(
          '.clu-notch-command [data-surface="command"] input');
      input && document.activeElement === input ? resolve(true)
                                                : setTimeout(check, 20);
    };
    check();
  }))";

constexpr char kHasNoBar[] =
    "!document.querySelector('[data-surface=\"command\"]')";

class CluNotchBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(CluNotchController::Get());
    ASSERT_TRUE(FindSetting(kBetaNotchCommandBarKey));
    ASSERT_TRUE(FindSetting(kBetaNotchNowPlayingKey));
  }

  void TearDownOnMainThread() override {
    SetSwitch(kBetaNotchCommandBarKey, false);
    SetSwitch(kBetaNotchNowPlayingKey, false);
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluNotchController& notch() { return *CluNotchController::Get(); }

  void SetSwitch(const char* key, bool on) {
    CluAppSettings::Get()->SetGlobal(key, base::Value(on));
  }

  content::WebContents* PanelContents() {
    views::Widget* panel = notch().command_panel_for_testing();
    if (!panel) {
      return nullptr;
    }
    auto* web_view = static_cast<views::WebView*>(panel->GetContentsView());
    return web_view ? web_view->web_contents() : nullptr;
  }
};

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest, CluNotchOffByDefaultDoesNothing) {
  CluAppSettings* settings = CluAppSettings::Get();
  EXPECT_FALSE(settings->GetBool(kBetaNotchCommandBarKey));
  EXPECT_FALSE(settings->GetBool(kBetaNotchNowPlayingKey));
  EXPECT_FALSE(notch().registered_chord());
  EXPECT_FALSE(notch().now_playing_watching_for_testing());
  EXPECT_FALSE(notch().now_playing_panel_for_testing());

  // The chord's handler with the switch off opens nothing.
  notch().ToggleCommandBar();
  EXPECT_FALSE(notch().command_panel_for_testing());
  EXPECT_FALSE(window().command_session());
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest, CluNotchSwitchRegistersTheChord) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  std::optional<CommandAccelerator> chord = notch().registered_chord();
  ASSERT_TRUE(chord);
  EXPECT_EQ(ui::VKEY_N, chord->key);
  // Not New Mini Window's Cmd+Option+N.
  EXPECT_EQ(ui::EF_COMMAND_DOWN | ui::EF_SHIFT_DOWN | ui::EF_ALT_DOWN,
            chord->modifiers);

  // A custom chord a command answers to registers nothing.
  base::DictValue taken;
  taken.Set(kNotchCommandBarShortcutId, "Cmd+Option+N");
  CluAppSettings::Get()->SetGlobal(kShortcutsCustomKey,
                                   base::Value(taken.Clone()));
  EXPECT_FALSE(notch().registered_chord());

  // shortcuts.custom sets another chord; null removes it.
  base::DictValue custom;
  custom.Set(kNotchCommandBarShortcutId, "Ctrl+Option+K");
  CluAppSettings::Get()->SetGlobal(kShortcutsCustomKey,
                                   base::Value(custom.Clone()));
  chord = notch().registered_chord();
  ASSERT_TRUE(chord);
  EXPECT_EQ(ui::VKEY_K, chord->key);
  custom.Set(kNotchCommandBarShortcutId, base::Value());
  CluAppSettings::Get()->SetGlobal(kShortcutsCustomKey,
                                   base::Value(custom.Clone()));
  EXPECT_FALSE(notch().registered_chord());
  CluAppSettings::Get()->SetGlobal(kShortcutsCustomKey,
                                   base::Value(base::DictValue()));

  SetSwitch(kBetaNotchCommandBarKey, false);
  EXPECT_FALSE(notch().registered_chord());
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchChordOpensTheBarInThePanelAndEscapeClosesIt) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  notch().ToggleCommandBar();
  views::Widget* panel = notch().command_panel_for_testing();
  ASSERT_TRUE(panel);
  EXPECT_TRUE(panel->IsVisible());
  ASSERT_TRUE(window().command_session());
  EXPECT_EQ("new-tab", window().command_session()->mode);

  // The panel's document is bound to this window and shows the bar with its input focused.
  content::WebContents* contents = PanelContents();
  ASSERT_TRUE(contents);
  EXPECT_EQ(browser(), CluNotchController::BrowserFor(contents));
  EXPECT_TRUE(content::WaitForLoadStop(contents));
  EXPECT_EQ(true, content::EvalJs(contents, kWaitForNotchBar));
  // The window's own overlay leaves the notch's session to the panel.
  EXPECT_EQ(true, content::EvalJs(CluShell::From(browser())->overlay_contents(),
                                  kHasNoBar));

  // Escape in the bar ends the session; the panel goes with it.
  content::SimulateKeyPress(contents, ui::DomKey::ESCAPE, ui::DomCode::ESCAPE,
                            ui::VKEY_ESCAPE, false, false, false, false);
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !window().command_session() &&
           !notch().command_panel_for_testing();
  }));
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest, CluNotchChordAgainClosesTheBar) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  notch().ToggleCommandBar();
  ASSERT_TRUE(notch().command_panel_for_testing());
  notch().ToggleCommandBar();
  EXPECT_FALSE(window().command_session());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !notch().command_panel_for_testing(); }));

  // Switching it off while the bar shows closes the panel too.
  notch().ToggleCommandBar();
  ASSERT_TRUE(notch().command_panel_for_testing());
  SetSwitch(kBetaNotchCommandBarKey, false);
  EXPECT_FALSE(notch().command_panel_for_testing());
  EXPECT_FALSE(window().command_session());
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       DISABLED_CluNotchNowPlayingWatchesOnlyWhileOn) {
  SetSwitch(kBetaNotchNowPlayingKey, true);
  EXPECT_TRUE(notch().now_playing_watching_for_testing());
  // Nothing plays: no pill, whatever the display.
  notch().UpdateNowPlayingForTesting();
  EXPECT_FALSE(notch().now_playing_panel_for_testing());

  SetSwitch(kBetaNotchNowPlayingKey, false);
  EXPECT_FALSE(notch().now_playing_watching_for_testing());
  EXPECT_FALSE(notch().now_playing_panel_for_testing());
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchResultShowsTheWindowAfterItRan) {
  embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
  ASSERT_TRUE(embedded_test_server()->Start());
  SetSwitch(kBetaNotchCommandBarKey, true);
  const int pages = browser()->GetTabStripModel()->count();
  notch().ToggleCommandBar();
  ASSERT_TRUE(notch().command_panel_for_testing());
  ASSERT_TRUE(window().command_session());
  const std::string session = window().command_session()->session_id;

  // Enter on an address: Execute closes the session first and opens the page after, so the notch hears the end
  // once the page is open and brings its window forward instead of handing focus back to another app.
  CluCommandHandler handler(window().GetWeakPtr(), browser()->GetProfile());
  base::test::TestFuture<mojom::CallResultPtr> done;
  handler.Execute(
      mojom::CommandExecuteInput::New(
          session,
          mojom::CommandResult::NewNavigate(mojom::CommandResultNavigate::New(
              "navigate",
              embedded_test_server()->GetURL("/command/harbor.html").spec())),
          mojom::CommandExecuteInputDisposition::kDefault, ""),
      done.GetCallback());
  ASSERT_TRUE(done.Wait());
  EXPECT_FALSE(window().command_session());
  EXPECT_EQ(pages + 1, browser()->GetTabStripModel()->count());
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !notch().command_panel_for_testing() &&
           browser()->GetWindow()->IsActive();
  }));
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchSessionNeverRaisesOrCoversTheWindow) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  CluShell* shell = CluShell::From(browser());
  ASSERT_FALSE(shell->IsOverlayVisible());
  notch().ToggleCommandBar();
  ASSERT_TRUE(window().command_session());
  ASSERT_TRUE(window().command_in_notch());
  // The window's own full-window overlay stays hidden, so nothing covers the window or activates it.
  EXPECT_FALSE(shell->IsOverlayVisible());
  EXPECT_TRUE(notch().command_panel_for_testing()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  window().CloseCommandBar();
  EXPECT_FALSE(shell->IsOverlayVisible());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !notch().command_panel_for_testing(); }));
  // The window's own bar still uses its overlay.
  window().OpenCommandBar(CommandBarMode::kNewTab);
  EXPECT_TRUE(shell->IsOverlayVisible());
  window().CloseCommandBar();
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchClickingElsewhereEndsTheSession) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  notch().ToggleCommandBar();
  views::Widget* panel = notch().command_panel_for_testing();
  ASSERT_TRUE(panel);
  ASSERT_TRUE(base::test::RunUntil([&] { return panel->IsActive(); }));
  // Another window takes key status, as a click into another app does.
  browser()->GetWindow()->Activate();
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !window().command_session() &&
           !notch().command_panel_for_testing();
  }));
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchPanelStaysLoadedBetweenPresses) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  // Warmed after the switch turns on, before any press.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return notch().warm_command_panel_for_testing(); }));
  views::Widget* warm = notch().warm_command_panel_for_testing();
  EXPECT_FALSE(warm->IsVisible());
  EXPECT_FALSE(notch().command_panel_for_testing());

  notch().ToggleCommandBar();
  EXPECT_EQ(warm, notch().command_panel_for_testing());
  EXPECT_TRUE(content::WaitForLoadStop(PanelContents()));
  EXPECT_EQ(true, content::EvalJs(PanelContents(), kWaitForNotchBar));
  window().CloseCommandBar();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !notch().command_panel_for_testing(); }));
  // Hidden, not closed: the next press shows the same loaded document.
  EXPECT_EQ(warm, notch().warm_command_panel_for_testing());
  notch().ToggleCommandBar();
  EXPECT_EQ(warm, notch().command_panel_for_testing());
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchPrivateWindowBarUsesItsOwnProfile) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  ASSERT_TRUE(CluShell::From(incognito));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return GetLastActiveBrowserWindowInterfaceWithAnyProfile() == incognito;
  }));
  notch().ToggleCommandBar();
  ASSERT_TRUE(PanelContents());
  EXPECT_EQ(incognito, CluNotchController::BrowserFor(PanelContents()));
  // The off-the-record profile, as the private window's own overlay: never the regular profile's history.
  EXPECT_EQ(incognito->GetProfile(), PanelContents()->GetBrowserContext());
  EXPECT_TRUE(incognito->GetProfile()->IsOffTheRecord());
  CluWindowState::GetOrCreate(incognito)->CloseCommandBar();
}

// A page in a Peek can share the screen and has no tab, and Now Playing still hides.
IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchAPeekSharingTheScreenCounts) {
  embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
  ASSERT_TRUE(embedded_test_server()->Start());
  CluPeek& peek = window().multitask().peek();
  peek.Open(window().ActiveRowId(),
            embedded_test_server()->GetURL("/command/harbor.html"),
            content::Referrer());
  ASSERT_TRUE(window().multitask().has_peek());
  EXPECT_FALSE(CluNotchController::SharesScreen(browser()));

  blink::MediaStreamDevice screen(
      blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE, "screen:1",
      "Screen");
  screen.display_media_info = media::mojom::DisplayMediaInformation::New(
      media::mojom::DisplayCaptureSurfaceType::MONITOR,
      /*logical_surface=*/true, media::mojom::CursorCaptureType::NEVER,
      /*capture_handle=*/nullptr,
      /*initial_zoom_level=*/100);
  blink::mojom::StreamDevices devices;
  devices.video_device = screen;
  std::unique_ptr<content::MediaStreamUI> ui =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator()
          ->RegisterMediaStream(peek.page(), devices);
  ui->OnStarted(base::RepeatingClosure(),
                content::MediaStreamUI::SourceCallback(),
                /*label=*/std::string(), /*screen_capture_ids=*/{},
                content::MediaStreamUI::StateChangeCallback());
  EXPECT_TRUE(CluNotchController::SharesScreen(browser()));

  ui.reset();
  EXPECT_FALSE(CluNotchController::SharesScreen(browser()));
}

IN_PROC_BROWSER_TEST_F(CluNotchBrowserTest,
                       CluNotchChordWithNoWindowOpensOne) {
  SetSwitch(kBetaNotchCommandBarKey, true);
  CloseBrowserSynchronously(browser());
  ASSERT_TRUE(GetAllBrowserWindowInterfaces().empty());
  // Rio still runs with no window: the chord makes one and opens the bar for it.
  notch().ToggleCommandBar();
  // The last used profile may load first, off the UI thread.
  ASSERT_TRUE(base::test::RunUntil(
      [] { return !GetAllBrowserWindowInterfaces().empty(); }));
  ASSERT_EQ(1u, GetAllBrowserWindowInterfaces().size());
  BrowserWindowInterface* made = GetAllBrowserWindowInterfaces()[0];
  EXPECT_TRUE(CluShell::From(made));
  EXPECT_TRUE(notch().command_panel_for_testing());
  EXPECT_TRUE(CluWindowState::GetOrCreate(made)->command_session());
  CluWindowState::GetOrCreate(made)->CloseCommandBar();
}

}  // namespace
}  // namespace clu
