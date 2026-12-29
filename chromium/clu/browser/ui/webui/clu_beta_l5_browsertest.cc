// Copyright 2026 The Rio Authors. All rights reserved.

// Beta: Reader in Peek (beta.peekReader) and Privacy per space (beta.spacePrivacy). Library search runs in the
// overlay over download.files and archive.list, which clu_library_browsertest.cc and clu_data_browsertest.cc already
// cover. Each switch is registered by the settings tab with default false; these tests turn it on through
// CluAppSettings as the settings window does.

#include <string>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/history/history_tab_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/multitask/clu_peek_reader.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_peek_view.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_space_history_guard.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/history/core/browser/history_service.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/keyed_service/core/service_access_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"

namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

bool IsOk(const mojom::CallResultPtr& result) {
  return result && result->is_value_json();
}

std::string Reason(const mojom::CallResultPtr& result) {
  return result && result->is_error()
             ? result->get_error()->reason.value_or(std::string())
             : std::string();
}

class CluBetaL5BrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    // /server-redirect?<url> for the redirect chain of Keep no history.
    net::test_server::RegisterDefaultHandlers(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
  }

  void TearDownOnMainThread() override {
    CluAppSettings::Get()->SetGlobal(kPeekReaderSwitch, base::Value(false));
    CluAppSettings::Get()->SetGlobal(kSpacePrivacySwitch, base::Value(false));
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluShell& shell() { return *CluShell::From(browser()); }
  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluPeek& peek() { return window().multitask().peek(); }
  std::string space() { return window().space_id(); }

  GURL Url(const std::string& page) {
    return embedded_test_server()->GetURL("127.0.0.1",
                                          base::StrCat({"/", page}));
  }

  std::string Open(const GURL& url) {
    base::expected<std::string, std::string> id =
        window().CreateRow(url, std::nullopt, /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(content::WaitForLoadStop(window().FindTab(*id)->GetContents()));
    return *id;
  }

  // A Peek on `page` over a row, loaded and attached at the card.
  void OpenPeek(const std::string& page) {
    const std::string row = Open(Url("multitask/links.html"));
    peek().Open(row, Url(page), content::Referrer());
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return window().multitask().has_peek() && peek().page(); }));
    ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
    ASSERT_TRUE(
        base::test::RunUntil([&] { return peek().attached_for_testing(); }));
  }

  // A key chord into `contents` through its RenderWidgetHost, which asks the browser first (PreHandleKeyboardEvent)
  // as for a key from the OS (content::SimulateKeyPress skips that).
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

  mojom::CallResultPtr Reader(bool on) {
    CluPeekHandler handler(window().GetWeakPtr());
    CallFuture done;
    handler.Reader(mojom::PeekReaderInput::New(on), done.GetCallback());
    return done.Take();
  }

  const base::DictValue* PeekState() {
    state_ = window().CurrentState();
    return state_.FindDict("windows")
        ->FindDict(window().window_id())
        ->FindDict("peek");
  }

  bool InHistory(const GURL& url) {
    history::HistoryService* history = HistoryServiceFactory::GetForProfile(
        browser()->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS);
    history::BlockUntilHistoryProcessesPendingRequests(history);
    ui_test_utils::HistoryEnumerator enumerator(browser()->GetProfile());
    for (const GURL& seen : enumerator.urls()) {
      if (seen == url) {
        return true;
      }
    }
    return false;
  }

  base::DictValue state_;
};

// Reader in Peek ------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluBetaL5BrowserTest,
                       CluPeekReaderIsRefusedWhileItsSwitchIsOff) {
  OpenPeek("multitask/article.html");
  const mojom::CallResultPtr result = Reader(true);
  EXPECT_FALSE(IsOk(result));
  EXPECT_EQ(Reason(result), "reader-off");
  EXPECT_FALSE(peek().reader_shown());
  EXPECT_TRUE(PeekState()->Find("reader")->is_none());
}

IN_PROC_BROWSER_TEST_F(CluBetaL5BrowserTest,
                       CluPeekReaderShowsTheArticleAndLeavesOnNavigation) {
  CluAppSettings::Get()->SetGlobal(kPeekReaderSwitch, base::Value(true));
  ASSERT_TRUE(CluAppSettings::Get()->GetBool(kPeekReaderSwitch));
  OpenPeek("multitask/article.html");
  ASSERT_TRUE(IsOk(Reader(true)));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().reader_shown(); }));

  const base::DictValue* reader = PeekState()->FindDict("reader");
  ASSERT_TRUE(reader);
  EXPECT_EQ(*reader->FindString("title"), "The case for slow software");
  EXPECT_EQ(*reader->FindString("byline"), "A. Writer");
  EXPECT_GE(*reader->FindInt("minutes"), 1);
  const base::ListValue* blocks = reader->FindList("blocks");
  ASSERT_TRUE(blocks);
  std::string text;
  for (const base::Value& block : *blocks) {
    text += *block.GetDict().FindString("text") + "\n";
  }
  // The nav and the footer are skipped; the article's blocks are kept, the title heading once.
  EXPECT_EQ(text.find("Home"), std::string::npos);
  EXPECT_EQ(text.find("Footer"), std::string::npos);
  EXPECT_NE(text.find("Most tools get faster"), std::string::npos);
  EXPECT_NE(text.find("They wait for you."), std::string::npos);
  EXPECT_EQ(text.find("The case for slow software"), std::string::npos);

  // Off shows the page again.
  ASSERT_TRUE(IsOk(Reader(false)));
  EXPECT_FALSE(peek().reader_shown());
  EXPECT_TRUE(PeekState()->Find("reader")->is_none());

  // A navigation in the Peek leaves Reader.
  ASSERT_TRUE(IsOk(Reader(true)));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().reader_shown(); }));
  peek().Nav(CluPeek::NavAction::kReload);
  ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
  EXPECT_FALSE(peek().reader_shown());

  // Expanding to a tab hands over the page, never the column.
  ASSERT_TRUE(IsOk(Reader(true)));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().reader_shown(); }));
  ASSERT_TRUE(peek().Expand().has_value());
  EXPECT_FALSE(window().multitask().has_peek());
}

IN_PROC_BROWSER_TEST_F(CluBetaL5BrowserTest,
                       CluPeekReaderKeysActOnThePeekNotTheTabUnderIt) {
  ui::TestClipboard::CreateForCurrentThread();
  CluAppSettings::Get()->SetGlobal(kPeekReaderSwitch, base::Value(true));
  OpenPeek("multitask/article.html");
  content::WebContents* tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(tab, peek().page());
  // A reload of the tab under the Peek would drop this.
  ASSERT_TRUE(content::ExecJs(tab, "window.cluMarker = 7"));
  ASSERT_TRUE(IsOk(Reader(true)));
  ASSERT_TRUE(base::test::RunUntil([&] { return peek().reader_shown(); }));
  content::WebContents* under = shell().peek_view()->under_contents();
  ASSERT_TRUE(under);

  // Cmd+Shift+C in the Reader column copies the Peek's address.
  PressKey(under, ui::DomKey::FromCharacter('c'), ui::DomCode::US_C, ui::VKEY_C,
           blink::WebInputEvent::kMetaKey | blink::WebInputEvent::kShiftKey);
  EXPECT_EQ(base::UTF16ToUTF8(ui::clipboard_test_util::ReadText(
                ui::Clipboard::GetForCurrentThread(),
                ui::ClipboardBuffer::kCopyPaste, nullptr)),
            Url("multitask/article.html").spec());
  EXPECT_TRUE(peek().reader_shown());

  // Cmd+R reloads the Peek page (leaving Reader), never the tab under it.
  PressKey(under, ui::DomKey::FromCharacter('r'), ui::DomCode::US_R, ui::VKEY_R,
           blink::WebInputEvent::kMetaKey);
  ASSERT_TRUE(base::test::RunUntil([&] { return !peek().reader_shown(); }));
  ASSERT_TRUE(content::WaitForLoadStop(peek().page()));
  EXPECT_EQ(content::EvalJs(tab, "window.cluMarker"), 7);
  ui::Clipboard::DestroyClipboardForCurrentThread();
}

IN_PROC_BROWSER_TEST_F(CluBetaL5BrowserTest,
                       CluPeekReaderKeepsAPageWithTooLittleText) {
  CluAppSettings::Get()->SetGlobal(kPeekReaderSwitch, base::Value(true));
  OpenPeek("multitask/target.html");
  ASSERT_TRUE(IsOk(Reader(true)));
  // The toast says so; the page stays.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return shell().IsPassiveVisible(0); }));
  EXPECT_FALSE(peek().reader_shown());
  EXPECT_TRUE(peek().attached_for_testing());
}

// Privacy per space ---------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluBetaL5BrowserTest,
                       CluSpacePrivacyIsRefusedWhileItsSwitchIsOff) {
  CluSpacesHandler handler(window().GetWeakPtr());
  CallFuture set;
  handler.SetPrivacy(mojom::SpacesSetPrivacyInput::New(space(), std::nullopt,
                                                       true, std::nullopt,
                                                       std::nullopt),
                     set.GetCallback());
  EXPECT_EQ(Reason(set.Get()), "space-privacy-off");
  EXPECT_FALSE(
      CluSpacesService::Get()->list().FindSpace(space())->privacy.keep_no_history);
  // No guard is attached to pages while the switch is off.
  const std::string row = Open(Url("multitask/target.html"));
  EXPECT_FALSE(CluSpaceHistoryGuard::FromWebContents(
      window().FindTab(row)->GetContents()));
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluBetaL5BrowserTest,
                       DISABLED_CluSpacePrivacyKeepNoHistoryLeavesNoVisits) {
  CluAppSettings::Get()->SetGlobal(kSpacePrivacySwitch, base::Value(true));
  ASSERT_TRUE(CluAppSettings::Get()->GetBool(kSpacePrivacySwitch));

  // Before: the space records history.
  const GURL kept = Url("multitask/target.html?n=kept");
  Open(kept);
  EXPECT_TRUE(InHistory(kept));

  CluSpacesHandler handler(window().GetWeakPtr());
  CallFuture set;
  handler.SetPrivacy(
      mojom::SpacesSetPrivacyInput::New(space(), true, true, 24, false),
      set.GetCallback());
  ASSERT_TRUE(IsOk(set.Get()));
  const SpacePrivacy& privacy =
      CluSpacesService::Get()->list().FindSpace(space())->privacy;
  EXPECT_TRUE(privacy.keep_no_history);
  EXPECT_TRUE(privacy.block_third_party_cookies);
  EXPECT_EQ(privacy.archive_after_hours, 24);
  EXPECT_FALSE(privacy.allow_agents);

  // The state shows it, and the model sweeps the space at its own time.
  state_ = window().CurrentState();
  const base::DictValue* shown = state_.FindDict("spaces")
                                     ->FindDict(space())
                                     ->FindDict("privacy");
  ASSERT_TRUE(shown);
  EXPECT_EQ(shown->FindBool("keepNoHistory"), true);
  EXPECT_EQ(window().model()->FindSpace(space())->archive_after_hours, 24);

  // After: a new tab of the space leaves no visit; the earlier one stays. Chromium's history helper is off the page,
  // so nothing is recorded (and nothing deleted afterwards).
  const GURL hidden = Url("multitask/target.html?n=hidden");
  const std::string row = Open(hidden);
  content::WebContents* contents = window().FindTab(row)->GetContents();
  EXPECT_TRUE(CluSpaceHistoryGuard::KeepsNoHistory(contents));
  EXPECT_FALSE(HistoryTabHelper::FromWebContents(contents));
  EXPECT_FALSE(InHistory(hidden));
  EXPECT_TRUE(InHistory(kept));

  // A redirect chain leaves none of its URLs, and a 404 leaves no visit either.
  const GURL landed = Url("multitask/target.html?n=landed");
  const GURL redirect = Url(base::StrCat({"server-redirect?", landed.spec()}));
  Open(redirect);
  EXPECT_FALSE(InHistory(redirect));
  EXPECT_FALSE(InHistory(landed));
  const GURL missing = Url("multitask/gone.html");
  Open(missing);
  EXPECT_FALSE(InHistory(missing));

  // The switch off: the space's own archive time no longer applies, and history records again.
  CluAppSettings::Get()->SetGlobal(kSpacePrivacySwitch, base::Value(false));
  EXPECT_EQ(window().model()->FindSpace(space())->archive_after_hours, 0);
  // The tab that kept no history gets Chromium's history helper back.
  EXPECT_TRUE(HistoryTabHelper::FromWebContents(contents));
  EXPECT_FALSE(CluSpaceHistoryGuard::FromWebContents(contents));
  const GURL again = Url("multitask/target.html?n=again");
  Open(again);
  EXPECT_TRUE(InHistory(again));
}

// Held in this release: its switch reads off whatever is stored, so the feature can't
// turn on here. Drop DISABLED_ when the feature ships.
IN_PROC_BROWSER_TEST_F(CluBetaL5BrowserTest,
                       DISABLED_CluSpacePrivacySwitchOnCoversTabsAlreadyOpen) {
  // Keep no history is stored from an earlier session; the switch is then off.
  CluAppSettings::Get()->SetGlobal(kSpacePrivacySwitch, base::Value(true));
  CluSpacesHandler handler(window().GetWeakPtr());
  CallFuture set;
  handler.SetPrivacy(mojom::SpacesSetPrivacyInput::New(
                         space(), std::nullopt, true, std::nullopt, std::nullopt),
                     set.GetCallback());
  ASSERT_TRUE(IsOk(set.Get()));
  CluAppSettings::Get()->SetGlobal(kSpacePrivacySwitch, base::Value(false));

  // A tab opened while the switch is off records history as usual.
  const GURL before = Url("multitask/target.html?n=before");
  const std::string row = Open(before);
  content::WebContents* contents = window().FindTab(row)->GetContents();
  EXPECT_TRUE(InHistory(before));
  EXPECT_TRUE(HistoryTabHelper::FromWebContents(contents));

  // The switch on: that open tab stops recording at once.
  CluAppSettings::Get()->SetGlobal(kSpacePrivacySwitch, base::Value(true));
  EXPECT_FALSE(HistoryTabHelper::FromWebContents(contents));
  const GURL after = Url("multitask/target.html?n=after");
  ASSERT_TRUE(content::NavigateToURL(contents, after));
  EXPECT_FALSE(InHistory(after));

  // Keep no history off for the space: the tab records again.
  CallFuture unset;
  handler.SetPrivacy(mojom::SpacesSetPrivacyInput::New(space(), std::nullopt,
                                                       false, std::nullopt,
                                                       std::nullopt),
                     unset.GetCallback());
  ASSERT_TRUE(IsOk(unset.Get()));
  EXPECT_TRUE(HistoryTabHelper::FromWebContents(contents));
  const GURL resumed = Url("multitask/target.html?n=resumed");
  ASSERT_TRUE(content::NavigateToURL(contents, resumed));
  EXPECT_TRUE(InHistory(resumed));
}

}  // namespace
}  // namespace clu
