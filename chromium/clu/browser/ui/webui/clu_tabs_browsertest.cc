// Copyright 2026 The Rio Authors. All rights reserved.

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/base_paths.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/simple_test_clock.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/common/pref_names.h"
#include "clu/browser/commands/clu_command_routes.h"
#include "clu/browser/model/clu_menu_items.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_model_service_factory.h"
#include "clu/browser/ui/views/frame/clu_live_preview.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_tab_menu.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_prefs.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/webui/clu_gmail_feed.h"
#include "clu/browser/ui/webui/clu_haptic.h"
#include "clu/browser/ui/webui/clu_icon_backfill.h"
#include "clu/browser/ui/webui/clu_live_folders.h"
#include "clu/browser/ui/webui/clu_overlay_rects.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/tabs/public/tab_interface.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/base/filename_util.h"
#include "net/base/net_errors.h"
#include "net/base/network_change_notifier.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

// Tabs on Chromium, against real pages in real tab strips, the real frame WebUI, and the handlers the bridge calls.
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

constexpr char kWaitForSelector[] = R"(
  new Promise(resolve => {
    const check = () => document.querySelector($1) ? resolve(true)
                                                     : setTimeout(check, 20);
    check();
  }))";

constexpr char kCenterOf[] = R"(
  (() => {
    const r = document.querySelector($1).getBoundingClientRect();
    return [Math.round(r.x + r.width / 2), Math.round(r.y + r.height / 2)];
  })())";

bool IsOk(const mojom::CallResultPtr& result) {
  return result && result->is_value_json();
}

std::string Reason(const mojom::CallResultPtr& result) {
  return result && result->is_error()
             ? result->get_error()->reason.value_or(std::string())
             : std::string();
}

mojom::ErrorCode Code(const mojom::CallResultPtr& result) {
  return result->get_error()->code;
}

mojom::DropTargetPtr Favorite(int index) {
  return mojom::DropTarget::NewFavorite(
      mojom::DropTargetFavorite::New("favorite", index));
}

mojom::DropTargetPtr TodayOf(const std::string& space, int index) {
  return mojom::DropTarget::NewToday(
      mojom::DropTargetToday::New("today", space, index, std::nullopt));
}

mojom::DropTargetPtr PinnedOf(const std::string& space,
                              std::optional<std::string> parent,
                              int index) {
  return mojom::DropTarget::NewPinned(
      mojom::DropTargetPinned::New("pinned", space, std::move(parent), index,
                                   std::nullopt));
}

// Records the privacy flags of the last write (TestClipboard drops them).
class PrivacyRecordingClipboard : public ui::TestClipboard {
 public:
  void WritePortableAndPlatformRepresentations(
      ui::ClipboardBuffer buffer,
      const ObjectMap& objects,
      const std::vector<RawData>& raw_objects,
      std::vector<PlatformRepresentation> platform_representations,
      std::unique_ptr<ui::DataTransferEndpoint> data_src,
      uint32_t privacy_types) override {
    last_privacy_types = privacy_types;
    ui::TestClipboard::WritePortableAndPlatformRepresentations(
        buffer, objects, raw_objects, std::move(platform_representations),
        std::move(data_src), privacy_types);
  }

  uint32_t last_privacy_types = 0;
};

class CluTabsBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // Every Google host resolves to the test server, so the Gmail and Calendar rows never reach Google. Here, not in a
    // test: the host resolver takes no rule once SetUpOnMainThread() returns.
    host_resolver()->AddRule("*.google.com", "127.0.0.1");
    // Another site's row (CluTabsOtherSiteRowHasNoLivePreview) is github.com, also served by a test server.
    host_resolver()->AddRule("github.com", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    profile_ = browser()->GetProfile();
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(content::WaitForLoadStop(shell().frame_contents()));
    // Copy Link and Copy URLs write here, never to the Mac's own pasteboard.
    ui::TestClipboard::CreateForCurrentThread();
  }

  void TearDownOnMainThread() override {
    // Through the profile: a test may have closed browser(), which then dangles. Closing the last window quits,
    // and the profile may be gone or shutting down; its model then never reads the clock again.
    if (g_browser_process->profile_manager()->IsValidProfile(profile_) &&
        !profile_->ShutdownStarted()) {
      if (CluModelService* model =
              CluModelServiceFactory::GetForProfile(profile_)) {
        model->SetClockForTesting(nullptr);
      }
    }
    ui::Clipboard::DestroyClipboardForCurrentThread();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluShell& shell() { return *CluShell::From(browser()); }
  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluModelService& model() { return *window().model(); }
  const CluTabTree& tree() { return model().tree(); }
  TabStripModel& strip() { return *browser()->GetTabStripModel(); }
  std::string space() { return window().space_id(); }

  // Google's and GitHub's hosts are on Chromium's HSTS preload list, so an http:// page there is upgraded to https://
  // and never loads from a plain test server. A TYPE_HTTPS server with this certificate (from the test root, for
  // `hosts` and for 127.0.0.1, where a test points the Gmail feed) serves them.
  static net::EmbeddedTestServer::ServerCertificateConfig HttpsCertFor(
      std::vector<std::string> hosts) {
    net::EmbeddedTestServer::ServerCertificateConfig cert;
    cert.dns_names = std::move(hosts);
    cert.ip_addresses = {net::IPAddress::IPv4Localhost()};
    return cert;
  }

  virtual GURL Url(const std::string& page) {
    return embedded_test_server()->GetURL(base::StrCat({"/tabs/", page}));
  }

  // A Today row on `page`, shown and loaded.
  std::string Open(const std::string& page) {
    base::expected<std::string, std::string> id =
        window().CreateRow(Url(page), std::nullopt, /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(content::WaitForLoadStop(Contents(id.value())));
    return id.value();
  }

  content::WebContents* Contents(const std::string& row_id) {
    tabs::TabInterface* tab = window().FindTab(row_id);
    return tab ? tab->GetContents() : nullptr;
  }

  // Every write posted so far has landed in clu.db.
  void FlushStore() {
    base::RunLoop loop;
    model().FlushForTesting(loop.QuitClosure());
    loop.Run();
  }

  ArchivePage Archive(const std::string& query = std::string()) {
    base::test::TestFuture<ArchivePage> page;
    model().ListArchive(query, std::string(), 100, page.GetCallback());
    return page.Take();
  }

  // Rows of the strip that are rows (the placeholder left out).
  int LivePages() {
    int count = 0;
    for (int i = 0; i < strip().count(); ++i) {
      if (!CluPlaceholder::Is(strip().GetWebContentsAt(i))) {
        ++count;
      }
    }
    return count;
  }

  void WaitForSelector(content::WebContents* contents,
                       const std::string& selector) {
    EXPECT_EQ(true, content::EvalJs(contents, content::JsReplace(
                                                  kWaitForSelector, selector)));
  }

  std::string RowSelector(const std::string& id) {
    return base::StrCat({"nav.clu-sidebar [data-tab-id=\"", id, "\"]"});
  }

  // Outlives every model call: TearDownOnMainThread() takes it back from the model.
  base::SimpleTestClock clock_;
  raw_ptr<Profile, AcrossTasksDanglingUntriaged> profile_ = nullptr;
};

// 12.5 box 1 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsMoveRulesHoldThroughTheTabsHandler) {
  CluTabsHandler tabs(window().GetWeakPtr());
  CluFoldersHandler folders(window().GetWeakPtr());
  std::vector<std::string> ids;
  for (int i = 0; i < kMaxFavorites + 1; ++i) {
    base::expected<std::string, std::string> id = window().CreateRow(
        Url("a.html"), std::nullopt, /*activate=*/false);
    ASSERT_TRUE(id.has_value());
    ids.push_back(id.value());
  }
  // Favorites take 12; the 13th is refused with its toast reason.
  for (int i = 0; i < kMaxFavorites; ++i) {
    CallFuture moved;
    tabs.Move(mojom::TabsMoveInput::New(ids[i], Favorite(i), std::nullopt,
                                        std::nullopt, std::nullopt),
              moved.GetCallback());
    ASSERT_TRUE(IsOk(moved.Get())) << i;
  }
  CallFuture full;
  tabs.Move(mojom::TabsMoveInput::New(ids.back(), Favorite(0), std::nullopt,
                                      /*ask=*/true, std::nullopt),
            full.GetCallback());
  EXPECT_EQ(Reason(full.Get()), "favorites-full");
  EXPECT_EQ(tree().Favorites().size(), static_cast<size_t>(kMaxFavorites));
  EXPECT_EQ(tree().Get(ids.back())->section, Section::kToday);
  // ask=true (a sidebar drop) shows the toast in this window.
  const base::DictValue state = window().CurrentState();
  const base::ListValue* toasts = state.FindDict("windows")
                                      ->FindDict(window().window_id())
                                      ->FindList("toasts");
  ASSERT_EQ(toasts->size(), 1u);
  EXPECT_EQ(*(*toasts)[0].GetDict().FindString("text"), "Favorites are full");

  // Folders nest 8 deep; a ninth level is refused, and a folder never goes to Today.
  std::optional<std::string> parent;
  std::string deepest;
  for (int level = 1; level <= kMaxFolderDepth; ++level) {
    CallFuture created;
    folders.Create(mojom::FoldersCreateInput::New(space(), parent),
                   created.GetCallback());
    mojom::CallResultPtr result = created.Take();
    ASSERT_TRUE(IsOk(result)) << level;
    deepest = *base::JSONReader::ReadDict(result->get_value_json(),
                                          base::JSON_PARSE_RFC)
                   ->FindString("folderId");
    parent = deepest;
  }
  CallFuture too_deep;
  folders.Create(mojom::FoldersCreateInput::New(space(), deepest),
                 too_deep.GetCallback());
  EXPECT_EQ(Reason(too_deep.Get()), "too-deep");
  const std::string root = tree().Pinned(space()).front();
  CallFuture folder_to_today;
  tabs.Move(mojom::TabsMoveInput::New(root, TodayOf(space(), 0), std::nullopt,
                                      std::nullopt, std::nullopt),
            folder_to_today.GetCallback());
  EXPECT_EQ(Reason(folder_to_today.Get()), "folder-not-allowed");

  // Custom icons: one emoji on a pinned row or folder; "ab" and Today rows are refused.
  CallFuture pin;
  tabs.Move(mojom::TabsMoveInput::New(ids.back(), PinnedOf(space(), deepest, 0),
                                      std::nullopt, std::nullopt, std::nullopt),
            pin.GetCallback());
  ASSERT_TRUE(IsOk(pin.Get()));
  CallFuture icon;
  tabs.SetIcon(mojom::TabsSetIconInput::New(ids.back(), "\xF0\x9F\x93\x8C"),
               icon.GetCallback());
  EXPECT_TRUE(IsOk(icon.Get()));
  EXPECT_EQ(tree().Get(ids.back())->custom_icon, "\xF0\x9F\x93\x8C");
  CallFuture two_letters;
  tabs.SetIcon(mojom::TabsSetIconInput::New(root, "ab"),
               two_letters.GetCallback());
  EXPECT_EQ(Reason(two_letters.Get()), "not-one-emoji");
  const std::string today =
      window().CreateRow(Url("b.html"), std::nullopt, false).value();
  CallFuture on_today;
  tabs.SetIcon(mojom::TabsSetIconInput::New(today, "\xF0\x9F\x93\x8C"),
               on_today.GetCallback());
  EXPECT_EQ(Reason(on_today.Get()), "bad-target");

  // A URL the policy refuses never becomes a row.
  const size_t rows = tree().size();
  CallFuture script;
  tabs.Create(mojom::TabsCreateInput::New(std::nullopt, "javascript:alert(1)",
                                          true),
              script.GetCallback());
  EXPECT_EQ(Reason(script.Get()), "blocked-url");
  EXPECT_EQ(tree().size(), rows);
}

// Advanced's "Haptic feedback when reordering tabs" (tabs.reorderHaptic): a sidebar drop (`drop`) that moves rows ticks
// the trackpad; a move from elsewhere, a refused drop and a drop with the switch off do not.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsASidebarDropTicksTheTrackpadUnlessTheSwitchIsOff) {
  CluTabsHandler tabs(window().GetWeakPtr());
  std::vector<std::string> ids;
  for (int i = 0; i < 3; ++i) {
    base::expected<std::string, std::string> id = window().CreateRow(
        Url("a.html"), std::nullopt, /*activate=*/false);
    ASSERT_TRUE(id.has_value());
    ids.push_back(id.value());
  }
  ASSERT_TRUE(CluAppSettings::Get()->GetBool(kReorderHapticKey));
  const int before = ReorderHapticsForTesting();

  CallFuture dropped;
  tabs.Move(mojom::TabsMoveInput::New(ids[2], TodayOf(space(), 0),
                                      std::nullopt, /*ask=*/true, /*drop=*/true),
            dropped.GetCallback());
  ASSERT_TRUE(IsOk(dropped.Get()));
  EXPECT_EQ(ReorderHapticsForTesting(), before + 1);
  CallFuture bulk;
  tabs.Bulk(mojom::TabsBulkInput::NewMove(mojom::TabsBulkInputMove::New(
                std::vector<std::string>{ids[0], ids[1]}, "move",
                TodayOf(space(), 0), std::nullopt, /*ask=*/true, /*drop=*/true,
                /*tidy=*/std::nullopt)),
            bulk.GetCallback());
  ASSERT_TRUE(IsOk(bulk.Get()));
  EXPECT_EQ(ReorderHapticsForTesting(), before + 2);

  CallFuture elsewhere;
  tabs.Move(mojom::TabsMoveInput::New(ids[1], TodayOf(space(), 0),
                                      std::nullopt, std::nullopt, std::nullopt),
            elsewhere.GetCallback());
  ASSERT_TRUE(IsOk(elsewhere.Get()));
  // The command bar's Pin to <folder> asks for the cross-profile confirm but is no drop.
  CallFuture keyboard;
  tabs.Move(mojom::TabsMoveInput::New(ids[1], TodayOf(space(), 1),
                                      std::nullopt, /*ask=*/true, std::nullopt),
            keyboard.GetCallback());
  ASSERT_TRUE(IsOk(keyboard.Get()));
  EXPECT_EQ(ReorderHapticsForTesting(), before + 2);
  CallFuture refused;
  tabs.Move(mojom::TabsMoveInput::New("missing", TodayOf(space(), 0),
                                      std::nullopt, /*ask=*/true, /*drop=*/true),
            refused.GetCallback());
  EXPECT_FALSE(IsOk(refused.Get()));
  EXPECT_EQ(ReorderHapticsForTesting(), before + 2);

  CluAppSettings::Get()->SetGlobal(kReorderHapticKey, base::Value(false));
  CallFuture quiet;
  tabs.Move(mojom::TabsMoveInput::New(ids[0], TodayOf(space(), 0),
                                      std::nullopt, /*ask=*/true, /*drop=*/true),
            quiet.GetCallback());
  ASSERT_TRUE(IsOk(quiet.Get()));
  EXPECT_EQ(ReorderHapticsForTesting(), before + 2);
  CluAppSettings::Get()->SetGlobal(kReorderHapticKey, base::Value(true));
}

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsTheFrameRendersFavoritesPinnedFoldersAndToday) {
  const std::string favorite = Open("a.html");
  ASSERT_TRUE(window().MoveRows({favorite}, DropTarget::Favorite(0), false)
                  .has_value());
  const std::string folder =
      model()
          .mutable_tree()
          .CreateFolder(space(), std::string(), "Reading", std::nullopt,
                        model().NowMs())
          .value();
  model().Commit();
  const std::string pinned = Open("b.html");
  ASSERT_TRUE(window()
                  .MoveRows({pinned}, DropTarget::Pinned(space(), folder, 0),
                            false)
                  .has_value());
  const std::string today = Open("c.html");
  content::WebContents* frame = shell().frame_contents();
  WaitForSelector(frame,
                  base::StrCat({".clu-favorites [data-tab-id=\"", favorite, "\"]"}));
  WaitForSelector(frame, base::StrCat({"[data-folder-id=\"", folder, "\"]"}));
  WaitForSelector(frame, RowSelector(pinned));
  WaitForSelector(frame, RowSelector(today));
  // The active row is marked; navigating a pinned row off its pinned URL shows it.
  EXPECT_EQ("true", content::EvalJs(
                        frame, content::JsReplace(
                                   "document.querySelector($1).dataset.active",
                                   RowSelector(today))));
  ASSERT_TRUE(window().ActivateRow(pinned));
  ASSERT_TRUE(content::NavigateToURL(Contents(pinned), Url("a.html")));
  WaitForSelector(frame, RowSelector(pinned) + "[data-off-pinned=\"true\"]");
}

// 12.5 box 2 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsClosingTodayArchivesAndClosingPinnedResets) {
  const std::string c = Open("c.html");
  const std::string b = Open("b.html");
  const std::string a = Open("a.html");
  ASSERT_TRUE(window().ActivateRow(b));
  // Cmd+W is IDC_CLOSE_TAB: the Today row archives with reason close, and the row that takes its place shows.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
  ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(b); }));
  EXPECT_EQ(window().ActiveRowId(), c);
  EXPECT_FALSE(Contents(b));
  const ArchivePage page = Archive();
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].reason, ArchiveReason::kClose);
  EXPECT_EQ(GURL(page.rows[0].url), Url("b.html"));

  // A pinned row keeps its place, loses its page, and reads as its pinned URL again.
  ASSERT_TRUE(
      window().MoveRows({a}, DropTarget::Pinned(space(), "", 0), false).has_value());
  ASSERT_TRUE(window().ActivateRow(a));
  ASSERT_TRUE(content::NavigateToURL(Contents(a), Url("b.html")));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return GURL(tree().Get(a)->url) == Url("b.html"); }));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
  ASSERT_TRUE(base::test::RunUntil([&] { return !Contents(a); }));
  ASSERT_TRUE(tree().Get(a));
  EXPECT_EQ(GURL(tree().Get(a)->url), Url("a.html"));
  EXPECT_EQ(Archive().rows.size(), 1u);

  // Activating it again loads its pinned URL with no history.
  ASSERT_TRUE(window().ActivateRow(a));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(a)));
  EXPECT_EQ(Contents(a)->GetLastCommittedURL(), Url("a.html"));
  EXPECT_EQ(Contents(a)->GetController().GetEntryCount(), 1);
}

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsCmdWNeverClosesTheWindowWhileARowShows) {
  // The startup tab is a row; closing every row leaves the window open on its empty state.
  while (!window().ActiveRowId().empty()) {
    const std::string active = window().ActiveRowId();
    ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
    ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(active); }));
  }
  EXPECT_EQ(LivePages(), 0);
  EXPECT_TRUE(window().HasPlaceholderForTesting());
  EXPECT_FALSE(shell().page_shown());
  // With no row showing, Cmd+W closes the window.
  ui_test_utils::BrowserDestroyedObserver destroyed(browser());
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
  destroyed.Wait();
}

// The close rule for a close Clu did not start: a window showing one row keeps a background placeholder, so when that
// page closes itself the strip never empties (Browser::TabStripEmpty() would close the window). The row is archived
// and the window shows its empty state.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsAPageThatClosesItselfLeavesTheWindowOpen) {
  while (!window().ActiveRowId().empty()) {
    const std::string active = window().ActiveRowId();
    ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
    ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(active); }));
  }
  const std::string a = Open("a.html");
  ASSERT_TRUE(base::test::RunUntil([&] { return LivePages() == 1; }));
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(window().HasPlaceholderForTesting());

  // One history entry, so the page may close itself.
  ASSERT_TRUE(content::ExecJs(Contents(a), "window.close()"));
  ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(a); }));
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(std::ranges::contains(GetAllBrowserWindowInterfaces(),
                                    static_cast<BrowserWindowInterface*>(
                                        browser())));
  EXPECT_EQ(LivePages(), 0);
  EXPECT_EQ(Archive(Url("a.html").spec()).rows.size(), 1u);
  EXPECT_FALSE(shell().page_shown());
}

// A page moved into a window without Clu's shell (an extension's chrome.windows.create({tabId, type: 'popup'})) has
// left Clu: its row closes as usual, instead of loading a second page for it later.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsAPageMovedToAPopupClosesItsRow) {
  const std::string a = Open("a.html");
  BrowserWindowInterface* popup = CreateBrowserWindow(BrowserWindowCreateParams(
      BrowserWindowInterface::TYPE_POPUP, *profile_, /*from_user_gesture=*/true));
  ASSERT_TRUE(popup);
  ASSERT_FALSE(CluShell::From(popup));
  ASSERT_NE(strip().GetIndexOfWebContents(Contents(a)), TabStripModel::kNoTab);
  std::unique_ptr<tabs::TabModel> detached = strip().DetachTabAtForInsertion(
      strip().GetIndexOfWebContents(Contents(a)));
  popup->GetTabStripModel()->InsertDetachedTabAt(0, std::move(detached),
                                                 AddTabTypes::ADD_ACTIVE);
  ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(a); }));
  EXPECT_EQ(Archive(Url("a.html").spec()).rows.size(), 1u);
  EXPECT_NE(window().ActiveRowId(), a);
}

// 12.5 box 3 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsEveryMenuItemRuns) {
  CluTabMenu& menu = window().tab_menu();
  const std::string row = Open("a.html");
  CluTabMenu::Request request;
  request.menu = "row";
  request.node_id = row;

  // Move to lists the spaces, the row's own checked and enabled, then New Space….
  const std::vector<MenuItem> items = menu.Build(request, true);
  const auto move_to = std::ranges::find(items, std::string(kMenuMoveTo),
                                         &MenuItem::id);
  ASSERT_NE(move_to, items.end());
  const auto home = std::ranges::find(
      move_to->submenu,
      MoveToId({.kind = MoveToPick::Kind::kToday, .space_id = space()},
               kMenuMoveTo),
      &MenuItem::id);
  ASSERT_NE(home, move_to->submenu.end());
  EXPECT_TRUE(home->enabled);
  EXPECT_TRUE(home->checked);
  EXPECT_EQ(move_to->submenu.back().label, "New Space…");
  // Picking the checked space leaves the row where it is.
  const std::string home_id = home->id;
  const std::vector<std::string> before = tree().Today(space());
  menu.Run(request, home_id, std::string());
  EXPECT_EQ(tree().Today(space()), before);
  EXPECT_EQ(tree().Get(row)->space_id, space());

  // Copy Link puts the URL without tracking parameters on the clipboard.
  menu.Run(request, kMenuCopyLink, std::string());
  EXPECT_EQ(ui::clipboard_test_util::ReadText(
                ui::Clipboard::GetForCurrentThread(),
                ui::ClipboardBuffer::kCopyPaste, nullptr),
            base::UTF8ToUTF16(Url("a.html").spec()));
  // Rename answers the row to rename inline.
  EXPECT_EQ(menu.Run(request, kMenuRename, std::string()), row);
  // Mute is off while the page is silent: the pick does nothing.
  menu.Run(request, kMenuMute, std::string());
  EXPECT_FALSE(tree().Get(row)->muted);
  EXPECT_FALSE(Contents(row)->IsAudioMuted());
  // Duplicate lands below a Today source and shows.
  menu.Run(request, kMenuDuplicate, std::string());
  ASSERT_EQ(tree().Today(space()).size(), 3u);
  EXPECT_EQ(tree().Today(space())[0], row);
  const std::string copy = tree().Today(space())[1];
  EXPECT_EQ(window().ActiveRowId(), copy);
  // A Today row's menu has no Pin item (Cmd+D or a drag pins it).
  EXPECT_FALSE(menu.Run(request, kMenuPin, std::string()).has_value());
  EXPECT_EQ(tree().Get(row)->section, Section::kToday);
  ASSERT_TRUE(window().TogglePin(row).has_value());
  EXPECT_EQ(tree().Get(row)->section, Section::kPinned);
  menu.Run(request, kMenuPinnedUrlEnter, std::string());
  EXPECT_EQ(*window()
                 .CurrentState()
                 .FindDict("windows")
                 ->FindDict(window().window_id())
                 ->FindListByDottedPath("overlay.surfaces")
                 ->front()
                 .GetDict()
                 .FindString("surface"),
            "tabs.pinnedUrl");
  // A favorite's own item takes it back to Pinned.
  ASSERT_TRUE(
      window().MoveRows({row}, DropTarget::Favorite(0), /*toast=*/false).has_value());
  EXPECT_EQ(tree().Get(row)->section, Section::kFavorite);
  menu.Run(request, kMenuFavorite, std::string());
  EXPECT_EQ(tree().Get(row)->section, Section::kPinned);
  // Remove Pin closes a pinned tab into the archive.
  CluTabMenu::Request on_copy = request;
  on_copy.node_id = copy;
  ASSERT_TRUE(window().TogglePin(copy).has_value());
  ASSERT_EQ(tree().Get(copy)->section, Section::kPinned);
  menu.Run(on_copy, kMenuPin, std::string());
  EXPECT_FALSE(tree().Get(copy));
  // Cmd+D takes a pinned row back to Today.
  ASSERT_TRUE(window().TogglePin(row).has_value());
  EXPECT_EQ(tree().Get(row)->section, Section::kToday);

  // Archive Tabs Above, Below and Other take exactly those Today rows.
  const std::string top = Open("b.html");
  const std::string middle = Open("c.html");
  // Today is now [middle, top, row, startup tab].
  CluTabMenu::Request on_top = request;
  on_top.node_id = top;
  menu.Run(on_top, kMenuArchiveAbove, std::string());
  EXPECT_FALSE(tree().Get(middle));
  EXPECT_TRUE(tree().Get(top));
  menu.Run(on_top, kMenuArchiveBelow, std::string());
  EXPECT_EQ(tree().Today(space()), std::vector<std::string>{top});
  menu.Run(on_top, kMenuArchive, std::string());
  EXPECT_FALSE(tree().Get(top));

  // Folder menu: New Folder (+ menu), New Folder Inside, Set Icon, Delete Folder.
  CluTabMenu::Request plus;
  plus.menu = "new";
  const std::optional<std::string> folder =
      menu.Run(plus, kMenuNewFolder, std::string());
  ASSERT_TRUE(folder);
  CluTabMenu::Request on_folder;
  on_folder.menu = "row";
  on_folder.node_id = *folder;
  const std::optional<std::string> inner =
      menu.Run(on_folder, kMenuNewFolderInside, std::string());
  ASSERT_TRUE(inner);
  EXPECT_EQ(tree().Get(*inner)->parent_id, *folder);
  // The folder menu, item by item, and Duplicate puts a copy (with its nested folder)
  // right after it.
  auto labels = [](const std::vector<MenuItem>& items) {
    std::vector<std::string> out;
    for (const MenuItem& item : items) {
      out.push_back(item.separator ? "-" : item.label);
    }
    return out;
  };
  EXPECT_EQ(labels(menu.Build(on_folder, false)),
            (std::vector<std::string>{
                "Share Folder…", "-", "New Nested Folder…",
                "Turn “Untitled” into Space", "Copy All Links",
                "Copy All Links as Markdown", "-", "Change Icon…", "Rename…",
                "-", "Duplicate", "Move to", "-", "Delete"}));
  const size_t roots = tree().Pinned(space()).size();
  menu.Run(on_folder, kMenuFolderDuplicate, std::string());
  ASSERT_EQ(tree().Pinned(space()).size(), roots + 1);
  const auto folder_at = std::ranges::find(tree().Pinned(space()), *folder);
  ASSERT_NE(folder_at + 1, tree().Pinned(space()).end());
  const std::string folder_copy = *(folder_at + 1);
  EXPECT_TRUE(tree().Get(folder_copy)->is_folder());
  EXPECT_EQ(tree().Children(folder_copy).size(), 1u);
  // Empty sidebar space opens the space menu (the frame asks for menu "space" with the window's space).
  CluTabMenu::Request on_space;
  on_space.menu = "space";
  on_space.node_id = space();
  std::vector<std::string> space_labels = labels(menu.Build(on_space, false));
  ASSERT_EQ(space_labels.size(), 14u);
  EXPECT_TRUE(space_labels[9].starts_with("Export “"));
  EXPECT_TRUE(space_labels[9].ends_with("” into Folder"));
  space_labels[9] = "Export";
  EXPECT_EQ(space_labels,
            (std::vector<std::string>{
                "Change Space Icon…", "Rename Space…", "Edit Theme Color…",
                "Set Profile", "-", "New Folder", "Live Folders", "-",
                "Share Space…", "Export", "-", "Manage Spaces…", "-",
                "Delete Space"}));
  CluTabMenu::Request on_folder_copy = on_folder;
  on_folder_copy.node_id = folder_copy;
  menu.Run(on_folder_copy, kMenuDeleteFolder, std::string());
  menu.Run(on_folder, kMenuSetIcon, std::string());
  menu.Run(on_folder, kMenuDeleteFolder, std::string());
  EXPECT_FALSE(tree().Get(*folder));
  EXPECT_FALSE(tree().Get(*inner));
  EXPECT_FALSE(tree().Get(folder_copy));

  // Empty area: New Tab opens the command bar, Paste and Go opens what the clipboard holds.
  CluTabMenu::Request empty;
  empty.menu = "empty";
  menu.Run(empty, kMenuNewTab, std::string());
  ASSERT_TRUE(window().command_session());
  EXPECT_EQ(window().command_session()->mode, "new-tab");
  window().CloseCommandBar();
  menu.Run(empty, kMenuPasteAndGo, Url("c.html").spec());
  EXPECT_TRUE(base::test::RunUntil([&] {
    tabs::TabInterface* active = window().ActiveTab();
    return active && active->GetContents()->GetVisibleURL() == Url("c.html");
  }));

  // Multi-select: Copy URLs as Markdown, Move N Tabs To, Archive N Tabs.
  const std::string one = Open("a.html");
  const std::string two = Open("b.html");
  CluTabMenu::Request multi;
  multi.menu = "row";
  multi.tab_ids = {one, two};
  menu.Run(multi, kMenuBulkCopyMarkdown, std::string());
  EXPECT_EQ(ui::clipboard_test_util::ReadText(
                ui::Clipboard::GetForCurrentThread(),
                ui::ClipboardBuffer::kCopyPaste, nullptr),
            base::UTF8ToUTF16(base::StrCat({"[A](", Url("a.html").spec(),
                                            ")\n[B](", Url("b.html").spec(),
                                            ")"})));
  menu.Run(multi,
           MoveToId({.kind = MoveToPick::Kind::kPinned, .space_id = space()},
                    kMenuBulkMoveTo),
           std::string());
  EXPECT_EQ(tree().Get(one)->section, Section::kPinned);
  EXPECT_EQ(tree().Get(two)->section, Section::kPinned);
  // Add to Split View is enabled for two tabs of the window's space and makes them one split.
  const std::vector<MenuItem> multi_items = menu.Build(multi, false);
  const auto split_item = std::ranges::find(multi_items, std::string(kMenuBulkSplit), &MenuItem::id);
  ASSERT_NE(split_item, multi_items.end());
  EXPECT_TRUE(split_item->enabled);
  menu.Run(multi, kMenuBulkSplit, std::string());
  ASSERT_TRUE(model().SplitOf(one));
  EXPECT_EQ(model().SplitOf(one), model().SplitOf(two));
  menu.Run(multi, kMenuBulkArchive, std::string());
  EXPECT_FALSE(tree().Get(one));
  EXPECT_FALSE(tree().Get(two));

  // Move Tab to New Window (the Tabs menu; the row menu no longer has it) takes the same page to a new window.
  const std::string moving = Open("c.html");
  content::WebContents* page = Contents(moving);
  ui_test_utils::BrowserCreatedObserver created;
  CluTabMenu::Request on_moving = request;
  on_moving.node_id = moving;
  window().MoveRowToNewWindow(moving);
  BrowserWindowInterface* other = created.Wait();
  ASSERT_TRUE(other);
  EXPECT_NE(window().ActiveRowId(), moving);
  CluWindowState* other_state = CluWindowState::GetOrCreate(other);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return other_state->ActiveRowId() == moving; }));
  EXPECT_EQ(other_state->FindTab(moving)->GetContents(), page);
}

// 12.5 box 4 ---------------------------------------------------------------------------------------------------------

// A pinned row's Open in Split View puts it beside the page on screen.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsOpenInSplitViewFromAPinnedRow) {
  const std::string row = Open("a.html");
  const std::string shown = Open("b.html");
  ASSERT_TRUE(window().TogglePin(row).has_value());
  ASSERT_EQ(window().ActiveRowId(), shown);
  CluTabMenu& menu = window().tab_menu();
  CluTabMenu::Request request;
  request.menu = "row";
  request.node_id = row;
  menu.Run(request, kMenuOpenInSplit, std::string());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return tree().Get(row)->split_id.has_value() &&
           tree().Get(row)->split_id == tree().Get(shown)->split_id;
  }));
}

// Pinning slides the row once (110 ms), its favicon does not
// fade in again in its new list, a later state push that moves nothing starts no motion, and once the slide is done
// nothing in the sidebar animates at rest.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsPinSlidesOnceAndRestsStill) {
  const std::string other = Open("a.html");
  const std::string row = Open("b.html");
  content::WebContents* frame = shell().frame_contents();
  WaitForSelector(frame, base::StrCat({".clu-today-divider ~ ", RowSelector(row)}));
  ASSERT_TRUE(content::ExecJs(frame, R"(
      window.cluAnimLog = [];
      const original = Element.prototype.animate;
      Element.prototype.animate = function (keyframes, options) {
        window.cluAnimLog.push({tab: this.getAttribute('data-tab-id'), id: options?.id ?? '',
                                ms: options?.duration});
        return original.call(this, keyframes, options);
      };)"));
  ASSERT_TRUE(window().TogglePin(row).has_value());
  WaitForSelector(frame, base::StrCat({RowSelector(row), " ~ .clu-today-divider"}));
  // Finite animations in the sidebar, by name (an equalizer that loops while audio plays is not motion at rest).
  static constexpr char kRunning[] = R"(
      (() => {
        const nav = document.querySelector('nav.clu-sidebar');
        return document.getAnimations()
            .filter((a) => a.playState === 'running' &&
                           a.effect?.getComputedTiming().iterations !== Infinity &&
                           nav.contains(a.effect?.target))
            .map((a) => a.animationName || a.id || 'script').join(',');
      })())";
  EXPECT_EQ(std::string::npos,
            content::EvalJs(frame, kRunning).ExtractString().find("clu-fade-in"));
  EXPECT_EQ("clu-row-flip:110", content::EvalJs(frame, content::JsReplace(R"(
      window.cluAnimLog.filter((a) => a.tab === $1).map((a) => a.id + ':' + a.ms).join(','))",
                                                     row)));
  // A push that moves nothing: the other row's title changes.
  ASSERT_TRUE(content::ExecJs(Contents(other), "document.title = 'Echo'"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, content::JsReplace(
                                      "document.querySelector($1 + ' .clu-row-title')"
                                      "?.textContent === 'Echo'",
                                      RowSelector(other)))
        .ExtractBool();
  }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, kRunning).ExtractString().empty();
  }));
  EXPECT_EQ(1, content::EvalJs(frame, content::JsReplace(
                   "window.cluAnimLog.filter((a) => a.tab === $1).length", row)));
}

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsDraggingATodayRowPinsIt) {
  const std::string row = Open("a.html");
  const std::string other = Open("b.html");
  ASSERT_TRUE(window()
                  .MoveRows({other}, DropTarget::Pinned(space(), "", 0), false)
                  .has_value());
  content::WebContents* frame = shell().frame_contents();
  WaitForSelector(frame, RowSelector(row));
  // The frame has drawn the move: the pinned row sits above the Today divider (the sidebar labels neither section).
  // The rows' rects are read only then, or the press lands where the row was before.
  WaitForSelector(frame,
                  base::StrCat({RowSelector(other), " ~ .clu-today-divider"}));
  const auto center = [&](const std::string& selector) {
    const base::ListValue at =
        content::EvalJs(frame, content::JsReplace(kCenterOf, selector))
            .ExtractList()
            .Clone();
    return gfx::Point(at[0].GetInt(), at[1].GetInt());
  };
  // A real press: the left button held through the moves, as Blink needs for pointer events with buttons = 1
  // (content::SimulateMouseEvent sends no button modifiers and no click count). Each event is processed before the
  // next, as a hand's moves arrive over frames; unprocessed moves coalesce into one.
  content::RenderWidgetHost* widget =
      frame->GetRenderWidgetHostView()->GetRenderWidgetHost();
  const auto send = [&](blink::WebInputEvent::Type type, int modifiers,
                        const gfx::Point& at) {
    blink::WebMouseEvent event(type, modifiers, ui::EventTimeForNow());
    event.button = blink::WebMouseEvent::Button::kLeft;
    event.click_count = 1;
    event.SetPositionInWidget(at.x(), at.y());
    widget->ForwardMouseEvent(event);
    content::RunUntilInputProcessed(widget);
  };
  const gfx::Point start = center(RowSelector(row));
  send(blink::WebInputEvent::Type::kMouseDown,
       blink::WebInputEvent::kLeftButtonDown, start);
  // 10 px starts the drag; the sidebar then opens its Favorites drop zone and the rows below it move down, so the
  // pinned row is aimed at where it is drawn now.
  send(blink::WebInputEvent::Type::kMouseMove,
       blink::WebInputEvent::kLeftButtonDown, start - gfx::Vector2d(0, 10));
  WaitForSelector(frame, "[data-drag-layer]");
  ASSERT_TRUE(content::EvalJs(frame, "new Promise(r => requestAnimationFrame(() => r(true)))")
                  .ExtractBool());
  // The top third of the pinned row inserts before it.
  const gfx::Point to = center(RowSelector(other));
  const gfx::Point end(to.x(), to.y() - 8);
  const gfx::Point from = start - gfx::Vector2d(0, 10);
  for (int step = 1; step <= 8; ++step) {
    const gfx::Point at(from.x() + (end.x() - from.x()) * step / 8,
                        from.y() + (end.y() - from.y()) * step / 8);
    send(blink::WebInputEvent::Type::kMouseMove,
         blink::WebInputEvent::kLeftButtonDown, at);
  }
  send(blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
       end);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return tree().Get(row)->section == Section::kPinned; }));
  EXPECT_EQ(tree().Pinned(space()).front(), row);
  EXPECT_EQ(tree().Get(row)->pinned_url, Url("a.html").spec());
  // The page stayed the same page.
  EXPECT_TRUE(Contents(row));
}

// Pressing a row that is not selected activates it, and in an active window Chromium then focuses the page
// (BrowserView::OnActiveTabChanged calls RestoreFocus), so the frame blurs a few ms into the press. The drag still
// starts and drops.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsDraggingAnUnselectedRowSurvivesThePageTakingFocus) {
  const std::string row = Open("a.html");
  const std::string other = Open("b.html");
  ASSERT_TRUE(window()
                  .MoveRows({other}, DropTarget::Pinned(space(), "", 0), false)
                  .has_value());
  ASSERT_EQ(window().ActiveRowId(), other);
  content::WebContents* frame = shell().frame_contents();
  WaitForSelector(frame,
                  base::StrCat({RowSelector(other), " ~ .clu-today-divider"}));
  WaitForSelector(frame, RowSelector(row));
  const auto center = [&](const std::string& selector) {
    const base::ListValue at =
        content::EvalJs(frame, content::JsReplace(kCenterOf, selector))
            .ExtractList()
            .Clone();
    return gfx::Point(at[0].GetInt(), at[1].GetInt());
  };
  content::RenderWidgetHost* widget =
      frame->GetRenderWidgetHostView()->GetRenderWidgetHost();
  const auto send = [&](blink::WebInputEvent::Type type, int modifiers,
                        const gfx::Point& at) {
    blink::WebMouseEvent event(type, modifiers, ui::EventTimeForNow());
    event.button = blink::WebMouseEvent::Button::kLeft;
    event.click_count = 1;
    event.SetPositionInWidget(at.x(), at.y());
    widget->ForwardMouseEvent(event);
    content::RunUntilInputProcessed(widget);
  };
  frame->Focus();
  const gfx::Point start = center(RowSelector(row));
  send(blink::WebInputEvent::Type::kMouseDown,
       blink::WebInputEvent::kLeftButtonDown, start);
  // The press selected the row at once; the page it shows now takes focus, and the frame sees a window blur.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == row; }));
  // An inactive test window may not blur the frame on its own, so the frame also gets the blur it gets in an active
  // window.
  Contents(row)->Focus();
  ASSERT_TRUE(
      content::ExecJs(frame, "window.dispatchEvent(new Event('blur'))"));
  send(blink::WebInputEvent::Type::kMouseMove,
       blink::WebInputEvent::kLeftButtonDown, start - gfx::Vector2d(0, 10));
  WaitForSelector(frame, "[data-drag-layer]");
  ASSERT_TRUE(content::EvalJs(frame, "new Promise(r => requestAnimationFrame(() => r(true)))")
                  .ExtractBool());
  const gfx::Point to = center(RowSelector(other));
  const gfx::Point end(to.x(), to.y() - 8);
  const gfx::Point from = start - gfx::Vector2d(0, 10);
  for (int step = 1; step <= 8; ++step) {
    const gfx::Point at(from.x() + (end.x() - from.x()) * step / 8,
                        from.y() + (end.y() - from.y()) * step / 8);
    send(blink::WebInputEvent::Type::kMouseMove,
         blink::WebInputEvent::kLeftButtonDown, at);
  }
  send(blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
       end);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return tree().Get(row)->section == Section::kPinned; }));
  EXPECT_EQ(tree().Pinned(space()).front(), row);
}

// A real drag of a Today row into the 5 px gap between two pinned folders drops it there, between them, with
// the drop line drawn in that gap while the pointer is over it.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsDraggingATodayRowBetweenTwoPinnedFolders) {
  const std::string one =
      model()
          .mutable_tree()
          .CreateFolder(space(), std::string(), "One", std::nullopt,
                        model().NowMs())
          .value();
  const std::string two =
      model()
          .mutable_tree()
          .CreateFolder(space(), std::string(), "Two", std::nullopt,
                        model().NowMs())
          .value();
  model().Commit();
  const std::string row = Open("a.html");
  content::WebContents* frame = shell().frame_contents();
  const std::string one_selector =
      base::StrCat({"[data-folder-id=\"", one, "\"]"});
  const std::string two_selector =
      base::StrCat({"[data-folder-id=\"", two, "\"]"});
  WaitForSelector(frame, one_selector);
  WaitForSelector(frame, two_selector);
  WaitForSelector(frame, RowSelector(row));
  content::RenderWidgetHost* widget =
      frame->GetRenderWidgetHostView()->GetRenderWidgetHost();
  const auto send = [&](blink::WebInputEvent::Type type, int modifiers,
                        const gfx::Point& at) {
    blink::WebMouseEvent event(type, modifiers, ui::EventTimeForNow());
    event.button = blink::WebMouseEvent::Button::kLeft;
    event.click_count = 1;
    event.SetPositionInWidget(at.x(), at.y());
    widget->ForwardMouseEvent(event);
    content::RunUntilInputProcessed(widget);
  };
  const base::ListValue at_start =
      content::EvalJs(frame, content::JsReplace(kCenterOf, RowSelector(row)))
          .ExtractList()
          .Clone();
  const gfx::Point start(at_start[0].GetInt(), at_start[1].GetInt());
  send(blink::WebInputEvent::Type::kMouseDown,
       blink::WebInputEvent::kLeftButtonDown, start);
  send(blink::WebInputEvent::Type::kMouseMove,
       blink::WebInputEvent::kLeftButtonDown, start - gfx::Vector2d(0, 10));
  WaitForSelector(frame, "[data-drag-layer]");
  ASSERT_TRUE(content::EvalJs(frame, "new Promise(r => requestAnimationFrame(() => r(true)))")
                  .ExtractBool());
  // The middle of the gap, read after the drag started (the rows may have moved for the drop zones).
  const base::ListValue gap =
      content::EvalJs(frame, content::JsReplace(R"((() => {
        const a = document.querySelector($1).getBoundingClientRect();
        const b = document.querySelector($2).getBoundingClientRect();
        return [Math.round(a.x + a.width / 2), Math.round((a.bottom + b.top) / 2)];
      })())",
                                                one_selector, two_selector))
          .ExtractList()
          .Clone();
  const gfx::Point end(gap[0].GetInt(), gap[1].GetInt());
  const gfx::Point from = start - gfx::Vector2d(0, 10);
  for (int step = 1; step <= 8; ++step) {
    const gfx::Point at(from.x() + (end.x() - from.x()) * step / 8,
                        from.y() + (end.y() - from.y()) * step / 8);
    send(blink::WebInputEvent::Type::kMouseMove,
         blink::WebInputEvent::kLeftButtonDown, at);
  }
  // The drop line sits in the gap.
  EXPECT_EQ(true, content::EvalJs(frame, content::JsReplace(R"(
      new Promise(resolve => {
        const check = () => {
          const line = document.querySelector('[data-drop-line]');
          if (!line) return void setTimeout(check, 20);
          const a = document.querySelector($1).getBoundingClientRect();
          const b = document.querySelector($2).getBoundingClientRect();
          const r = line.getBoundingClientRect();
          const mid = (r.top + r.bottom) / 2;
          resolve(mid >= a.bottom - 1 && mid <= b.top + 1);
        };
        check();
      }))",
                                                          one_selector,
                                                          two_selector)));
  send(blink::WebInputEvent::Type::kMouseUp, blink::WebInputEvent::kNoModifiers,
       end);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return tree().Get(row)->section == Section::kPinned; }));
  EXPECT_EQ(tree().Pinned(space()),
            (std::vector<std::string>{one, row, two}));
}

// 12.5 box 5 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsRowKeysWorkFromAFocusedPage) {
  const std::string startup = window().ActiveRowId();
  const std::string c = Open("c.html");
  const std::string b = Open("b.html");
  const std::string a = Open("a.html");
  // Today is [a, b, c, startup]; the page has focus.
  Contents(a)->Focus();
  // Cmd+1..9 are reserved: a focused page never sees them.
  const input::NativeWebKeyboardEvent key(
      blink::WebInputEvent::Type::kRawKeyDown, blink::WebInputEvent::kMetaKey,
      base::TimeTicks::Now());
  chrome::BrowserCommandController* controller =
      chrome::BrowserCommandController::From(browser());
  EXPECT_TRUE(controller->IsReservedCommandOrKey(IDC_SELECT_TAB_2, key));
  EXPECT_TRUE(controller->IsReservedCommandOrKey(IDC_SELECT_LAST_TAB, key));

  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_SELECT_TAB_2));
  EXPECT_EQ(window().ActiveRowId(), c);
  // Cmd+9 is the 9th row, with no jump to the last: four rows, nothing happens.
  chrome::ExecuteCommand(browser(), IDC_SELECT_LAST_TAB);
  EXPECT_EQ(window().ActiveRowId(), c);
  // Cmd+Option+Down and Up step through the same order without wrapping.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_FOCUS_NEXT_PANE));
  EXPECT_EQ(window().ActiveRowId(), startup);
  chrome::ExecuteCommand(browser(), IDC_FOCUS_NEXT_PANE);
  EXPECT_EQ(window().ActiveRowId(), startup);
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_SELECT_TAB_0));
  EXPECT_EQ(window().ActiveRowId(), a);
  chrome::ExecuteCommand(browser(), IDC_FOCUS_PREVIOUS_PANE);
  EXPECT_EQ(window().ActiveRowId(), a);
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_FOCUS_NEXT_PANE));
  EXPECT_EQ(window().ActiveRowId(), b);

  // Cmd+D pins and unpins; Cmd+Shift+D duplicates with history; Cmd+Shift+M mutes. Their main menu items carry
  // Clu's IDC_CLU_* ids.
  const int pin = FindCommand("tabs.togglePin")->idc;
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), pin));
  EXPECT_EQ(tree().Get(b)->section, Section::kPinned);
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), pin));
  EXPECT_EQ(tree().Get(b)->section, Section::kToday);
  HandleBrowserCommand(browser(), FindCommand("tabs.toggleMute")->idc);
  EXPECT_TRUE(Contents(b)->IsAudioMuted());
  ASSERT_TRUE(content::NavigateToURL(Contents(b), Url("a.html")));
  HandleBrowserCommand(browser(), FindCommand("tabs.duplicate")->idc);
  const std::string copy = window().ActiveRowId();
  ASSERT_NE(copy, b);
  ASSERT_TRUE(content::WaitForLoadStop(Contents(copy)));
  EXPECT_TRUE(Contents(copy)->GetController().CanGoBack());
  EXPECT_TRUE(Contents(copy)->IsAudioMuted());
  // A Cmd+click on Reload leaves the page on screen: the copy is a row right below it.
  const std::optional<std::string> behind =
      window().DuplicateRow(copy, /*select=*/false);
  ASSERT_TRUE(behind);
  EXPECT_EQ(window().ActiveRowId(), copy);
  EXPECT_EQ(tree().Get(*behind)->position, tree().Get(copy)->position + 1);
  ASSERT_TRUE(window().ActivateRow(*behind));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(*behind)));
  EXPECT_TRUE(Contents(*behind)->GetController().CanGoBack());
}

// Memory Saver's discard swaps a background page's WebContents (in place only where kWebContentsDiscard is on): the
// new page keeps the row's mute.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsADiscardedRowStaysMuted) {
  const std::string muted = Open("a.html");
  HandleBrowserCommand(browser(), FindCommand("tabs.toggleMute")->idc);
  ASSERT_TRUE(tree().Get(muted)->muted);
  Open("b.html");
  content::WebContents* before = Contents(muted);
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  before)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::URGENT));
  ASSERT_TRUE(Contents(muted));
  EXPECT_TRUE(Contents(muted)->IsAudioMuted());
}

// 12.5 box 6 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsNoPageLeaksAfterTenOpenAndCloseCycles) {
  ASSERT_TRUE(content::WaitForLoadStop(strip().GetActiveWebContents()));
  const size_t baseline = content::GetAllWebContents().size();
  for (int i = 0; i < 10; ++i) {
    const std::string id = Open("a.html");
    content::WebContentsDestroyedWatcher destroyed(Contents(id));
    window().CloseRowCommand(id);
    destroyed.Wait();
    ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(id); }));
  }
  EXPECT_EQ(content::GetAllWebContents().size(), baseline);
  EXPECT_EQ(Archive().rows.size(), 10u);
}

// "−" on a loaded pinned row unloads it, and the published row says so at once, so the sidebar turns its
// "−" into "×" (rowModel.ts); the row stays, nothing is selected.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsUnloadingAPinnedRowPublishesItUnloaded) {
  const std::string id = Open("a.html");
  ASSERT_TRUE(window().TogglePin(id).has_value());
  ASSERT_EQ(tree().Get(id)->section, Section::kPinned);
  auto lifecycle = [&]() -> std::string {
    window().Flush();
    const base::DictValue state = window().CurrentState();
    const base::DictValue* tab = state.FindDict("tabs")->FindDict(id);
    const std::string* value = tab ? tab->FindString("lifecycle") : nullptr;
    return value ? *value : std::string();
  };
  ASSERT_EQ(lifecycle(), "live");
  content::WebContentsDestroyedWatcher destroyed(Contents(id));
  window().CloseRowCommand(id);
  destroyed.Wait();
  ASSERT_TRUE(base::test::RunUntil([&] { return lifecycle() == "unloaded"; }));
  EXPECT_TRUE(tree().Get(id));
  EXPECT_FALSE(window().FindTab(id));
  EXPECT_EQ(window().ActiveRowId(), std::string());
}

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsAPrivateWindowKeepsNoRows) {
  const size_t rows = tree().size();
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  CluWindowState* state = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->model());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(incognito, Url("a.html")));
  base::expected<std::string, std::string> id =
      state->CreateRow(Url("b.html"), std::nullopt, true);
  ASSERT_TRUE(id.has_value());
  EXPECT_TRUE(state->FindTab(id.value()));
  // The private tabs reached no row of the profile's model, and no archive.
  EXPECT_EQ(tree().size(), rows);
  state->CloseRowCommand(id.value());
  EXPECT_TRUE(Archive().rows.empty());
}

// Row stepping in a private window: its rows are its pages, so next and previous row step through them
// (Cmd+Option+Down, Ctrl+PageDown and the rest reach Clu as IDC_SELECT_NEXT_TAB and friends, which Clu claims).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsAPrivateWindowStepsRows) {
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  CluWindowState* state = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(state);
  const std::string a =
      state->CreateRow(Url("a.html"), std::nullopt, true).value();
  const std::string b =
      state->CreateRow(Url("b.html"), std::nullopt, true).value();
  ASSERT_EQ(state->ActiveRowId(), b);
  ASSERT_TRUE(chrome::ExecuteCommand(incognito, IDC_SELECT_PREVIOUS_TAB));
  EXPECT_EQ(state->ActiveRowId(), a);
  ASSERT_TRUE(chrome::ExecuteCommand(incognito, IDC_SELECT_NEXT_TAB));
  EXPECT_EQ(state->ActiveRowId(), b);
  EXPECT_TRUE(state->RunCommand("tabs.prev"));
  EXPECT_EQ(state->ActiveRowId(), a);
}

// Copy URL as Markdown links a renamed row by its own name; a private window's copy is marked off the record (no
// Universal Clipboard, no clipboard history), a normal window's is not.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCopyUrlUsesTheRowNameAndKeepsPrivateCopiesLocal) {
  ui::Clipboard::DestroyClipboardForCurrentThread();
  auto owned = std::make_unique<PrivacyRecordingClipboard>();
  PrivacyRecordingClipboard* clipboard = owned.get();
  ui::Clipboard::SetClipboardForCurrentThread(std::move(owned));

  const std::string row = Open("a.html");
  model().mutable_tree().Mutable(row)->title_override = "Q3 Board Deck";
  ASSERT_TRUE(window().RunCommand("edit.copyUrlMarkdown"));
  EXPECT_EQ(base::UTF16ToUTF8(ui::clipboard_test_util::ReadText(
                clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr)),
            base::StrCat({"[Q3 Board Deck](", Url("a.html").spec(), ")"}));
  EXPECT_EQ(clipboard->last_privacy_types, 0u);

  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  CluWindowState* state = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(state);
  const std::string secret =
      state->CreateRow(Url("b.html"), std::nullopt, true).value();
  ASSERT_TRUE(content::WaitForLoadStop(state->FindTab(secret)->GetContents()));
  ASSERT_TRUE(state->RunCommand("edit.copyUrl"));
  EXPECT_TRUE(clipboard->last_privacy_types &
              ui::Clipboard::PrivacyTypes::kNoCloudClipboard);
  EXPECT_TRUE(clipboard->last_privacy_types &
              ui::Clipboard::PrivacyTypes::kNoLocalClipboardHistory);
}

// A private window keeps no rows: Cmd+D bookmarks the page as usual (the Pin Tab item stays disabled) and
// Duplicate is Chromium's own.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsAPrivateWindowBookmarksAndDuplicates) {
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  CluWindowState* state = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(state);
  const std::string row =
      state->CreateRow(Url("a.html"), std::nullopt, true).value();
  ASSERT_TRUE(content::WaitForLoadStop(state->FindTab(row)->GetContents()));
  bookmarks::BookmarkModel* bookmarks =
      BookmarkModelFactory::GetForBrowserContext(profile_);
  bookmarks::test::WaitForBookmarkModelToLoad(bookmarks);

  EXPECT_FALSE(state->CanRunCommand("tabs.togglePin"));
  EXPECT_TRUE(CluShell::From(incognito)->AcceleratorPressed(
      ui::Accelerator(ui::VKEY_D, ui::EF_COMMAND_DOWN)));
  EXPECT_TRUE(bookmarks->IsBookmarked(Url("a.html")));

  const int pages = incognito->GetTabStripModel()->count();
  EXPECT_TRUE(state->RunCommand("tabs.duplicate"));
  EXPECT_EQ(incognito->GetTabStripModel()->count(), pages + 1);
  // A Cmd+click on Reload names the tab on screen.
  CluTabsHandler handler(state->GetWeakPtr());
  CallFuture copied;
  handler.Duplicate(
      mojom::TabsDuplicateInput::New(state->ActiveRowId(), std::nullopt),
      copied.GetCallback());
  EXPECT_TRUE(IsOk(copied.Get()));
  EXPECT_EQ(incognito->GetTabStripModel()->count(), pages + 2);
}

// A private window's rows move within its one list, take a name, and
// have a row menu (Copy Link, Rename, Duplicate, Mute, Close); pinning stays off, so private
// windows stay flat.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsAPrivateWindowMovesRenamesAndHasARowMenu) {
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  CluWindowState* state = CluWindowState::GetOrCreate(incognito);
  ASSERT_TRUE(state);
  const std::string a =
      state->CreateRow(Url("a.html"), std::nullopt, true).value();
  const std::string b =
      state->CreateRow(Url("b.html"), std::nullopt, true).value();
  const std::string c =
      state->CreateRow(Url("c.html"), std::nullopt, true).value();
  ASSERT_TRUE(content::WaitForLoadStop(state->FindTab(c)->GetContents()));
  // The window opened on a page of its own; only the three rows made here are under test.
  TabStripModel* private_pages = incognito->GetTabStripModel();
  for (int i = private_pages->count() - 1; i >= 0; --i) {
    content::WebContents* page = private_pages->GetWebContentsAt(i);
    if (page != state->FindTab(a)->GetContents() &&
        page != state->FindTab(b)->GetContents() &&
        page != state->FindTab(c)->GetContents()) {
      private_pages->CloseWebContentsAt(i, TabCloseTypes::CLOSE_NONE);
    }
  }
  ASSERT_EQ(private_pages->count(), 3);
  const auto today = [&] {
    std::vector<std::string> ids;
    const base::DictValue current = state->CurrentState();
    for (const base::Value& id : *current.FindDict("spaces")
                                      ->FindDict(state->space_id())
                                      ->FindList("today")) {
      ids.push_back(id.GetString());
    }
    return ids;
  };
  ASSERT_EQ(today(), (std::vector<std::string>{a, b, c}));

  // Moves: c to the top, then a to the end; indices count the list without the moved row.
  CluTabsHandler tabs(state->GetWeakPtr());
  CallFuture top;
  tabs.Move(mojom::TabsMoveInput::New(c, TodayOf(state->space_id(), 0),
                                      std::nullopt, true, std::nullopt),
            top.GetCallback());
  ASSERT_TRUE(IsOk(top.Get()));
  EXPECT_EQ(today(), (std::vector<std::string>{c, a, b}));
  CallFuture end;
  tabs.Move(mojom::TabsMoveInput::New(a, TodayOf(state->space_id(), 2),
                                      std::nullopt, true, std::nullopt),
            end.GetCallback());
  ASSERT_TRUE(IsOk(end.Get()));
  EXPECT_EQ(today(), (std::vector<std::string>{c, b, a}));
  // Pinning stays off: Pinned and Favorites refuse, and junk indices too.
  std::vector<mojom::DropTargetPtr> refused_targets;
  refused_targets.push_back(PinnedOf(state->space_id(), std::nullopt, 0));
  refused_targets.push_back(Favorite(0));
  refused_targets.push_back(TodayOf(state->space_id(), 7));
  for (mojom::DropTargetPtr& target : refused_targets) {
    CallFuture refused;
    tabs.Move(mojom::TabsMoveInput::New(b, std::move(target), std::nullopt,
                                        true, std::nullopt),
              refused.GetCallback());
    EXPECT_FALSE(IsOk(refused.Get()));
  }
  EXPECT_EQ(today(), (std::vector<std::string>{c, b, a}));
  EXPECT_FALSE(state->CanRunCommand("tabs.togglePin"));

  // Rename: the row shows the name, cleaned and capped as a row's; an empty name shows the page title again.
  CallFuture renamed;
  tabs.Rename(mojom::TabsRenameInput::New(b, "  Secret plan  "),
              renamed.GetCallback());
  ASSERT_TRUE(IsOk(renamed.Get()));
  EXPECT_EQ(*state->CurrentState()
                 .FindDict("tabs")
                 ->FindDict(b)
                 ->FindString("titleOverride"),
            "Secret plan");
  CallFuture cleared;
  tabs.Rename(mojom::TabsRenameInput::New(b, ""), cleared.GetCallback());
  ASSERT_TRUE(IsOk(cleared.Get()));
  EXPECT_TRUE(state->CurrentState()
                  .FindDict("tabs")
                  ->FindDict(b)
                  ->Find("titleOverride")
                  ->is_none());

  // The row menu: its five items, nothing that pins, moves to a space or archives; each runs.
  CluTabMenu& menu = state->tab_menu();
  CluTabMenu::Request request;
  request.menu = "row";
  request.node_id = c;
  const std::vector<MenuItem> items = menu.Build(request, false);
  const std::vector<std::string> leaves = EnabledLeaves(items);
  EXPECT_EQ(leaves, (std::vector<std::string>{kMenuCopyLink, kMenuRename,
                                              kMenuDuplicate, kMenuMute,
                                              kMenuClose}));
  EXPECT_FALSE(menu.Run(request, kMenuPin, std::string()).has_value());
  EXPECT_EQ(menu.Run(request, kMenuRename, std::string()), c);
  menu.Run(request, kMenuCopyLink, std::string());
  EXPECT_EQ(ui::clipboard_test_util::ReadText(
                ui::Clipboard::GetForCurrentThread(),
                ui::ClipboardBuffer::kCopyPaste, nullptr),
            base::UTF8ToUTF16(Url("c.html").spec()));
  menu.Run(request, kMenuMute, std::string());
  EXPECT_TRUE(state->FindTab(c)->GetContents()->IsAudioMuted());
  const int pages = incognito->GetTabStripModel()->count();
  menu.Run(request, kMenuDuplicate, std::string());
  EXPECT_EQ(incognito->GetTabStripModel()->count(), pages + 1);
  menu.Run(request, kMenuClose, std::string());
  ASSERT_TRUE(base::test::RunUntil([&] { return !state->FindTab(c); }));
}

// The + and "..." menus and the folder copies: + lists New
// Space, New Folder, the dimmed New Canvas and New Site Tweak, New Split and New Tab; Copy All Links copies the folder's
// tabs and is off while it has none;
// "..." holds the two controls the narrow top row folds away, and they run.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsPlusFolderAndMoreMenusRun) {
  CluTabMenu& menu = window().tab_menu();
  auto labels = [](const std::vector<MenuItem>& items) {
    std::vector<std::string> out;
    for (const MenuItem& item : items) {
      out.push_back(item.separator ? "-" : item.label);
    }
    return out;
  };
  CluTabMenu::Request plus;
  plus.menu = "new";
  EXPECT_EQ(labels(menu.Build(plus, false)),
            (std::vector<std::string>{"New Space", "New Folder", "-",
                                      "New Canvas", "New Site Tweak", "-",
                                      "New Split", "New Tab"}));
  // The dimmed New Canvas and New Site Tweak never run.
  auto dimmed = [&] {
    const std::vector<std::string> leaves =
        EnabledLeaves(menu.Build(plus, false));
    return !std::ranges::contains(leaves, std::string(kMenuNewCanvas)) &&
           !std::ranges::contains(leaves, std::string(kMenuNewSiteTweak));
  };
  EXPECT_TRUE(dimmed());
  const std::optional<std::string> folder =
      menu.Run(plus, kMenuNewFolder, std::string());
  ASSERT_TRUE(folder);
  CluTabMenu::Request on_folder;
  on_folder.menu = "row";
  on_folder.node_id = *folder;
  EXPECT_FALSE(std::ranges::contains(EnabledLeaves(menu.Build(on_folder, false)),
                                     std::string(kMenuFolderCopyLinks)));
  const std::string a = Open("a.html");
  // A web page on screen, where Site tweaks could open, leaves both dimmed, and a pick of either does nothing.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return window().CanRunCommand(kMenuNewSiteTweak); }));
  EXPECT_TRUE(dimmed());
  EXPECT_FALSE(menu.Run(plus, kMenuNewSiteTweak, std::string()));
  EXPECT_FALSE(menu.Run(plus, kMenuNewCanvas, std::string()));
  ASSERT_TRUE(window()
                  .MoveRows({a}, DropTarget::Pinned(space(), *folder, 0), false)
                  .has_value());
  menu.Run(on_folder, kMenuFolderCopyLinks, std::string());
  EXPECT_EQ(ui::clipboard_test_util::ReadText(
                ui::Clipboard::GetForCurrentThread(),
                ui::ClipboardBuffer::kCopyPaste, nullptr),
            base::UTF8ToUTF16(Url("a.html").spec()));

  CluTabMenu::Request more;
  more.menu = "more";
  EXPECT_EQ(labels(menu.Build(more, false)),
            (std::vector<std::string>{"Reload", "Toggle Sidebar"}));
  ASSERT_FALSE(shell().chrome_state().sidebar_hidden);
  menu.Run(more, kMenuToggleSidebar, std::string());
  EXPECT_TRUE(shell().chrome_state().sidebar_hidden);
  // Nothing outside the menu runs through it.
  menu.Run(more, "tabs.close", std::string());
  EXPECT_TRUE(tree().Get(a));
}

// The + menu hands the keyboard back to the page as it closes; New Folder's rename field then needs it, or the name
// typed goes to the page.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsNewFolderFromThePlusMenuTakesTheKeyboard) {
  Open("a.html");
  window().FocusActivePage();
  std::optional<std::string> rename;
  window().OpenMenu("new", std::nullopt, {}, gfx::Rect(10, 500, 20, 20),
                    base::BindLambdaForTesting(
                        [&](std::optional<std::string> id) { rename = id; }));
  std::string menu;
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "menu-popover") {
        menu = *s.GetDict().FindString("instanceId");
      }
    }
    return !menu.empty();
  }));
  ASSERT_TRUE(window().RespondOverlay(menu, base::Value(kMenuNewFolder)));
  ASSERT_TRUE(base::test::RunUntil([&] { return rename.has_value(); }));
  EXPECT_TRUE(shell().frame_view()->HasFocus());
}

// Cmd+Shift+M with nothing to mute (the empty state) is consumed: let go, Chromium's key lookup opens the avatar menu.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsMuteWithNothingToMuteKeepsItsChord) {
  while (!window().ActiveRowId().empty()) {
    const std::string active = window().ActiveRowId();
    ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
    ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(active); }));
  }
  EXPECT_FALSE(window().CanRunCommand("tabs.toggleMute"));
  EXPECT_TRUE(shell().AcceleratorPressed(
      ui::Accelerator(ui::VKEY_M, ui::EF_COMMAND_DOWN | ui::EF_SHIFT_DOWN)));
}

// 12.6 box 1 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsAutoArchiveAtThirteenHoursOnTheTestClock) {
  clock_.SetNow(base::Time::Now());
  model().SetClockForTesting(&clock_);
  base::SimpleTestClock& clock = clock_;
  const std::string idle = Open("a.html");
  const std::string audible = Open("audio.html");
  EXPECT_EQ("running", content::EvalJs(Contents(audible), "startTone()"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return Contents(audible)->IsCurrentlyAudible(); }));
  const std::string active = Open("b.html");
  content::WebContents* idle_page = Contents(idle);
  content::WebContentsDestroyedWatcher idle_gone(idle_page);

  clock.Advance(base::Hours(11));
  EXPECT_TRUE(model().Sweep(false).empty());
  clock.Advance(base::Hours(2));
  const std::vector<std::string> archived = model().Sweep(false);
  // The startup row and the idle row go; the active and the audible rows stay.
  EXPECT_TRUE(std::ranges::contains(archived, idle));
  EXPECT_FALSE(std::ranges::contains(archived, active));
  EXPECT_FALSE(std::ranges::contains(archived, audible));
  idle_gone.Wait();
  EXPECT_FALSE(tree().Get(idle));
  EXPECT_EQ(window().ActiveRowId(), active);
  for (const ArchiveRow& row : Archive().rows) {
    EXPECT_EQ(row.reason, ArchiveReason::kAuto);
  }
  // Cmd+Shift+T never brings back an auto-archived tab.
  chrome::ExecuteCommand(browser(), IDC_RESTORE_TAB);
  FlushStore();
  EXPECT_FALSE(tree().Get(idle));
}

// Every new tab lands at the top of Today, under New Tab: a link opened from the last
// Today row, and then one opened from that new tab, each go to the top, never under their opener.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsALinkTabGoesToTheTopOfToday) {
  const std::string a = Open("a.html");
  Open("b.html");
  Open("c.html");
  ASSERT_TRUE(window().ActivateRow(a));
  ASSERT_NE(tree().Today(space()).front(), a);
  const std::vector<std::string> before = tree().Today(space());
  content::WebContents* from = Contents(a);
  ASSERT_TRUE(from);
  for (const char* page : {"a.html?one", "b.html?two"}) {
    const GURL url = Url(page);
    content::TestNavigationObserver opened(url);
    opened.StartWatchingNewWebContents();
    ASSERT_TRUE(content::ExecJs(
        from, content::JsReplace("window.open($1, '_blank')", url)));
    opened.Wait();
    ASSERT_TRUE(base::test::RunUntil([&] {
      const std::vector<std::string>& today = tree().Today(space());
      const TabNode* top = today.empty() ? nullptr : tree().Get(today.front());
      return top && top->url == url.spec();
    }));
    from = Contents(tree().Today(space()).front());
    ASSERT_TRUE(from);
  }
  // The rows that were there keep their order under the two new ones (the window's own first tab is the last).
  const std::vector<std::string>& after = tree().Today(space());
  ASSERT_EQ(after.size(), before.size() + 2);
  EXPECT_EQ(std::vector<std::string>(after.begin() + 2, after.end()), before);
}

// 12.6 box 2 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsReopenClosedRestoresHistoryAndClearBatches) {
  const std::string row = Open("a.html");
  ASSERT_TRUE(content::NavigateToURL(Contents(row), Url("b.html")));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));
  ASSERT_TRUE(base::test::RunUntil([&] { return !tree().Get(row); }));
  // Cmd+Shift+T: back at the top of Today with its history.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_RESTORE_TAB));
  ASSERT_TRUE(base::test::RunUntil([&] {
    tabs::TabInterface* active = window().ActiveTab();
    return active && active->GetContents()->GetVisibleURL() == Url("b.html");
  }));
  const std::string back = window().ActiveRowId();
  EXPECT_EQ(tree().Today(space()).front(), back);
  ASSERT_TRUE(content::WaitForLoadStop(Contents(back)));
  EXPECT_TRUE(Contents(back)->GetController().CanGoBack());

  // Clear takes the Today rows off the list with an Undo toast; Undo puts the same pages back.
  Open("b.html");
  Open("c.html");
  const std::vector<std::string> cleared = tree().Today(space());
  std::vector<content::WebContents*> pages;
  std::vector<std::string> urls;
  for (const std::string& id : cleared) {
    pages.push_back(Contents(id));
    urls.push_back(tree().Get(id)->url);
  }
  EXPECT_EQ(window().ClearToday(std::nullopt),
            static_cast<int>(cleared.size()));
  {
    const base::DictValue state = window().CurrentState();
    EXPECT_TRUE(state.FindDict("spaces")
                    ->FindDict(space())
                    ->FindList("today")
                    ->empty());
    const base::ListValue* toasts = state.FindDict("windows")
                                        ->FindDict(window().window_id())
                                        ->FindList("toasts");
    ASSERT_EQ(toasts->size(), 1u);
    EXPECT_EQ(*(*toasts)[0].GetDict().FindStringByDottedPath("action.commandId"),
              "archive.undoClear");
  }
  EXPECT_TRUE(shell().IsPassiveVisible(0));
  ASSERT_TRUE(window().RunCommand("archive.undoClear"));
  EXPECT_EQ(tree().Today(space()), cleared);
  for (size_t i = 0; i < cleared.size(); ++i) {
    if (pages[i]) {
      EXPECT_EQ(model().FindContents(cleared[i]), pages[i]);
    }
  }

  // Once the toast ends the batch archives; Cmd+Shift+T brings all of it back in order.
  window().ClearToday(std::nullopt);
  model().CommitClear();
  EXPECT_TRUE(tree().Today(space()).empty());
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_RESTORE_TAB));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return tree().Today(space()).size() == cleared.size(); }));
  for (size_t i = 0; i < cleared.size(); ++i) {
    EXPECT_EQ(tree().Get(tree().Today(space())[i])->url, urls[i]) << i;
  }
}

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsTheArchivePanelRestoresAndSearchesLiterally) {
  const std::string percent = Open("a.html");
  model().mutable_tree().Mutable(percent)->title_override = "50% off";
  model().Commit();
  const std::string plain = Open("b.html");
  model().ArchiveRows({percent, plain}, ArchiveReason::kClose);

  CluArchiveHandler archive(window().GetWeakPtr());
  CallFuture opened;
  archive.Open(opened.GetCallback());
  ASSERT_TRUE(IsOk(opened.Get()));
  EXPECT_TRUE(window().archive_panel());
  CallFuture listed;
  archive.List(mojom::ArchiveListInput::New(model().profile_id(), "50%",
                                            std::nullopt, std::nullopt),
               listed.GetCallback());
  mojom::CallResultPtr result = listed.Take();
  ASSERT_TRUE(IsOk(result));
  const std::optional<base::DictValue> page =
      base::JSONReader::ReadDict(result->get_value_json(), base::JSON_PARSE_RFC);
  const base::ListValue* rows = page->FindList("rows");
  ASSERT_EQ(rows->size(), 1u);
  const std::string archive_id = *(*rows)[0].GetDict().FindString("id");
  EXPECT_EQ(*(*rows)[0].GetDict().FindString("title"), "50% off");

  // Another profile's archive is not this window's to read.
  CallFuture foreign;
  archive.List(mojom::ArchiveListInput::New(
                   "00000000-0000-4000-8000-000000000001", std::nullopt,
                   std::nullopt, std::nullopt),
               foreign.GetCallback());
  EXPECT_EQ(foreign.Get()->get_value_json(), R"({"nextCursor":null,"rows":[]})");

  // Restore: the top of Today in its space, shown, and the archive row is gone.
  CallFuture restored;
  archive.Restore(mojom::ArchiveRestoreInput::New(archive_id),
                  restored.GetCallback());
  ASSERT_TRUE(IsOk(restored.Get()));
  EXPECT_EQ(window().ActiveRowId(), tree().Today(space()).front());
  ASSERT_TRUE(content::WaitForLoadStop(Contents(window().ActiveRowId())));
  EXPECT_EQ(Contents(window().ActiveRowId())->GetLastCommittedURL(),
            Url("a.html"));
  FlushStore();
  EXPECT_EQ(Archive().rows.size(), 1u);

  CallFuture missing;
  archive.Restore(mojom::ArchiveRestoreInput::New(archive_id),
                  missing.GetCallback());
  EXPECT_EQ(Code(missing.Get()), mojom::ErrorCode::kNotFound);
}

// 12.6 box 3 ---------------------------------------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsCtrlTabTapAndHoldFromAFocusedPage) {
  const std::string first = Open("a.html");
  const std::string second = Open("b.html");
  const std::string third = Open("c.html");
  Contents(third)->Focus();
  // As the app's key tap hands it to the window while the switcher runs.
  const auto release_control = [&] {
    window().OnSwitcherKeyForTesting(ui::KeyEvent(
        ui::EventType::kKeyReleased, ui::VKEY_CONTROL, ui::EF_NONE));
  };
  // A tap: Ctrl+Tab then the Control key up within 180 ms switches to the last tab, with no overlay.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CYCLE_TO_NEXT_TAB));
  release_control();
  EXPECT_EQ(window().ActiveRowId(), second);
  EXPECT_FALSE(shell().IsPassiveVisible(1));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CYCLE_TO_NEXT_TAB));
  release_control();
  EXPECT_EQ(window().ActiveRowId(), third);

  // A hold: the switcher shows after 180 ms; Tab again steps; the release commits the third most recent.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CYCLE_TO_NEXT_TAB));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return shell().IsPassiveVisible(1); }));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_CYCLE_TO_NEXT_TAB));
  release_control();
  EXPECT_EQ(window().ActiveRowId(), first);
  EXPECT_FALSE(shell().IsPassiveVisible(1));
  // The switcher never took focus from the page.
  EXPECT_TRUE(Contents(first)->GetRenderWidgetHostView()->HasFocus() ||
              !browser()->IsActive());
}

// Tabs > Next Recent Tab, or the palette row, switches at once: no Control key is held, so no key-up would ever end
// a switcher session.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsNextRecentTabFromTheMenuSwitchesAtOnce) {
  const std::string first = Open("a.html");
  const std::string second = Open("b.html");
  HandleBrowserCommand(browser(), FindCommand("archive.mruNext")->idc);
  EXPECT_FALSE(window().switcher().active());
  EXPECT_EQ(window().ActiveRowId(), first);
  EXPECT_TRUE(window().RunCommand("archive.mruNext"));
  EXPECT_FALSE(window().switcher().active());
  EXPECT_EQ(window().ActiveRowId(), second);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(shell().IsPassiveVisible(1));
}

// The hover card is a passive surface hung from the pointer, which the anchor carries.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsTheHoverCardHangsFromThePointer) {
  const std::string row = Open("a.html");
  window().Hover(row, gfx::Rect(60, 135, 0, 0));
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  const base::DictValue state = window().CurrentState();
  const base::ListValue* surfaces =
      state.FindDict("windows")
          ->FindDict(window().window_id())
          ->FindListByDottedPath("overlay.surfaces");
  ASSERT_EQ(surfaces->size(), 1u);
  const base::DictValue& card = (*surfaces)[0].GetDict();
  EXPECT_EQ(*card.FindString("surface"), "tab-hover");
  EXPECT_EQ(*card.FindString("layer"), "passive");
  EXPECT_EQ(card.FindDoubleByDottedPath("rect.x").value_or(0), 60 + 11 - 8);
  EXPECT_EQ(card.FindDoubleByDottedPath("rect.y").value_or(0), 135 + 12 - 8);
  window().Hover(std::nullopt, std::nullopt);
  EXPECT_FALSE(shell().IsPassiveVisible(2));
}

// The pointer leaving a row fades the title pill out over kHoverCardOut: the card
// stays marked closing for the overlay's fade, then goes, once. A new hover during the fade keeps the card up; Rio's
// own reasons to hide it (here a second leave) end the fade at once.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsTheHoverCardFadesOutOnce) {
  const std::string row = Open("a.html");
  base::DictValue state;
  auto card = [&]() -> const base::DictValue* {
    state = window().CurrentState();
    const base::ListValue* surfaces =
        state.FindDict("windows")
            ->FindDict(window().window_id())
            ->FindListByDottedPath("overlay.surfaces");
    return surfaces && surfaces->size() == 1u ? &(*surfaces)[0].GetDict()
                                              : nullptr;
  };
  window().Hover(row, gfx::Rect(60, 135, 0, 0));
  ASSERT_TRUE(shell().IsPassiveVisible(2));
  ASSERT_TRUE(card());
  EXPECT_FALSE(card()->FindBoolByDottedPath("props.closing").value_or(false));

  const base::TimeTicks left = base::TimeTicks::Now();
  window().Hover(std::nullopt, std::nullopt, /*fade=*/true);
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  ASSERT_TRUE(card());
  EXPECT_TRUE(card()->FindBoolByDottedPath("props.closing").value_or(false));
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  EXPECT_GE(base::TimeTicks::Now() - left, CluWindowState::kHoverCardOut);
  EXPECT_FALSE(card());

  // Back on the row mid-fade: the same card shows again, not closing, and nothing hides it after the fade's time.
  window().Hover(row, gfx::Rect(60, 135, 0, 0));
  const std::string id = *card()->FindString("instanceId");
  window().Hover(std::nullopt, std::nullopt, /*fade=*/true);
  window().Hover(row, gfx::Rect(60, 140, 0, 0));
  ASSERT_TRUE(card());
  EXPECT_EQ(*card()->FindString("instanceId"), id);
  EXPECT_FALSE(card()->FindBoolByDottedPath("props.closing").value_or(false));
  const base::TimeTicks back = base::TimeTicks::Now();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return base::TimeTicks::Now() - back > CluWindowState::kHoverCardOut * 3;
  }));
  EXPECT_TRUE(shell().IsPassiveVisible(2));

  // A second leave during the fade ends it at once; the internal hide never fades.
  window().Hover(std::nullopt, std::nullopt, /*fade=*/true);
  window().Hover(std::nullopt, std::nullopt, /*fade=*/true);
  EXPECT_FALSE(shell().IsPassiveVisible(2));
  window().Hover(row, gfx::Rect(60, 135, 0, 0));
  window().Hover(std::nullopt, std::nullopt);
  EXPECT_FALSE(shell().IsPassiveVisible(2));
}

// An open hover card follows the page's title as it changes ("Settings" became "Settings - About Rio"), and
// it closes when another overlay opens.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsTheHoverCardFollowsTheTitleAndYieldsToOverlays) {
  const std::string row = Open("a.html");
  window().Hover(row, gfx::Rect(60, 135, 0, 0));
  ASSERT_TRUE(shell().IsPassiveVisible(2));
  auto card_title = [&]() -> std::string {
    const base::DictValue state = window().CurrentState();
    const base::ListValue* surfaces =
        state.FindDict("windows")
            ->FindDict(window().window_id())
            ->FindListByDottedPath("overlay.surfaces");
    if (!surfaces || surfaces->empty()) {
      return std::string();
    }
    const std::string* title =
        (*surfaces)[0].GetDict().FindStringByDottedPath("props.title");
    return title ? *title : std::string();
  };
  ASSERT_TRUE(content::ExecJs(Contents(row), "document.title = 'Renamed - About'"));
  EXPECT_TRUE(base::test::RunUntil([&] { return card_title() == "Renamed - About"; }));
  // Another overlay opening (here the theme editor) closes the card.
  window().OpenThemePicker(space(), std::nullopt);
  EXPECT_FALSE(shell().IsPassiveVisible(2));
  EXPECT_TRUE(card_title().empty());
}

// Live Folders ▸ RSS or Atom Feed…: a pinned folder named after the feed, holding its entries as pinned rows
// without pages, newest first; a source that names no feed is refused and a page that is no feed leaves the folder
// empty with a toast. The folder is recorded in Local State for the half-hourly refresh.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsALiveFolderFollowsAFeed) {
  CluFoldersHandler folders(window().GetWeakPtr());
  CallFuture refused;
  folders.CreateLive(mojom::FoldersCreateLiveInput::New(
                         space(), mojom::FoldersCreateLiveInputKind::kFeed,
                         "javascript:alert(1)"),
                     refused.GetCallback());
  ASSERT_TRUE(refused.Get()->is_error());
  EXPECT_EQ(Code(refused.Get()), mojom::ErrorCode::kBadPayload);
  auto folder_of = [](const mojom::CallResultPtr& result) {
    return *base::JSONReader::ReadDict(result->get_value_json(),
                                       base::JSON_PARSE_RFC)
                ->FindString("folderId");
  };

  CallFuture made;
  folders.CreateLive(
      mojom::FoldersCreateLiveInput::New(
          space(), mojom::FoldersCreateLiveInputKind::kFeed,
          embedded_test_server()->GetURL("/live/feed.xml").spec()),
      made.GetCallback());
  ASSERT_TRUE(IsOk(made.Get()));
  const std::string folder = folder_of(made.Get());
  EXPECT_NE(std::ranges::find(tree().Pinned(space()), folder),
            tree().Pinned(space()).end());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return tree().Children(folder).size() == 2u; }));
  const TabNode* first = tree().Get(tree().Children(folder)[0]);
  const TabNode* second = tree().Get(tree().Children(folder)[1]);
  EXPECT_EQ(first->title, "Boats are back");
  EXPECT_EQ(first->pinned_url, Url("a.html").spec());
  EXPECT_EQ(second->title, "Fish & chips");
  EXPECT_EQ(tree().Get(folder)->title_override, "Harbor News");
  EXPECT_FALSE(window().FindTab(first->id));
  EXPECT_TRUE(g_browser_process->local_state()
                  ->GetDict(kCluLiveFoldersPref)
                  .FindDict(folder));

  // A page that is no feed: the folder stays empty and the window says why.
  CallFuture empty;
  folders.CreateLive(
      mojom::FoldersCreateLiveInput::New(
          space(), mojom::FoldersCreateLiveInputKind::kFeed,
          embedded_test_server()->GetURL("/live/not-a-feed.html").spec()),
      empty.GetCallback());
  ASSERT_TRUE(IsOk(empty.Get()));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::DictValue state = window().CurrentState();
    const base::ListValue* toasts =
        state.FindDict("windows")->FindDict(window().window_id())->FindList("toasts");
    return toasts && !toasts->empty() &&
           *toasts->back().GetDict().FindString("text") ==
               "Couldn't read this feed";
  }));
  EXPECT_TRUE(tree().Children(folder_of(empty.Get())).empty());

  // A deleted live folder leaves Local State at the next refresh.
  CallFuture deleted;
  folders.Delete(mojom::FoldersDeleteInput::New(folder), deleted.GetCallback());
  ASSERT_TRUE(IsOk(deleted.Get()));
  CluLiveFolders::Get().RefreshAll();
  EXPECT_FALSE(g_browser_process->local_state()
                   ->GetDict(kCluLiveFoldersPref)
                   .FindDict(folder));
}

// A title that changes while the card shows is the card's title at once ("Settings" became "Settings - About Rio" and the
// card kept "Settings").
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsTheHoverCardFollowsTheTitle) {
  const std::string row = Open("a.html");
  window().Hover(row, gfx::Rect(60, 135, 0, 0));
  auto card_title = [&] {
    const base::DictValue state = window().CurrentState();
    const base::ListValue* surfaces =
        state.FindDict("windows")
            ->FindDict(window().window_id())
            ->FindListByDottedPath("overlay.surfaces");
    const std::string* title =
        surfaces && surfaces->size() == 1u
            ? (*surfaces)[0].GetDict().FindStringByDottedPath("props.title")
            : nullptr;
    return title ? *title : std::string();
  };
  ASSERT_FALSE(card_title().empty());
  ASSERT_TRUE(content::ExecJs(Contents(row), "document.title = 'A renamed page'"));
  EXPECT_TRUE(base::test::RunUntil([&] { return card_title() == "A renamed page"; }))
      << card_title();
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  window().Hover(std::nullopt, std::nullopt);
}

// A pinned Rio page shows and copies as its rio:// URL everywhere, and sits on its pinned page: no offPinned, the hover
// card reads rio://history, Copy Link pastes into the command bar as rio://history/, and Change Pinned URL takes a
// typed rio:// URL.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsAPinnedRioPageKeepsItsAlias) {
  base::expected<std::string, std::string> made = window().CreateRow(
      GURL("rio://history/"), std::nullopt, /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  ASSERT_TRUE(window().TogglePin(row).has_value());
  ASSERT_EQ(tree().Get(row)->pinned_url, "chrome://history/");
  auto tab_state = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  EXPECT_EQ(*tab_state().FindString("url"), "rio://history/");
  EXPECT_EQ(tab_state().FindBool("offPinned"), false);

  window().Hover(row, gfx::Rect(8, 120, 240, 30));
  const base::DictValue state = window().CurrentState();
  const base::DictValue& card = (*state.FindDict("windows")
                                      ->FindDict(window().window_id())
                                      ->FindListByDottedPath(
                                          "overlay.surfaces"))[0]
                                    .GetDict();
  EXPECT_EQ(*card.FindStringByDottedPath("props.location"), "rio://history");
  window().Hover(std::nullopt, std::nullopt);

  CluTabMenu& menu = window().tab_menu();
  CluTabMenu::Request request;
  request.menu = "row";
  request.node_id = row;
  menu.Run(request, kMenuCopyLink, std::string());
  EXPECT_EQ(ui::clipboard_test_util::ReadText(
                ui::Clipboard::GetForCurrentThread(),
                ui::ClipboardBuffer::kCopyPaste, nullptr),
            u"rio://history/");
  menu.Run(request, kMenuPinnedUrlEnter, std::string());
  EXPECT_EQ(*window()
                 .CurrentState()
                 .FindDict("windows")
                 ->FindDict(window().window_id())
                 ->FindListByDottedPath("overlay.surfaces")
                 ->front()
                 .GetDict()
                 .FindStringByDottedPath("props.url"),
            "rio://history/");

  CluTabsHandler tabs(window().GetWeakPtr());
  CallFuture set;
  tabs.SetPinnedUrl(mojom::TabsSetPinnedUrlInput::New(row, "rio://settings"),
                    set.GetCallback());
  ASSERT_TRUE(set.Get()->is_value_json());
  EXPECT_EQ(tree().Get(row)->pinned_url, "chrome://settings/");
}

// Relaunch restores the tree, and only the active tab loads ---------------------------------------

class CluTabsRelaunchBrowserTest : public CluTabsBrowserTest {
 protected:
  CluTabsRelaunchBrowserTest() {
    // No startup tab: the window shows what Clu restores.
    set_open_about_blank_on_browser_launch(false);
  }

  // A PRE_ test and its main test run in two processes, and the test server's port changes between them, so the
  // saved rows point at files, which stay where they are.
  GURL Url(const std::string& page) override {
    return net::FilePathToFileURL(
        base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
            .AppendASCII("clu/test/data/tabs")
            .AppendASCII(page));
  }
};

// General ▸ When Rio opens: both switches, over a relaunch.
IN_PROC_BROWSER_TEST_F(CluTabsRelaunchBrowserTest,
                       PRE_CluTabsRelaunchWithoutRestoreStartsOnANewTab) {
  Open("a.html");
  CreateBrowser(browser()->GetProfile());
  EXPECT_FALSE(window().command_session());
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  EXPECT_EQ(prefs->GetInteger(prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueLast);
  CluAppSettings::Get()->SetGlobal(kRestoreWindowsKey, base::Value(false));
  EXPECT_EQ(prefs->GetInteger(prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueNewTab);
  CluAppSettings::Get()->SetGlobal(kStartOnNewTabKey, base::Value(true));
}

IN_PROC_BROWSER_TEST_F(CluTabsRelaunchBrowserTest,
                       CluTabsRelaunchWithoutRestoreStartsOnANewTab) {
  EXPECT_FALSE(browser()->CreatedBySessionRestore());
  int windows = 0;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface*) {
        ++windows;
        return true;
      });
  EXPECT_EQ(windows, 1);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return window().command_session().has_value(); }));
  // Once per run: a later window opens without the bar.
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(CluWindowState::GetOrCreate(second)->command_session());
  CluAppSettings::Get()->SetGlobal(kRestoreWindowsKey, base::Value(true));
  EXPECT_EQ(browser()->GetProfile()->GetPrefs()->GetInteger(
                prefs::kRestoreOnStartup),
            SessionStartupPref::kPrefValueLast);
}

IN_PROC_BROWSER_TEST_F(CluTabsRelaunchBrowserTest,
                       PRE_CluTabsRelaunchRestoresTheTreeAndLoadsOnlyTheActiveTab) {
  const std::string favorite = Open("a.html");
  ASSERT_TRUE(window().MoveRows({favorite}, DropTarget::Favorite(0), false)
                  .has_value());
  const std::string pinned = Open("b.html");
  ASSERT_TRUE(window()
                  .MoveRows({pinned}, DropTarget::Pinned(space(), "", 0), false)
                  .has_value());
  ASSERT_TRUE(content::NavigateToURL(Contents(pinned), Url("c.html")));
  const std::string folder =
      model()
          .mutable_tree()
          .CreateFolder(space(), std::string(), "Reading", std::nullopt,
                        model().NowMs())
          .value();
  model().mutable_tree().Mutable(folder)->collapsed = true;
  model().Commit();
  Open("c.html");
  const std::string active = Open("a.html");
  ASSERT_TRUE(content::NavigateToURL(Contents(active), Url("b.html")));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return tree().Get(active)->nav_state.has_value(); }));
  model().CommitSoon();
  FlushStore();
}

IN_PROC_BROWSER_TEST_F(CluTabsRelaunchBrowserTest,
                       CluTabsRelaunchRestoresTheTreeAndLoadsOnlyTheActiveTab) {
  // The tree is back: one favorite, a pinned row and a collapsed folder, two Today rows.
  EXPECT_EQ(tree().Favorites().size(), 1u);
  ASSERT_EQ(tree().Pinned(space()).size(), 2u);
  ASSERT_EQ(tree().Today(space()).size(), 2u);
  const TabNode* pinned = nullptr;
  const TabNode* folder = nullptr;
  for (const std::string& id : tree().Pinned(space())) {
    (tree().Get(id)->is_folder() ? folder : pinned) = tree().Get(id);
  }
  ASSERT_TRUE(pinned);
  ASSERT_TRUE(folder);
  EXPECT_TRUE(folder->collapsed);
  // A pinned row is back at its pinned URL.
  EXPECT_EQ(GURL(pinned->url), Url("b.html"));

  // Only the restored active row has a page; every other row is unloaded. Rio's default startup pref (Continue where
  // you left off) restored the session, which made a page for all four rows; the three the window does not show went.
  EXPECT_TRUE(browser()->CreatedBySessionRestore());
  const std::string active = tree().Today(space()).front();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().ActiveRowId() == active && LivePages() == 1;
  }));
  EXPECT_FALSE(Contents(pinned->id));
  EXPECT_FALSE(Contents(tree().Favorites().front()));
  EXPECT_FALSE(Contents(tree().Today(space()).back()));
  // Its history came back: Back works.
  content::WebContents* page = Contents(active);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  EXPECT_EQ(page->GetLastCommittedURL(), Url("b.html"));
  ASSERT_TRUE(page->GetController().CanGoBack());
  content::TestNavigationObserver back(page);
  page->GetController().GoBack();
  back.Wait();
  EXPECT_EQ(page->GetLastCommittedURL(), Url("a.html"));

  // The frame lists the unloaded rows too.
  content::WebContents* frame = shell().frame_contents();
  WaitForSelector(frame, RowSelector(pinned->id));

  // A click loads an unloaded row at its pinned URL; it stays the one row.
  const std::string pinned_id = pinned->id;
  const size_t rows = tree().size();
  ASSERT_TRUE(window().ActivateRow(pinned_id));
  ASSERT_TRUE(Contents(pinned_id));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(pinned_id)));
  EXPECT_EQ(Contents(pinned_id)->GetLastCommittedURL(), Url("b.html"));
  EXPECT_EQ(tree().size(), rows);
}

IN_PROC_BROWSER_TEST_F(CluTabsRelaunchBrowserTest,
                       PRE_CluTabsTheLaunchSweepArchivesIdleRows) {
  const std::string idle = Open("a.html");
  const std::string active = Open("b.html");
  // Both idle for 13 hours; the active one is the space's restored row.
  const int64_t thirteen_hours_ago =
      (base::Time::Now() - base::Hours(13)).InMillisecondsSinceUnixEpoch();
  model().mutable_tree().Mutable(idle)->last_active_at = thirteen_hours_ago;
  model().mutable_tree().Mutable(active)->last_active_at = thirteen_hours_ago;
  model().mutable_tree().MutableSpaceState(space()).active_tab_id = active;
  model().Commit();
  FlushStore();
}

IN_PROC_BROWSER_TEST_F(CluTabsRelaunchBrowserTest,
                       CluTabsTheLaunchSweepArchivesIdleRows) {
  // The launch sweep ran before the window showed its rows: the idle row is in the archive, the restored one shows.
  ASSERT_EQ(tree().Today(space()).size(), 1u);
  EXPECT_EQ(GURL(tree().Get(tree().Today(space())[0])->url), Url("b.html"));
  const ArchivePage page = Archive();
  ASSERT_EQ(page.rows.size(), 1u);
  EXPECT_EQ(page.rows[0].reason, ArchiveReason::kAuto);
  EXPECT_EQ(GURL(page.rows[0].url), Url("a.html"));
}

// The collapsed-folder popover: opens in the hover card's passive slot, holds while the pointer is over it, and closes
// when the row is left unheld or the pointer leaves it.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsFolderPeekHoldsAndCloses) {
  CluFoldersHandler folders(window().GetWeakPtr());
  CallFuture created;
  folders.Create(mojom::FoldersCreateInput::New(space(), std::nullopt),
                 created.GetCallback());
  mojom::CallResultPtr result = created.Take();
  ASSERT_TRUE(IsOk(result));
  const std::string folder = *base::JSONReader::ReadDict(
                                  result->get_value_json(), base::JSON_PARSE_RFC)
                                  ->FindString("folderId");
  auto surfaces = [&] {
    return window()
        .CurrentState()
        .FindDict("windows")
        ->FindDict(window().window_id())
        ->FindListByDottedPath("overlay.surfaces")
        ->Clone();
  };
  auto peek = [&](std::optional<std::string> id, mojom::RectPtr rect,
                  std::optional<bool> held) {
    CallFuture done;
    folders.Peek(mojom::FoldersPeekInput::New(std::move(id), std::move(rect),
                                              held),
                 done.GetCallback());
    return done.Take();
  };
  ASSERT_TRUE(IsOk(peek(folder, mojom::Rect::New(264, 300, 256, 117),
                        std::nullopt)));
  ASSERT_EQ(surfaces().size(), 1u);
  EXPECT_EQ(*surfaces()[0].GetDict().FindString("surface"), "folder-peek");
  EXPECT_EQ(*surfaces()[0].GetDict().FindString("layer"), "passive");
  // Held: leaving the row does not close it; leaving the popover does.
  ASSERT_TRUE(IsOk(peek(folder, nullptr, true)));
  ASSERT_TRUE(IsOk(peek(std::nullopt, nullptr, std::nullopt)));
  EXPECT_EQ(surfaces().size(), 1u);
  ASSERT_TRUE(IsOk(peek(folder, nullptr, false)));
  EXPECT_TRUE(surfaces().empty());
  // Unheld, leaving the row closes it; an unknown folder is refused.
  ASSERT_TRUE(IsOk(peek(folder, mojom::Rect::New(264, 300, 256, 117),
                        std::nullopt)));
  ASSERT_TRUE(IsOk(peek(std::nullopt, nullptr, std::nullopt)));
  EXPECT_TRUE(surfaces().empty());
  EXPECT_EQ(peek(base::Uuid::GenerateRandomV4().AsLowercaseString(),
                 mojom::Rect::New(0, 0, 10, 10), std::nullopt)
                ->get_error()
                ->code,
            mojom::ErrorCode::kNotFound);
}

// The popover takes the keyboard for its search field, and hovering another folder shows that folder's
// popover as a new instance (fresh search and highlight), never the last folder's tabs.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsFolderPeekFocusesAndFollowsTheHoveredFolder) {
  CluFoldersHandler folders(window().GetWeakPtr());
  auto create = [&] {
    CallFuture created;
    folders.Create(mojom::FoldersCreateInput::New(space(), std::nullopt),
                   created.GetCallback());
    mojom::CallResultPtr result = created.Take();
    return *base::JSONReader::ReadDict(result->get_value_json(),
                                       base::JSON_PARSE_RFC)
                ->FindString("folderId");
  };
  const std::string yc = create();
  const std::string providers = create();
  auto surfaces = [&] {
    return window()
        .CurrentState()
        .FindDict("windows")
        ->FindDict(window().window_id())
        ->FindListByDottedPath("overlay.surfaces")
        ->Clone();
  };
  auto open = [&](const std::string& id) {
    CallFuture done;
    folders.Peek(mojom::FoldersPeekInput::New(
                     id, mojom::Rect::New(264, 300, 256, 117), std::nullopt),
                 done.GetCallback());
    return IsOk(done.Take());
  };
  ASSERT_TRUE(open(yc));
  ASSERT_EQ(surfaces().size(), 1u);
  const base::DictValue first = surfaces()[0].GetDict().Clone();
  EXPECT_EQ(first.FindBool("focus"), true);
  EXPECT_EQ(*first.FindStringByDottedPath("props.folderId"), yc);
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  // The same folder again keeps its instance; another folder replaces it with a new one.
  ASSERT_TRUE(open(yc));
  EXPECT_EQ(*surfaces()[0].GetDict().FindString("instanceId"),
            *first.FindString("instanceId"));
  ASSERT_TRUE(open(providers));
  ASSERT_EQ(surfaces().size(), 1u);
  EXPECT_EQ(*surfaces()[0].GetDict().FindStringByDottedPath("props.folderId"),
            providers);
  EXPECT_NE(*surfaces()[0].GetDict().FindString("instanceId"),
            *first.FindString("instanceId"));
  // A press on a row closes it with the folder it shows, even after the frame's unheld close request came and went.
  CallFuture closed;
  folders.Peek(mojom::FoldersPeekInput::New(providers, nullptr, false),
               closed.GetCallback());
  ASSERT_TRUE(IsOk(closed.Take()));
  EXPECT_TRUE(surfaces().empty());
  EXPECT_FALSE(shell().IsPassiveVisible(2));
}

// The frame's view losing the pointer while it rests on a collapsed folder (a mouse leave whose point is
// still on the row, as when a native widget takes the pointer's events) keeps the row hovered and its popover open
// through a state publish; the pointer moving onto something else lets both go.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsFolderRowKeepsHoverWhileThePointerStaysOnIt) {
  CluFoldersHandler folders(window().GetWeakPtr());
  CallFuture created;
  folders.Create(mojom::FoldersCreateInput::New(space(), std::nullopt),
                 created.GetCallback());
  mojom::CallResultPtr result = created.Take();
  ASSERT_TRUE(IsOk(result));
  const std::string folder = *base::JSONReader::ReadDict(
                                  result->get_value_json(), base::JSON_PARSE_RFC)
                                  ->FindString("folderId");
  CallFuture collapsed;
  folders.SetCollapsed(mojom::FoldersSetCollapsedInput::New(folder, true),
                       collapsed.GetCallback());
  ASSERT_TRUE(IsOk(collapsed.Take()));
  auto surfaces = [&] {
    return window()
        .CurrentState()
        .FindDict("windows")
        ->FindDict(window().window_id())
        ->FindListByDottedPath("overlay.surfaces")
        ->Clone();
  };
  content::WebContents* frame = shell().frame_contents();
  const std::string row = base::StrCat(
      {"[data-folder-id=\"", folder, "\"][data-collapsed=\"true\"]"});
  WaitForSelector(frame, row);
  // `type` at the row's middle, with nothing of the page as the related target.
  auto at_row = [&](const std::string& type) {
    return content::ExecJs(
        frame,
        content::JsReplace(
            "const el = document.querySelector($1);"
            "const r = el.getBoundingClientRect();"
            "el.dispatchEvent(new PointerEvent($2, {bubbles: true, pointerId: "
            "1, clientX: r.x + r.width / 2, clientY: r.y + r.height / 2}));",
            row, type));
  };
  ASSERT_TRUE(at_row("pointerover"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::ListValue list = surfaces();
    return list.size() == 1u &&
           *list[0].GetDict().FindString("surface") == "folder-peek";
  }));
  ASSERT_TRUE(at_row("pointerout"));
  // A publish (a new folder row) and well past the popover's 250 ms close delay.
  CallFuture another;
  folders.Create(mojom::FoldersCreateInput::New(space(), std::nullopt),
                 another.GetCallback());
  ASSERT_TRUE(IsOk(another.Take()));
  EXPECT_EQ(true, content::EvalJs(
                      frame, content::JsReplace(
                                 "new Promise((done) => setTimeout(() => "
                                 "done(document.querySelector($1)"
                                 ".hasAttribute('data-hover-held')), 600))",
                                 row)));
  ASSERT_EQ(surfaces().size(), 1u);
  EXPECT_EQ(*surfaces()[0].GetDict().FindStringByDottedPath("props.folderId"),
            folder);
  // The pointer moves onto the page's other parts: the hold ends and the popover closes.
  ASSERT_TRUE(content::ExecJs(
      frame,
      "document.querySelector('.clu-footer').dispatchEvent(new "
      "PointerEvent('pointermove', {bubbles: true, pointerId: 1}))"));
  EXPECT_EQ(false, content::EvalJs(
                       frame, content::JsReplace(
                                  "document.querySelector($1)"
                                  ".hasAttribute('data-hover-held')",
                                  row)));
  ASSERT_TRUE(base::test::RunUntil([&] { return surfaces().empty(); }));
}

// The command bar opening over the window takes the pointer from the frame, so a held Today row lets
// its hold go at once, and the bar closing with the pointer over the page leaves no row painted hovered. A leave at the
// row's point while the bar shows is a real leave.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsHeldRowLetsGoWhenTheCommandBarOpens) {
  const std::string id = Open("a.html");
  content::WebContents* frame = shell().frame_contents();
  const std::string row = RowSelector(id);
  WaitForSelector(frame, row);
  // `type` at the row's middle, with nothing of the page as the related target.
  auto at_row = [&](const std::string& type) {
    return content::ExecJs(
        frame,
        content::JsReplace(
            "const el = document.querySelector($1);"
            "const r = el.getBoundingClientRect();"
            "el.dispatchEvent(new PointerEvent($2, {bubbles: true, pointerId: "
            "1, clientX: r.x + r.width / 2, clientY: r.y + r.height / 2}));",
            row, type));
  };
  auto held = [&] {
    return content::EvalJs(
               frame, content::JsReplace("document.querySelector($1)"
                                         ".hasAttribute('data-hover-held')",
                                         row))
        .ExtractBool();
  };
  ASSERT_TRUE(at_row("pointerover"));
  ASSERT_TRUE(at_row("pointerout"));
  ASSERT_TRUE(held());
  window().OpenCommandBar(CommandBarMode::kNewTab);
  ASSERT_TRUE(window().command_session().has_value());
  EXPECT_TRUE(base::test::RunUntil([&] { return !held(); }));
  // While the bar shows, the view's leave at the row's point is a real leave.
  ASSERT_TRUE(at_row("pointerover"));
  ASSERT_TRUE(at_row("pointerout"));
  EXPECT_FALSE(held());
  // Closed with the pointer over the page: no frame event comes, and nothing stays held.
  window().CloseCommandBar();
  EXPECT_EQ(0, content::EvalJs(frame, "new Promise((done) => setTimeout(() => "
                                      "done(document.querySelectorAll("
                                      "'[data-hover-held]').length), 300))"));
}

// A favorite selects on the press, before any release, and its tile carries neither a
// title tooltip nor a speaker badge.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsFavoriteSelectsOnPressWithNoTooltipOrBadge) {
  const std::string first = Open("a.html");
  ASSERT_TRUE(window().MoveRows({first}, DropTarget::Favorite(0), false)
                  .has_value());
  const std::string second = Open("b.html");
  ASSERT_TRUE(window().MoveRows({second}, DropTarget::Favorite(1), false)
                  .has_value());
  ASSERT_TRUE(window().ActivateRow(second));
  content::WebContents* frame = shell().frame_contents();
  const std::string tile =
      base::StrCat({".clu-favorites [data-tab-id=\"", first, "\"]"});
  WaitForSelector(frame, tile);
  EXPECT_EQ(0, content::EvalJs(frame,
                               "document.querySelectorAll('.clu-favorites "
                               ".clu-tooltip-anchor, .clu-favorites "
                               ".clu-favorite-badge').length"));
  EXPECT_TRUE(content::ExecJs(
      frame, content::JsReplace(
                 "document.querySelector($1).dispatchEvent(new PointerEvent("
                 "'pointerdown', {bubbles: true, button: 0, pointerId: 1}))",
                 tile)));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == first; }));
}

// The selected favorite's ring takes its site icon's color, its fill is the selected
// row's (not a hard-coded white), and the unread dot is 5 pt, centered 13 right and 12 below the favicon's center.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsSelectedFavoriteRingAndUnreadDot) {
  const std::string mail = Open("icon.html");
  ASSERT_TRUE(window().MoveRows({mail}, DropTarget::Favorite(0), false)
                  .has_value());
  ASSERT_TRUE(window().ActivateRow(mail));
  content::WebContents* frame = shell().frame_contents();
  const std::string tile =
      base::StrCat({".clu-favorites [data-tab-id=\"", mail,
                    "\"][data-active=\"true\"][data-unread=\"true\"]"});
  WaitForSelector(frame, tile);
  // The icon arrives after the load; the ring color follows it.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(
               frame,
               content::JsReplace("document.querySelector($1).style."
                                  "getPropertyValue('--favorite-ring')",
                                  tile))
               .ExtractString()
               .size() == 7u;
  }));
  // A solid gold icon: red over green over blue.
  EXPECT_EQ(true, content::EvalJs(
                      frame, content::JsReplace(
                                 R"((() => {
        const c = document.querySelector($1).style
            .getPropertyValue('--favorite-ring');
        const [r, g, b] = [1, 3, 5].map((i) => parseInt(c.slice(i, i + 2), 16));
        return r > g && g > b;
      })())",
                                 tile)));
  EXPECT_NE("rgb(255, 255, 255)",
            content::EvalJs(
                frame, content::JsReplace(
                           "getComputedStyle(document.querySelector($1)."
                           "querySelector('.clu-favorite-tile'))."
                           "backgroundColor",
                           tile)));
  // At rest, and with the tile forced to 45 and 59 pt: the dot keeps 10 pt from the tile's
  // corner, so its offset from the favicon grows with the tile.
  for (const char* width : {"", "45px", "59px"}) {
    SCOPED_TRACE(width);
    EXPECT_EQ("5,10,10,true",
              content::EvalJs(
                  frame, content::JsReplace(
                             R"((() => {
        const t = document.querySelector($1);
        const b = t.querySelector('.clu-favorite-tile');
        if ($2) { t.style.width = $2; t.style.flex = 'none'; b.style.flex = 'none'; b.style.width = $2; }
        const tile = b.getBoundingClientRect();
        const icon = t.querySelector('.clu-row-favicon, .clu-letter-tile')
            .getBoundingClientRect();
        const dot = t.querySelector('.clu-favorite-unread')
            .getBoundingClientRect();
        const cx = (r) => r.left + r.width / 2;
        const cy = (r) => r.top + r.height / 2;
        const clear = dot.left >= icon.right && dot.top >= icon.bottom;
        return [dot.width, Math.round(tile.right - cx(dot)),
                Math.round(tile.bottom - cy(dot)), clear].join();
      })())",
                             tile, width)));
  }
}

// IconColor() caches by icon URL, so a page's live icon and its stored copy give one color; an empty bitmap has
// none. A favorite with no page (asleep, or after a relaunch) rings in the color of the icon its site stored, the same
// one its live page had, so the ring never starts in the accent and turns on the icon's arrival.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsAsleepFavoriteKeepsItsIconColor) {
  const GURL gold_icon("https://ring.test/gold.ico");
  EXPECT_FALSE(CachedIconColor(gold_icon));
  EXPECT_FALSE(IconColor(gold_icon, SkBitmap()));
  SkBitmap gold;
  gold.allocN32Pixels(16, 16);
  gold.eraseColor(SkColorSetRGB(0xf9, 0xcb, 0x35));
  EXPECT_EQ(IconColor(gold_icon, gold), "#f9cb35");
  SkBitmap blue;
  blue.allocN32Pixels(16, 16);
  blue.eraseColor(SkColorSetRGB(0x1a, 0x73, 0xe8));
  // The first color for an icon URL stands for the launch.
  EXPECT_EQ(IconColor(gold_icon, blue), "#f9cb35");
  EXPECT_EQ(CachedIconColor(gold_icon), "#f9cb35");

  const std::string live = Open("icon.html");
  ASSERT_TRUE(window().MoveRows({live}, DropTarget::Favorite(0), false)
                  .has_value());
  auto icon_color = [&](const std::string& row) -> std::optional<std::string> {
    const base::DictValue state = window().CurrentState();
    const std::string* color =
        state.FindDict("tabs")->FindDict(row)->FindString("iconColor");
    return color ? std::optional<std::string>(*color) : std::nullopt;
  };
  ASSERT_TRUE(base::test::RunUntil([&] { return icon_color(live).has_value(); }));
  const std::string color = *icon_color(live);
  // Another page of the site that never opened: favicon2 shows it the site's icon, and its ring takes that color.
  NewTab init;
  init.url = Url("icon.html?asleep").spec();
  init.title = "Inbox";
  const std::string asleep =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(1), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(base::test::RunUntil([&] { return icon_color(asleep).has_value(); }));
  EXPECT_EQ(*icon_color(asleep), color);
  EXPECT_FALSE(model().FindContents(asleep));
  // After a relaunch (a new backfill, nothing kept), the color comes from the icon Chromium stored for the visit. The
  // visited page itself: the test server's port keeps Chromium's host fallback from finding its other pages.
  int arrived = 0;
  CluIconBackfill fresh(browser()->GetProfile(),
                        base::BindLambdaForTesting([&] { ++arrived; }));
  EXPECT_FALSE(fresh.Color(Url("icon.html")));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return fresh.Color(Url("icon.html")).has_value(); }));
  EXPECT_EQ(*fresh.Color(Url("icon.html")), color);
  EXPECT_EQ(arrived, 1);
  // A junk or non-web URL has no color and looks nothing up.
  EXPECT_FALSE(fresh.Color(GURL("not a url")));
  EXPECT_FALSE(fresh.Color(GURL("chrome://settings")));
}

// The color is kept per page, not per site. A favorite on the site's other page (a Sheet next to a Doc)
// rings in its own icon's blue while the gold page is live and it sleeps, and again after a relaunch, never in gold.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsAsleepFavoriteKeepsItsOwnPagesIconColor) {
  auto icon_color = [&](const std::string& row) -> std::optional<std::string> {
    const base::DictValue state = window().CurrentState();
    const std::string* color =
        state.FindDict("tabs")->FindDict(row)->FindString("iconColor");
    return color ? std::optional<std::string>(*color) : std::nullopt;
  };
  const std::string sheet = Open("icon-blue.html");
  ASSERT_TRUE(window().MoveRows({sheet}, DropTarget::Favorite(0), false)
                  .has_value());
  ASSERT_TRUE(base::test::RunUntil([&] { return icon_color(sheet).has_value(); }));
  const std::string blue = *icon_color(sheet);
  content::WebContentsDestroyedWatcher destroyed(Contents(sheet));
  window().CloseRowCommand(sheet);
  destroyed.Wait();
  ASSERT_TRUE(tree().Get(sheet));
  ASSERT_FALSE(Contents(sheet));

  // The gold page on the same site goes live after it.
  const std::string doc = Open("icon.html");
  ASSERT_TRUE(
      window().MoveRows({doc}, DropTarget::Favorite(1), false).has_value());
  ASSERT_TRUE(base::test::RunUntil([&] { return icon_color(doc).has_value(); }));
  const std::string gold = *icon_color(doc);
  ASSERT_NE(gold, blue);
  window().Flush();
  EXPECT_EQ(icon_color(sheet), blue);
  EXPECT_EQ(icon_color(doc), gold);

  // After a relaunch each page reads its own icon from the favicon database.
  CluIconBackfill fresh(browser()->GetProfile(), base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return fresh.Color(Url("icon-blue.html")).has_value(); }));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return fresh.Color(Url("icon.html")).has_value(); }));
  EXPECT_EQ(fresh.Color(Url("icon-blue.html")), blue);
  EXPECT_EQ(fresh.Color(Url("icon.html")), gold);
  // A fragment is the same page.
  EXPECT_EQ(fresh.Color(Url("icon-blue.html#row=2")), blue);
}

// Starting a drag with no favorites and an empty Pinned moves nothing (the drop zones are
// zero-height markers), and the ghost of a Today row keeps its close x while the rows under it show none.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsDragStartMovesNothing) {
  const std::string today = Open("a.html");
  content::WebContents* frame = shell().frame_contents();
  WaitForSelector(frame, RowSelector(today));
  const std::string row_top = content::JsReplace(
      "Math.round(document.querySelector($1).getBoundingClientRect().top)",
      RowSelector(today));
  const int before = content::EvalJs(frame, row_top).ExtractInt();
  EXPECT_TRUE(content::ExecJs(
      frame, content::JsReplace(
                 R"((() => {
        const row = document.querySelector($1);
        const r = row.getBoundingClientRect();
        const at = (dy) => ({bubbles: true, button: 0, pointerId: 1,
                             clientX: r.left + 40, clientY: r.top + 10 + dy});
        row.dispatchEvent(new PointerEvent('pointerdown', at(0)));
        window.dispatchEvent(new PointerEvent('pointermove', at(12)));
      })())",
                 RowSelector(today))));
  WaitForSelector(frame, ".clu-drag-ghost .clu-row-close");
  EXPECT_EQ(before, content::EvalJs(frame, row_top));
  EXPECT_EQ(true, content::EvalJs(
                      frame,
                      "document.documentElement.hasAttribute('data-sidebar-"
                      "dragging') && getComputedStyle(document.querySelector("
                      "'.clu-drag-ghost .clu-row-close')).opacity === '1' && "
                      "!document.querySelector('.clu-drop-zone')"));
  EXPECT_TRUE(content::ExecJs(
      frame,
      "window.dispatchEvent(new PointerEvent('pointercancel', {pointerId: 1}))"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "!document.querySelector('.clu-drag-ghost')")
        .ExtractBool();
  }));
}

// A favorite with an unread count ("(3) Inbox") has Show Unread Badge, checked; turning it off
// hides the tile's unread dot and is stored, and turning it on brings the dot back.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsFavoriteShowUnreadBadge) {
  const std::string mail = Open("icon.html");
  ASSERT_TRUE(window().MoveRows({mail}, DropTarget::Favorite(0), false)
                  .has_value());
  CluTabMenu& menu = window().tab_menu();
  CluTabMenu::Request request;
  request.menu = "row";
  request.node_id = mail;
  const auto check = [&] {
    const std::vector<MenuItem> items = menu.Build(request, true);
    const auto item = std::ranges::find(items, std::string(kMenuUnreadBadge),
                                        &MenuItem::id);
    EXPECT_NE(item, items.end());
    return item != items.end() && item->checked;
  };
  content::WebContents* frame = shell().frame_contents();
  const std::string tile =
      base::StrCat({".clu-favorites [data-tab-id=\"", mail, "\"]"});
  // The dot shows once the page's "(3) Inbox" title is in; the menu reads the same title.
  WaitForSelector(frame, tile + "[data-unread=\"true\"] .clu-favorite-unread");
  EXPECT_TRUE(check());

  menu.Run(request, kMenuUnreadBadge, std::string());
  EXPECT_FALSE(model().UnreadBadgeShown(mail));
  EXPECT_FALSE(check());
  WaitForSelector(frame, tile + "[data-unread=\"false\"]");
  EXPECT_EQ(0, content::EvalJs(
                   frame, content::JsReplace(
                              "document.querySelectorAll($1).length",
                              tile + " .clu-favorite-unread")));
  FlushStore();

  menu.Run(request, kMenuUnreadBadge, std::string());
  EXPECT_TRUE(model().UnreadBadgeShown(mail));
  WaitForSelector(frame, tile + "[data-unread=\"true\"] .clu-favorite-unread");
  // A row that is not a favorite has no such setting.
  const std::string plain = Open("a.html");
  EXPECT_FALSE(model().SetUnreadBadgeShown(plain, false));
  // A favorite whose title has no unread count ("A") has no Show Unread Badge in its menu.
  ASSERT_TRUE(window().MoveRows({plain}, DropTarget::Favorite(1), false)
                  .has_value());
  request.node_id = plain;
  const std::vector<MenuItem> plain_items = menu.Build(request, true);
  EXPECT_EQ(std::ranges::find(plain_items, std::string(kMenuUnreadBadge),
                              &MenuItem::id),
            plain_items.end());
  EXPECT_NE(std::ranges::find(plain_items, std::string(kMenuRename),
                              &MenuItem::id),
            plain_items.end());
}

// A favorite this profile never opened (an import or a restore leaves one) shows its site's
// icon instead of the globe: its page declares none (it is a 404), so /favicon.ico, fetched once for the site.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsUnopenedFavoriteGetsItsSiteIcon) {
  // Counted on the server's thread.
  std::atomic<int> icon_requests = 0;
  net::EmbeddedTestServer site;
  site.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/favicon.ico") {
          return nullptr;
        }
        ++*requests;
        std::string png;
        EXPECT_TRUE(base::Base64Decode(
            "iVBORw0KGgoAAAANSUhEUgAAABAAAAAQCAIAAACQkWg2AAAAFklEQVR4nGP4edqUJM"
            "QwqmFUw/DVAAA8avkQHT4J9QAAAABJRU5ErkJggg==",
            &png));
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("image/png");
        response->set_content(png);
        return response;
      },
      base::Unretained(&icon_requests)));
  ASSERT_TRUE(site.Start());

  NewTab init;
  init.url = site.GetURL("/inbox").spec();
  init.title = "Inbox";
  const std::string favorite =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  NewTab other = init;
  other.url = site.GetURL("/calendar").spec();
  ASSERT_TRUE(model()
                  .mutable_tree()
                  .InsertTab(other, DropTarget::Favorite(1), model().NowMs())
                  .has_value());
  model().Commit();
  ASSERT_FALSE(Contents(favorite));
  WaitForSelector(shell().frame_contents(),
                  base::StrCat({".clu-favorites [data-tab-id=\"", favorite,
                                "\"] img[src*=\"cluIcon=f\"]"}));
  // One fetch for the site, not one per row.
  EXPECT_EQ(icon_requests.load(), 1);
}

// A Today row that never loaded gets the icon its page declares, read from the page's HTML without loading it,
// and /favicon.ico is not asked when a declared icon decodes. Cookies never go out.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsUnloadedRowGetsItsDeclaredIcon) {
  std::atomic<int> declared_requests = 0;
  std::atomic<int> favicon_ico_requests = 0;
  std::atomic<int> cookie_requests = 0;
  net::EmbeddedTestServer site;
  site.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* declared, std::atomic<int>* favicon_ico,
         std::atomic<int>* cookies,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.headers.contains("Cookie")) {
          ++*cookies;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/home") {
          response->set_content_type("text/html");
          response->set_content(
              "<html><head><title>Home</title>"
              "<link rel=\"icon\" type=\"image/svg+xml\" href=\"/i.svg\">"
              "<link rel=\"icon\" sizes=\"32x32\" href=\"/static/icon-32.png\">"
              "<script>document.title = 'ran';</script></head></html>");
          return response;
        }
        if (request.relative_url == "/favicon.ico") {
          ++*favicon_ico;
          return nullptr;
        }
        if (request.relative_url != "/static/icon-32.png") {
          return nullptr;
        }
        ++*declared;
        std::string png;
        EXPECT_TRUE(base::Base64Decode(
            "iVBORw0KGgoAAAANSUhEUgAAABAAAAAQCAIAAACQkWg2AAAAFklEQVR4nGP4edqUJM"
            "QwqmFUw/DVAAA8avkQHT4J9QAAAABJRU5ErkJggg==",
            &png));
        response->set_content_type("image/png");
        response->set_content(png);
        return response;
      },
      base::Unretained(&declared_requests),
      base::Unretained(&favicon_ico_requests),
      base::Unretained(&cookie_requests)));
  ASSERT_TRUE(site.Start());

  NewTab init;
  init.url = site.GetURL("/home").spec();
  init.title = "Home";
  const std::string today =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Today(space(), 0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_FALSE(Contents(today));
  WaitForSelector(shell().frame_contents(),
                  base::StrCat({RowSelector(today), " img[src*=\"cluIcon=f\"]"}));
  EXPECT_EQ(declared_requests.load(), 1);
  EXPECT_EQ(favicon_ico_requests.load(), 0);
  EXPECT_EQ(cookie_requests.load(), 0);
  // Nothing was loaded: the row still has no page.
  EXPECT_FALSE(Contents(today));
}

// The Calendar fixtures and the Calendar card's helpers, below with the Calendar tests.
bool ServeCalendarFixture(content::URLLoaderInterceptor::RequestParams* params);
std::string DayPageUrl(std::string_view account);
std::optional<base::DictValue> OpenHoverCard(CluWindowState& window);
bool IsPlainCard(const std::optional<base::DictValue>& card);
std::optional<base::ListValue> DayCardEvents(
    const std::optional<base::DictValue>& card);
base::ListValue ExpectedEvents(content::WebContents* day);

// A restored Calendar pinned row is asleep (no page). Hovering it opens the 240 x 257 day card for the row's own
// account (Rio's own day view of the events it reads on the account's hidden day page), the page loaded
// in the window's profile, the row's own, with the default user agent; never the "No unread emails" text
// card, and the row stays asleep. Until the events are read the card is the plain card. The stand-in day page
// answers for Google, so nothing reaches Google and nothing is signed in to.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsAsleepPreviewRowsOpenTheLiveCard) {
  content::URLLoaderInterceptor interceptor(
      base::BindRepeating(&ServeCalendarFixture));
  NewTab init;
  init.url = "https://calendar.google.com/calendar/u/0/r/week";
  init.title = "Google Calendar";
  const std::string calendar =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Pinned(space(), "", 0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_FALSE(model().FindContents(calendar));
  window().Hover(calendar, gfx::Rect(240, 100, 0, 0));
  ASSERT_TRUE(shell().IsPassiveVisible(2));
  // The plain card while the day page gets ready (unless the background page was read first), then the day view.
  std::optional<base::DictValue> card;
  ASSERT_TRUE(base::test::RunUntil([&] {
    card = OpenHoverCard(window());
    EXPECT_TRUE(IsPlainCard(card) || DayCardEvents(card));
    return DayCardEvents(card).has_value();
  }));
  EXPECT_EQ(*card->FindStringByDottedPath("props.site"), "Google Calendar");
  EXPECT_FALSE(card->FindStringByDottedPath("props.image"));
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.width").value_or(0), 240 + 16);
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0), 257 + 16);
  content::WebContents* day =
      shell().live_preview_page_for_testing(DayPageUrl("0"));
  ASSERT_TRUE(day);
  EXPECT_EQ(*DayCardEvents(card), ExpectedEvents(day));
  EXPECT_EQ(day->GetBrowserContext(), browser()->GetProfile());
  EXPECT_EQ(day->GetVisibleURL(), GURL(DayPageUrl("0")));
  EXPECT_TRUE(day->GetUserAgentOverride().ua_string_override.empty());
  // The day page lays out as a desktop window's, and never shows.
  EXPECT_EQ(shell().live_preview_viewport_for_testing(), gfx::Size(1024, 768));
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  // Hung near the window's lower right corner, the card stays fully inside the window.
  const gfx::Size content = shell().layout().content_size;
  window().Hover(calendar,
                 gfx::Rect(content.width() - 2, content.height() - 2, 0, 0));
  const gfx::Rect card_rect = shell().passive_rect_for_testing(2);
  EXPECT_FALSE(card_rect.IsEmpty());
  EXPECT_TRUE(gfx::Rect(content).Contains(card_rect)) << card_rect.ToString();
  // The card never wakes the row.
  EXPECT_FALSE(model().FindContents(calendar));
  window().Hover(std::nullopt, std::nullopt);
  EXPECT_FALSE(shell().IsPassiveVisible(2));
  // The day page stays, hidden, for the next hover; the row still has none.
  EXPECT_EQ(shell().live_preview_page_for_testing(DayPageUrl("0")), day);
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  EXPECT_FALSE(model().FindContents(calendar));
}

// Hovering a Gmail favorite or pinned Gmail row opens the mail card drawn from that row's own account's
// unread mail, read from Gmail's Atom feed (/mail/u/N/feed/atom) with the row's profile and its cookies, without
// loading any Gmail page and without waking the row. A fake feed server stands in for Gmail (never a real account):
// account 0 has no unread mail (the 64 tall card), account 1 has 3 (listed newest first), account 2 has 40 (the
// count and the 5 newest), and account 3's feed fails, so its card falls back to the title's count. Nothing shows
// before the feed answers, so the card never shows a guess first. Account 3's favorite re-reads its failing feed on
// its own every few seconds, so its reads are counted apart.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailCardReadsTheAccountsFeed) {
  std::atomic<int> feed_requests = 0;
  std::atomic<int> failing_requests = 0;
  std::atomic<int> feed_without_cookie = 0;
  std::atomic<int> page_requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* feeds, std::atomic<int>* failing,
         std::atomic<int>* without_cookie, std::atomic<int>* pages,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const std::string& url = request.relative_url;
        if (!url.ends_with("/feed/atom")) {
          ++*pages;
          return nullptr;
        }
        const bool fails = url == "/mail/u/3/feed/atom";
        ++*(fails ? failing : feeds);
        const auto cookie = request.headers.find("Cookie");
        if (cookie == request.headers.end() ||
            cookie->second.find("SID=fake-session") == std::string::npos) {
          ++*without_cookie;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (fails) {
          response->set_code(net::HTTP_INTERNAL_SERVER_ERROR);
          return response;
        }
        auto entry = [](int n, const std::string& issued) {
          return base::StrCat(
              {"<entry><title>Subject ", base::NumberToString(n),
               "</title><summary>s</summary><link rel=\"alternate\" "
               "href=\"https://mail.google.com/mail?message_id=",
               base::NumberToString(n),
               "&amp;view=conv\" type=\"text/html\"/><modified>", issued,
               "</modified><issued>", issued,
               "</issued><id>tag:mail,2004:", base::NumberToString(n),
               "</id><author><name>Sender ", base::NumberToString(n),
               "</name><email>s@mail.test</email></author></entry>"});
        };
        int count = 0;
        std::string entries;
        if (url == "/mail/u/1/feed/atom") {
          count = 3;
          entries = entry(1, "2026-11-10T08:00:00Z") +
                    entry(2, "2026-11-10T19:59:00Z") +
                    entry(3, "2026-11-10T12:00:00Z");
        } else if (url == "/mail/u/work@company.com/feed/atom") {
          count = 2;
          entries = entry(70, "2026-11-10T09:00:00Z") +
                    entry(71, "2026-11-10T10:00:00Z");
        } else if (url == "/mail/u/2/feed/atom") {
          count = 40;
          for (int i = 10; i < 30; ++i) {
            entries += entry(i, base::StrCat({"2026-11-10T12:",
                                              base::NumberToString(i),
                                              ":00Z"}));
          }
        }
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for ",
             url == "/mail/u/work@company.com/feed/atom" ? "work@company.com"
                                                          : "test@mail.test",
             "</title><fullcount>",
             base::NumberToString(count), "</fullcount>", entries,
             "</feed>"}));
        return response;
      },
      base::Unretained(&feed_requests), base::Unretained(&failing_requests),
      base::Unretained(&feed_without_cookie),
      base::Unretained(&page_requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());
  // The profile's own sign-in, as a Gmail tab would have it.
  ASSERT_TRUE(content::SetCookie(browser()->GetProfile(), gmail.base_url(),
                                 "SID=fake-session"));

  auto insert = [&](int account, const std::string& title,
                    const DropTarget& target) {
    NewTab init;
    init.url = base::StrCat({"https://mail.google.com/mail/u/",
                             base::NumberToString(account), "/#inbox"});
    init.title = title;
    const std::string id =
        model().mutable_tree().InsertTab(init, target, model().NowMs()).value();
    model().Commit();
    return id;
  };
  // Stored titles that disagree with the feed: the feed wins.
  const std::string none =
      insert(0, "Inbox (9) - Mail", DropTarget::Favorite(0));
  const std::string three =
      insert(1, "Inbox - Mail", DropTarget::Favorite(1));
  const std::string forty =
      insert(2, "Inbox (2) - Mail", DropTarget::Pinned(space(), "", 0));
  const std::string failing =
      insert(3, "Inbox (7) - Mail", DropTarget::Favorite(2));

  auto card_for = [&](const std::string& row) -> std::optional<base::DictValue> {
    window().Hover(row, gfx::Rect(60, 130, 0, 0));
    if (!base::test::RunUntil([&] { return shell().IsPassiveVisible(2); })) {
      return std::nullopt;
    }
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto close = [&] {
    window().Hover(std::nullopt, std::nullopt);
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  };

  // No unread mail: the two-line card, 239 x 64, though the stored title says 9.
  std::optional<base::DictValue> card = card_for(none);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "mail");
  EXPECT_EQ(*card->FindStringByDottedPath("props.site"), "Gmail");
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 0);
  EXPECT_TRUE(card->FindListByDottedPath("props.mailItems")->empty());
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.width").value_or(0), kMailCardWidth + 16);
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0), 64 + 16);
  EXPECT_FALSE(shell().live_preview_contents_for_testing());
  close();

  // 3 unread: the three, newest first, with sender, subject, time and the message's Gmail link.
  card = card_for(three);
  ASSERT_TRUE(card);
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 3);
  const base::ListValue* items = card->FindListByDottedPath("props.mailItems");
  ASSERT_EQ(items->size(), 3u);
  EXPECT_EQ(*(*items)[0].GetDict().FindString("author"), "Sender 2");
  EXPECT_EQ(*(*items)[0].GetDict().FindString("title"), "Subject 2");
  EXPECT_EQ(*(*items)[0].GetDict().FindString("issued"),
            "2026-11-10T19:59:00Z");
  EXPECT_EQ(*(*items)[0].GetDict().FindString("url"),
            "https://mail.google.com/mail?message_id=2&view=conv");
  EXPECT_EQ(*(*items)[1].GetDict().FindString("title"), "Subject 3");
  EXPECT_EQ(*(*items)[2].GetDict().FindString("title"), "Subject 1");
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0),
            6 + 30 + 3 * 44 + 6 + 16);
  close();

  // 40 unread on a pinned row: the count and the 5 newest.
  card = card_for(forty);
  ASSERT_TRUE(card);
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 40);
  items = card->FindListByDottedPath("props.mailItems");
  ASSERT_EQ(items->size(), 5u);
  EXPECT_EQ(*(*items)[0].GetDict().FindString("title"), "Subject 29");
  EXPECT_EQ(*(*items)[4].GetDict().FindString("title"), "Subject 25");
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0),
            6 + 30 + 5 * 44 + 6 + 16);
  close();

  // A failing feed on an asleep row: its stored count is as old as its page, so the plain card, never a count and
  // never "No unread emails".
  card = card_for(failing);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 0);
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0), 28 + 16);
  close();

  // A second hover inside a minute reuses the answer: the same card at once, no new read.
  const int reads = feed_requests.load();
  card = card_for(three);
  ASSERT_TRUE(card);
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 3);
  EXPECT_EQ(feed_requests.load(), reads);
  close();

  // Every read carried the profile's cookie, no Gmail page was loaded, and no row woke.
  EXPECT_EQ(feed_requests.load(), 3);
  EXPECT_GE(failing_requests.load(), 1);
  EXPECT_EQ(feed_without_cookie.load(), 0);
  EXPECT_EQ(page_requests.load(), 0);
  for (const std::string& row : {none, three, forty, failing}) {
    EXPECT_FALSE(model().FindContents(row));
  }

  // A failing feed and a title with no count (a message view, a label, a page still loading):
  // the plain card, never "No unread emails" while mail may be unread.
  auto insert_url = [&](const std::string& url, const std::string& title,
                        int favorite) {
    NewTab init;
    init.url = url;
    init.title = title;
    const std::string id = model()
                               .mutable_tree()
                               .InsertTab(init, DropTarget::Favorite(favorite),
                                          model().NowMs())
                               .value();
    model().Commit();
    return id;
  };
  const std::string reading = insert_url(
      "https://mail.google.com/mail/u/3/#inbox/FMfcgz",
      "Re: invoice - test@mail.test - Gmail", 3);
  card = card_for(reading);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));
  EXPECT_FALSE(card->FindStringByDottedPath("props.site"));
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0), 28 + 16);
  close();

  // A row addressed by email reads that account's feed; ?authuser= reads its account's.
  const std::string work = insert_url(
      "https://mail.google.com/mail/u/work@company.com/#inbox", "Inbox - Mail",
      4);
  card = card_for(work);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  items = card->FindListByDottedPath("props.mailItems");
  ASSERT_EQ(items->size(), 2u);
  EXPECT_EQ(*(*items)[0].GetDict().FindString("title"), "Subject 71");
  close();
  const std::string authuser = insert_url(
      "https://mail.google.com/mail/?authuser=1#inbox", "Inbox - Mail", 5);
  card = card_for(authuser);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 3);
  close();

  // An account selector that cannot be read reads no feed, never account 0's: the plain card.
  const int before_junk = feed_requests.load();
  const std::string junk = insert_url(
      "https://mail.google.com/mail/u/not-an-account/#inbox", "Inbox - Mail",
      6);
  card = card_for(junk);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 0);
  close();
  EXPECT_EQ(feed_requests.load(), before_junk);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// The card never shows a count or messages that are not the row's own account's. A stale
// answer is no answer (the card waits for the new read), an answer for another address than the row's is dropped, a
// redirect to another account's path is no answer, a message link's account_id= reads that account's feed, and a
// Workspace /a/<domain>/ row reads none. A fake feed server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailCardShowsOnlyTheRowsOwnAccount) {
  std::atomic<int> inbox_count = 0;
  std::atomic<int> feed_requests = 0;
  std::atomic<int> bob_requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* inbox, std::atomic<int>* feeds,
         std::atomic<int>* bob, const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const std::string& url = request.relative_url;
        if (!url.ends_with("/feed/atom")) {
          return nullptr;
        }
        ++*feeds;
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        // Account 1 is signed out: Google sends its feed to account 0's.
        if (url == "/mail/u/1/feed/atom") {
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader("Location", "/mail/u/0/feed/atom");
          return response;
        }
        std::string account = "alice@x.com";
        int count = *inbox;
        if (url == "/mail/u/2/feed/atom") {
          account = "carol@x.com";
          count = 4;
        } else if (url == "/mail/u/bob@x.com/feed/atom") {
          ++*bob;
          account = "bob@x.com";
          count = 1;
        } else if (url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        std::string entries;
        for (int i = 0; i < count; ++i) {
          entries += base::StrCat(
              {"<entry><title>Subject ", base::NumberToString(i),
               "</title><issued>2026-11-10T12:0", base::NumberToString(i),
               ":00Z</issued><author><name>Sender</name></author></entry>"});
        }
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for ",
             account, "</title><fullcount>", base::NumberToString(count),
             "</fullcount>", entries, "</feed>"}));
        return response;
      },
      base::Unretained(&inbox_count), base::Unretained(&feed_requests),
      base::Unretained(&bob_requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  int favorite = 0;
  auto insert = [&](const std::string& url, const std::string& title) {
    NewTab init;
    init.url = url;
    init.title = title;
    const std::string id =
        model()
            .mutable_tree()
            .InsertTab(init, DropTarget::Favorite(favorite++), model().NowMs())
            .value();
    model().Commit();
    return id;
  };
  auto card_for = [&](const std::string& row) -> std::optional<base::DictValue> {
    window().Hover(row, gfx::Rect(60, 130, 0, 0));
    if (!base::test::RunUntil([&] { return shell().IsPassiveVisible(2); })) {
      return std::nullopt;
    }
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto close = [&] {
    window().Hover(std::nullopt, std::nullopt);
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  };

  // The feed says 0, then 5 messages arrive. Once the answer is stale the hover shows nothing until the new read
  // lands, then the 5, never the old "No unread emails".
  const std::string alice = insert("https://mail.google.com/mail/u/0/#inbox",
                                   "Inbox - alice@x.com - Gmail");
  std::optional<base::DictValue> card = card_for(alice);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 0);
  close();
  inbox_count = 5;
  window().ExpireGmailFeedForTesting();
  window().Hover(alice, gfx::Rect(60, 130, 0, 0));
  EXPECT_FALSE(shell().IsPassiveVisible(2));
  card = card_for(alice);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 5);
  EXPECT_EQ(card->FindListByDottedPath("props.mailItems")->size(), 5u);
  close();

  // Account 2's feed now answers for carol, but the row is dave's: the answer is dropped, the plain card.
  const std::string dave = insert("https://mail.google.com/mail/u/2/#inbox",
                                  "Inbox - dave@x.com - Gmail");
  card = card_for(dave);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 0);
  close();

  // Account 1's feed redirects to account 0's: no answer, so never alice's 5 on this row.
  const std::string signed_out =
      insert("https://mail.google.com/mail/u/1/#inbox", "Inbox (2) - Mail");
  card = card_for(signed_out);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 0);
  close();
  // Its badge off, it stops re-reading its failing feed every few seconds, so the reads counted below are
  // the next rows' only.
  ASSERT_TRUE(model().SetUnreadBadgeShown(signed_out, false));

  // A row left on a message link (OpenMail's URL, kept when its load failed) reads its account_id='s feed.
  const std::string bob = insert(
      "https://mail.google.com/mail?account_id=bob@x.com&message_id=7&view=conv",
      "Gmail");
  card = card_for(bob);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 1);
  EXPECT_EQ(bob_requests.load(), 1);
  close();

  // A Workspace /a/<domain>/ row reads no feed: the plain card.
  const int before = feed_requests.load();
  const std::string workspace = insert(
      "https://mail.google.com/a/company.com/#inbox", "Inbox (3) - Mail");
  card = card_for(workspace);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));
  close();
  EXPECT_EQ(feed_requests.load(), before);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// An asleep Gmail favorite's unread dot follows the same feed answer as its card. After
// a relaunch (an asleep favorite with a stored title and no answer yet) the favorite reads its feed once without a
// hover and without waking, the window publishes the count as the row's mailUnread (the tile's dot), and the card
// shows that count; once the mail is read elsewhere the next answer clears both. A favorite with its unread badge off
// reads nothing until it is hovered. A fake feed server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailDotFollowsTheFeedWhileAsleep) {
  std::atomic<int> inbox_count = 5;
  std::atomic<int> quiet_requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* inbox, std::atomic<int>* quiet,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const std::string& url = request.relative_url;
        std::string account = "me@x.com";
        int count = *inbox;
        if (url == "/mail/u/4/feed/atom") {
          ++*quiet;
          account = "quiet@x.com";
          count = 2;
        } else if (url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        std::string entries;
        for (int i = 0; i < count; ++i) {
          entries += base::StrCat(
              {"<entry><title>Subject ", base::NumberToString(i),
               "</title><issued>2026-11-10T12:0", base::NumberToString(i),
               ":00Z</issued><author><name>Sender</name></author></entry>"});
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for ",
             account, "</title><fullcount>", base::NumberToString(count),
             "</fullcount>", entries, "</feed>"}));
        return response;
      },
      base::Unretained(&inbox_count), base::Unretained(&quiet_requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  int favorite = 0;
  auto insert = [&](int account, const std::string& title) {
    NewTab init;
    init.url = base::StrCat({"https://mail.google.com/mail/u/",
                             base::NumberToString(account), "/#inbox"});
    init.title = title;
    const std::string id =
        model()
            .mutable_tree()
            .InsertTab(init, DropTarget::Favorite(favorite++), model().NowMs())
            .value();
    model().Commit();
    return id;
  };
  auto card_for = [&](const std::string& row) -> std::optional<base::DictValue> {
    window().Hover(row, gfx::Rect(60, 130, 0, 0));
    if (!base::test::RunUntil([&] { return shell().IsPassiveVisible(2); })) {
      return std::nullopt;
    }
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto close = [&] {
    window().Hover(std::nullopt, std::nullopt);
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  };
  // The row's mailUnread in the published state: the feed's count, or none.
  auto mail_unread = [&](const std::string& row) {
    return window()
        .CurrentState()
        .FindDict("tabs")
        ->FindDict(row)
        ->Find("mailUnread")
        ->Clone();
  };

  // The restored favorite: asleep, its stored title says 5, and the account has 5 unread.
  const std::string quiet = insert(4, "Inbox (2) - quiet@x.com - Gmail");
  ASSERT_TRUE(model().SetUnreadBadgeShown(quiet, false));
  const std::string asleep = insert(0, "Inbox (5) - me@x.com - Gmail");
  ASSERT_TRUE(
      base::test::RunUntil([&] { return mail_unread(asleep).is_int(); }));
  EXPECT_EQ(mail_unread(asleep).GetInt(), 5);
  EXPECT_FALSE(model().FindContents(asleep));
  EXPECT_FALSE(shell().IsPassiveVisible(2));

  // Its card draws the same answer: the feed's 5.
  std::optional<base::DictValue> card = card_for(asleep);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 5);
  close();
  EXPECT_FALSE(model().FindContents(asleep));

  // The badge-off favorite read nothing and carries no count.
  EXPECT_TRUE(mail_unread(quiet).is_none());
  EXPECT_EQ(quiet_requests.load(), 0);

  // The mail is read elsewhere: the next answer gives the card "No unread emails" and the dot goes with it.
  inbox_count = 0;
  window().ExpireGmailFeedForTesting();
  card = card_for(asleep);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 0);
  EXPECT_EQ(mail_unread(asleep).GetInt(), 0);
  close();
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A Gmail fixture that behaves like real Gmail, served over HTTPS as mail.google.com (the mock verifier
// takes the test server's certificate), never a real account. Two accounts, alice at /mail/u/0/ and ada at
// /mail/u/1/; a feed read without the mail.google.com session cookie is sent through the sign-in redirects
// (ServiceLogin, then SetOSID, which sets the cookie and returns to the feed), as Google does on the first read; the
// user's Gmail page shows its loading screen (title "Gmail", no count) until the inbox draws.
class CluTabsGmailLikeBrowserTest : public CluTabsBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    CluTabsBrowserTest::SetUpCommandLine(command_line);
    cert_verifier_.SetUpCommandLine(command_line);
  }
  void SetUpInProcessBrowserTestFixture() override {
    CluTabsBrowserTest::SetUpInProcessBrowserTestFixture();
    cert_verifier_.SetUpInProcessBrowserTestFixture();
  }
  void TearDownInProcessBrowserTestFixture() override {
    cert_verifier_.TearDownInProcessBrowserTestFixture();
    CluTabsBrowserTest::TearDownInProcessBrowserTestFixture();
  }
  void SetUpOnMainThread() override {
    CluTabsBrowserTest::SetUpOnMainThread();
    cert_verifier_.mock_cert_verifier()->set_default_result(net::OK);
  }

  content::ContentMockCertVerifier cert_verifier_;
};

// The favorite on the live page opens its card loaded at once, with that account's count and its 5 newest unread
// (never the other account's), though the page is still on its loading screen and the first read went through the
// sign-in redirects. A pinned Gmail row keeps its own account's answer fresh without a hover, so its card opens on
// the hover itself. New mail redraws the open card: the count the badge shows and the new message on top.
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsGmailCardOpensLoadedOnRealGmail) {
  std::atomic<int> ada_inbox = 7;
  std::atomic<int> alice_reads = 0;
  std::atomic<int> ada_reads = 0;
  std::atomic<int> signins = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* inbox, std::atomic<int>* alice,
         std::atomic<int>* ada, std::atomic<int>* signin,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const std::string& url = request.relative_url;
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (url == "/mail/u/1/") {
          response->set_content_type("text/html");
          response->set_content(
              "<!doctype html><title>Gmail</title><div id=loading>Loading "
              "Gmail</div><script>function showInbox(n) {"
              "document.getElementById('loading').textContent = 'Inbox';"
              "document.title = 'Inbox (' + n + ') - ada@x.com - Gmail'; }"
              "</script>");
          return response;
        }
        const auto cookie = request.headers.find("Cookie");
        const bool session =
            cookie != request.headers.end() &&
            cookie->second.find("OSID=fresh") != std::string::npos;
        constexpr std::string_view kContinue = "?continue=";
        if (url.starts_with("/accounts/ServiceLogin")) {
          ++*signin;
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader(
              "Location",
              base::StrCat({"/accounts/SetOSID",
                            url.substr(url.find(kContinue))}));
          return response;
        }
        if (url.starts_with("/accounts/SetOSID")) {
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader("Set-Cookie",
                                    "OSID=fresh; Path=/; Secure; HttpOnly");
          response->AddCustomHeader(
              "Location", url.substr(url.find(kContinue) + kContinue.size()));
          return response;
        }
        if (url != "/mail/u/0/feed/atom" && url != "/mail/u/1/feed/atom") {
          return nullptr;
        }
        if (!session) {
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader(
              "Location", base::StrCat({"/accounts/ServiceLogin", kContinue,
                                        url}));
          return response;
        }
        const bool is_ada = url == "/mail/u/1/feed/atom";
        ++*(is_ada ? ada : alice);
        const int count = is_ada ? inbox->load() : 2;
        std::string entries;
        for (int n = 1; n <= count; ++n) {
          entries += base::StrCat(
              {"<entry><title>Subject ", base::NumberToString(n),
               "</title><summary>s</summary><link rel=\"alternate\" "
               "href=\"https://mail.google.com/mail?account_id=",
               is_ada ? "ada@x.com" : "alice@x.com", "&amp;message_id=",
               base::NumberToString(n),
               "&amp;view=conv&amp;extsrc=atom\" type=\"text/html\"/>"
               "<modified>2026-11-12T10:",
               n < 10 ? "0" : "", base::NumberToString(n),
               ":00Z</modified><issued>2026-11-12T10:", n < 10 ? "0" : "",
               base::NumberToString(n), ":00Z</issued><id>tag:mail,2004:",
               base::NumberToString(n), "</id><author><name>",
               is_ada ? "Sender " : "Alice friend ", base::NumberToString(n),
               "</name><email>s@mail.test</email></author></entry>"});
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for ",
             is_ada ? "ada@x.com" : "alice@x.com",
             "</title><tagline>New messages in your Gmail Inbox</tagline>"
             "<fullcount>",
             base::NumberToString(count),
             "</fullcount><link rel=\"alternate\" "
             "href=\"https://mail.google.com/mail\" type=\"text/html\"/>",
             entries, "</feed>"}));
        return response;
      },
      base::Unretained(&ada_inbox), base::Unretained(&alice_reads),
      base::Unretained(&ada_reads), base::Unretained(&signins)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto close = [&] {
    window().Hover(std::nullopt, std::nullopt);
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  };

  // A pinned row on alice's account reads her feed on its own, through the sign-in redirects, before any hover.
  NewTab pinned_init;
  pinned_init.url = "https://mail.google.com/mail/u/0/#inbox";
  pinned_init.title = "Inbox - alice@x.com - Gmail";
  const std::string pinned =
      model()
          .mutable_tree()
          .InsertTab(pinned_init, DropTarget::Pinned(space(), "", 0),
                     model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(base::test::RunUntil([&] { return alice_reads.load() >= 1; }));
  EXPECT_GE(signins.load(), 1);
  // Its card opens from that answer, alice's 2, with no read of its own on the hover.
  const int alice_before_hover = alice_reads.load();
  window().Hover(pinned, gfx::Rect(60, 200, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().IsPassiveVisible(2); }));
  EXPECT_EQ(alice_reads.load(), alice_before_hover);
  std::optional<base::DictValue> card = card_now(pinned);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  ASSERT_EQ(card->FindListByDottedPath("props.mailItems")->size(), 2u);
  EXPECT_EQ(*(*card->FindListByDottedPath("props.mailItems"))[0]
                 .GetDict()
                 .FindString("author"),
            "Alice friend 2");
  close();

  // A favorite, live on his Gmail page, still on its loading screen.
  NewTab ada_init;
  ada_init.url = gmail.GetURL("mail.google.com", "/mail/u/1/").spec();
  ada_init.title = "Gmail";
  const std::string ada =
      model()
          .mutable_tree()
          .InsertTab(ada_init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(window().ActivateRow(ada));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(ada)));
  EXPECT_EQ(Contents(ada)->GetTitle(), u"Gmail");
  ASSERT_TRUE(base::test::RunUntil([&] { return ada_reads.load() >= 1; }));
  window().Hover(ada, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().IsPassiveVisible(2); }));
  card = card_now(ada);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "mail");
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 7);
  const base::ListValue* items = card->FindListByDottedPath("props.mailItems");
  ASSERT_EQ(items->size(), 5u);
  EXPECT_EQ(*(*items)[0].GetDict().FindString("author"), "Sender 7");
  EXPECT_EQ(*(*items)[0].GetDict().FindString("title"), "Subject 7");
  EXPECT_EQ(*(*items)[4].GetDict().FindString("title"), "Subject 3");
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.width").value_or(0), kMailCardWidth + 16);
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0),
            6 + 30 + 5 * 44 + 6 + 16);

  // The inbox draws: the badge's count, 7, is the card's.
  ASSERT_TRUE(content::ExecJs(Contents(ada), "showInbox(7)"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return Contents(ada)->GetTitle() == u"Inbox (7) - ada@x.com - Gmail";
  }));
  card = card_now(ada);
  ASSERT_TRUE(card);
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 7);

  // New mail while the card is open: the page's count goes to 8, the feed is read again, and the open card redraws
  // with 8 and the new message on top, without another hover.
  ada_inbox = 8;
  ASSERT_TRUE(content::ExecJs(Contents(ada), "showInbox(8)"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> now = card_now(ada);
    if (!now || now->FindIntByDottedPath("props.unread") != 8 ||
        !now->FindStringByDottedPath("props.mailSource") ||
        *now->FindStringByDottedPath("props.mailSource") != "feed") {
      return false;
    }
    const base::ListValue* rows = now->FindListByDottedPath("props.mailItems");
    return rows && rows->size() == 5u &&
           *(*rows)[0].GetDict().FindString("title") == "Subject 8";
  }));
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  close();
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail freshness review: a Gmail favorite's dot draws its feed count only while that answer is fresh. A failed
// read (the network not up yet at relaunch) is re-read once it goes stale, and a stale ok answer is re-read, both
// through the recheck timer and without a hover or a wake, so the dot shows new mail and drops read mail on its own.
// A badge-off favorite never reads by itself: its hovered answer is drawn while fresh and dropped once stale. A fake
// feed server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailDotRereadsStaleAndFailedAnswers) {
  std::atomic<bool> offline = true;
  std::atomic<int> inbox_count = 3;
  std::atomic<int> requests = 0;
  std::atomic<int> quiet_requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* offline, std::atomic<int>* inbox,
         std::atomic<int>* requests, std::atomic<int>* quiet,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const std::string& url = request.relative_url;
        std::string account = "me@x.com";
        int count = *inbox;
        if (url == "/mail/u/4/feed/atom") {
          ++*quiet;
          account = "quiet@x.com";
          count = 2;
        } else if (url == "/mail/u/0/feed/atom") {
          ++*requests;
          if (*offline) {
            auto failed =
                std::make_unique<net::test_server::BasicHttpResponse>();
            failed->set_code(net::HTTP_SERVICE_UNAVAILABLE);
            return failed;
          }
        } else {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for ",
             account, "</title><fullcount>", base::NumberToString(count),
             "</fullcount></feed>"}));
        return response;
      },
      base::Unretained(&offline), base::Unretained(&inbox_count),
      base::Unretained(&requests), base::Unretained(&quiet_requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  int favorite = 0;
  auto insert = [&](int account, const std::string& title) {
    NewTab init;
    init.url = base::StrCat({"https://mail.google.com/mail/u/",
                             base::NumberToString(account), "/#inbox"});
    init.title = title;
    const std::string id =
        model()
            .mutable_tree()
            .InsertTab(init, DropTarget::Favorite(favorite++), model().NowMs())
            .value();
    model().Commit();
    return id;
  };
  auto mail_unread = [&](const std::string& row) {
    return window()
        .CurrentState()
        .FindDict("tabs")
        ->FindDict(row)
        ->Find("mailUnread")
        ->Clone();
  };
  // The minute passes: every answer is stale and the recheck armed for the soonest one runs.
  auto minute_later = [&] {
    ASSERT_TRUE(base::test::RunUntil([&] {
      std::ignore = window().CurrentState();
      return window().GmailRecheckArmedForTesting();
    }));
    window().ExpireGmailFeedForTesting();
    window().FireGmailRecheckForTesting();
  };

  // Relaunch before the network is up: the favorite's read fails, so no count, and a recheck is armed for it 5 seconds
  // on, not a minute: no read has answered yet.
  const std::string asleep = insert(0, "Inbox (3) - me@x.com - Gmail");
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return requests.load() == 1 && window().GmailRecheckArmedForTesting();
  }));
  EXPECT_TRUE(mail_unread(asleep).is_none());
  EXPECT_LE(window().GmailRecheckDelayForTesting(), kGmailFeedQuickRetry);

  // The network comes up; the favorite reads again by itself on that recheck, with no minute's wait.
  offline = false;
  ASSERT_TRUE(
      base::test::RunUntil([&] { return mail_unread(asleep).is_int(); }));
  EXPECT_EQ(mail_unread(asleep).GetInt(), 3);
  EXPECT_EQ(requests.load(), 2);

  // The mail is read on the phone: the stale answer is re-read and the dot drops, with no hover and no wake.
  inbox_count = 0;
  minute_later();
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::Value unread = mail_unread(asleep);
    return unread.is_int() && unread.GetInt() == 0;
  }));
  EXPECT_EQ(requests.load(), 3);
  EXPECT_FALSE(model().FindContents(asleep));
  EXPECT_FALSE(shell().IsPassiveVisible(2));

  // A badge-off favorite reads only when hovered; its answer is drawn while fresh and dropped once stale.
  const std::string quiet = insert(4, "Inbox (2) - quiet@x.com - Gmail");
  ASSERT_TRUE(model().SetUnreadBadgeShown(quiet, false));
  window().Hover(quiet, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return shell().IsPassiveVisible(2); }));
  EXPECT_EQ(mail_unread(quiet).GetInt(), 2);
  window().Hover(std::nullopt, std::nullopt);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  minute_later();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return mail_unread(quiet).is_none(); }));
  EXPECT_EQ(quiet_requests.load(), 1);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A background read that fails (no connection, a sign-in redirect) leaves the open Gmail card
// with its messages; it never turns into the title-count card under the pointer. A fake feed server stands in for
// Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsOpenGmailCardKeepsItsMailWhenAReadFails) {
  std::atomic<bool> offline = false;
  std::atomic<int> requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* offline, std::atomic<int>* requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*requests;
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (*offline) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        response->set_content_type("application/atom+xml");
        response->set_content(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
            "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
            "me@x.com</title><fullcount>1</fullcount><entry><title>Subject "
            "1</title><summary>s</summary><link rel=\"alternate\" "
            "href=\"https://mail.google.com/mail?message_id=1&amp;view=conv\" "
            "type=\"text/html\"/><modified>2026-11-10T08:00:00Z</modified>"
            "<issued>2026-11-10T08:00:00Z</issued><id>tag:mail,2004:1</id>"
            "<author><name>Sender 1</name><email>s@mail.test</email></author>"
            "</entry></feed>");
        return response;
      },
      base::Unretained(&offline), base::Unretained(&requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  NewTab init;
  init.url = "https://mail.google.com/mail/u/0/#inbox";
  init.title = "Inbox (1) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  auto mail_items = [&]() -> size_t {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        const base::ListValue* items =
            s.GetDict().FindListByDottedPath("props.mailItems");
        return items ? items->size() : 0;
      }
    }
    return 0;
  };
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] { return mail_items() == 1u; }));

  // The minute passes with the card open, and the read that follows fails.
  offline = true;
  const int before = requests.load();
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return window().GmailRecheckArmedForTesting();
  }));
  window().ExpireGmailFeedForTesting();
  window().FireGmailRecheckForTesting();
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return requests.load() > before;
  }));
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  EXPECT_EQ(mail_items(), 1u);
  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A failed read keeps the open card's mail only while the live title agrees with it. New
// mail moves the Gmail page's title count after the last good answer; the read that follows fails, so the card shows
// the title's count, as the row's tile dot does (GmailUnreadShown), instead of the older count and list.
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsOpenGmailCardTakesANewerTitleCountWhenAReadFails) {
  std::atomic<bool> failing = false;
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* failing, std::atomic<int>* reads,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/mail/u/0/") {
          response->set_content_type("text/html");
          response->set_content(
              "<!doctype html><title>Inbox (1) - me@x.com - Gmail</title>"
              "<script>function showInbox(n) {"
              "document.title = 'Inbox (' + n + ') - me@x.com - Gmail'; }"
              "</script>");
          return response;
        }
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*reads;
        if (*failing) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
            "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
            "me@x.com</title><fullcount>1</fullcount><entry><title>Subject "
            "1</title><summary>s</summary><link rel=\"alternate\" "
            "href=\"https://mail.google.com/mail?message_id=1&amp;view=conv\" "
            "type=\"text/html\"/><modified>2026-11-12T08:00:00Z</modified>"
            "<issued>2026-11-12T08:00:00Z</issued><id>tag:mail,2004:1</id>"
            "<author><name>Sender 1</name><email>s@mail.test</email></author>"
            "</entry></feed>");
        return response;
      },
      base::Unretained(&failing), base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };

  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (1) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  ASSERT_TRUE(base::test::RunUntil([&] { return reads.load() >= 1; }));
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> card = card_now(row);
    return card && card->FindIntByDottedPath("props.unread") == 1 &&
           card->FindListByDottedPath("props.mailItems") &&
           card->FindListByDottedPath("props.mailItems")->size() == 1u;
  }));

  // New mail: the title says 2, the read it starts fails, and the open card follows the title.
  failing = true;
  const int before = reads.load();
  ASSERT_TRUE(content::ExecJs(Contents(row), "showInbox(2)"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return reads.load() > before;
  }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> card = card_now(row);
    return card && card->FindIntByDottedPath("props.unread") == 2;
  }));
  const std::optional<base::DictValue> card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "title");
  EXPECT_TRUE(shell().IsPassiveVisible(2));

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A Gmail card that opens on a failed feed answer
// reads the feed again at once instead of waiting out the tile's retry. It shows the live title's count meanwhile and
// fills in with the messages when that read answers: the same card, never closed and opened again. The card drawing
// the failed answer to the read it asked for reads nothing more, and each new hover reads once. A fake Gmail page and
// feed stand in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsGmailCardOpeningOnAFailedReadFillsIn) {
  std::atomic<bool> failing = true;
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* failing, std::atomic<int>* reads,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/mail/u/0/") {
          response->set_content_type("text/html");
          response->set_content(
              "<!doctype html><title>Inbox (2) - me@x.com - Gmail</title>");
          return response;
        }
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*reads;
        if (*failing) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
            "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
            "me@x.com</title><fullcount>2</fullcount><entry><title>Subject "
            "1</title><summary>s</summary><link rel=\"alternate\" "
            "href=\"https://mail.google.com/mail?message_id=1&amp;view=conv\" "
            "type=\"text/html\"/><modified>2026-11-17T08:00:00Z</modified>"
            "<issued>2026-11-17T08:00:00Z</issued><id>tag:mail,2004:1</id>"
            "<author><name>Sender 1</name><email>s@mail.test</email></author>"
            "</entry></feed>");
        return response;
      },
      base::Unretained(&failing), base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto close = [&] {
    window().Hover(std::nullopt, std::nullopt);
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  };

  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (2) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  // Its badge off, the favorite reads its feed only for its card.
  ASSERT_TRUE(model().SetUnreadBadgeShown(row, false));
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));

  // The feed fails: the card shows the live title's count.
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> card = card_now(row);
    return card && card->FindIntByDottedPath("props.unread") == 2;
  }));
  std::optional<base::DictValue> card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "title");
  close();
  ASSERT_GE(reads.load(), 1);

  // Hovered again at once, the card draws the title's count and reads once more; that failed answer asks for no other.
  int before = reads.load();
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "title");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return reads.load() == before + 1 &&
           !window().GmailFeedReadingForTesting();
  }));
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(reads.load(), before + 1);
  close();

  // The feed answers again: the card opens at once on the title's count with a read under way, then the same card fills
  // in with the message.
  failing = false;
  before = reads.load();
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "title");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  const std::string instance = *card->FindString("instanceId");
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> now = card_now(row);
    const base::ListValue* items =
        now ? now->FindListByDottedPath("props.mailItems") : nullptr;
    return items && items->size() == 1u;
  }));
  card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  EXPECT_EQ(*card->FindString("instanceId"), instance);
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  EXPECT_EQ(reads.load(), before + 1);

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A sleeping favorite hovered right after a failed read reads the feed again for its
// card, and when that read fails too the title pill stays open and fills in with the mail on the next ok answer,
// whichever read gave it: here the tile's own retry, not the hover's. The same card, never closed and opened again. A
// fake feed stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsGmailSleepingCardFillsInFromTheTilesOwnRead) {
  std::atomic<bool> failing = true;
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* failing, std::atomic<int>* reads,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*reads;
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (*failing) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        std::string entries;
        for (int i = 1; i <= 2; ++i) {
          const std::string n = base::NumberToString(i);
          entries += base::StrCat(
              {"<entry><title>Subject ", n,
               "</title><summary>s</summary><link rel=\"alternate\" "
               "href=\"https://mail.google.com/mail?message_id=",
               n,
               "&amp;view=conv\" type=\"text/html\"/>"
               "<modified>2026-11-17T08:00:0",
               n, "Z</modified><issued>2026-11-17T08:00:0", n,
               "Z</issued><id>tag:mail,2004:", n,
               "</id><author><name>Sender ", n,
               "</name><email>s@mail.test</email></author></entry>"});
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
             "me@x.com</title><fullcount>2</fullcount>",
             entries, "</feed>"}));
        return response;
      },
      base::Unretained(&failing), base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };

  // Asleep: the row is never activated, so it has no page and no title count. Its launch read fails.
  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (2) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_FALSE(Contents(row));
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return reads.load() >= 1 && !window().GmailFeedReadingForTesting();
  }));

  // Hovered right after it failed: the hover reads again, that read fails too, and the card is the title pill.
  const int failed = reads.load();
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] { return card_now(row).has_value(); }));
  EXPECT_GT(reads.load(), failed);
  std::optional<base::DictValue> card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  const std::string instance = *card->FindString("instanceId");

  // Gmail answers the tile's next read, which the hover never asked for: the open pill lists the mail.
  failing = false;
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return window().GmailRecheckArmedForTesting();
  }));
  window().ExpireGmailFeedForTesting();
  window().FireGmailRecheckForTesting();
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> now = card_now(row);
    const base::ListValue* items =
        now ? now->FindListByDottedPath("props.mailItems") : nullptr;
    return items && items->size() == 2u;
  }));
  card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "mail");
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  EXPECT_EQ(*card->FindString("instanceId"), instance);
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  EXPECT_FALSE(model().FindContents(row));

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Hovers during an outage each read the feed, and those failures stay out of the tile's backoff. Three
// failed hovers used to push the tile's next retry from 5 s to 40 s, and the open pill waited that long after Gmail came
// back. With real clocks the tile's quick retry still fills it in. A fake feed stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsGmailFailedHoversLeaveTheTilesRetryOnSchedule) {
  base::test::ScopedRunLoopTimeout wait(FROM_HERE, base::Seconds(40));
  std::atomic<bool> failing = true;
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* failing, std::atomic<int>* reads,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*reads;
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (*failing) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
            "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
            "me@x.com</title><fullcount>1</fullcount><entry><title>Subject 1"
            "</title><summary>s</summary><link rel=\"alternate\" "
            "href=\"https://mail.google.com/mail?message_id=1&amp;view=conv\" "
            "type=\"text/html\"/><modified>2026-11-17T08:00:01Z</modified>"
            "<issued>2026-11-17T08:00:01Z</issued><id>tag:mail,2004:1</id>"
            "<author><name>Sender 1</name><email>s@mail.test</email></author>"
            "</entry></feed>");
        return response;
      },
      base::Unretained(&failing), base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };

  // The relaunch: the favorite comes back asleep and its first read fails.
  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (1) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_FALSE(Contents(row));
  const std::optional<GURL> feed = GmailFeedUrl(init.url);
  ASSERT_TRUE(feed);
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return reads.load() >= 1 && !window().GmailFeedReadingForTesting();
  }));
  ASSERT_EQ(window().GmailFeedMissesForTesting(*feed), 1);

  // Three hovers, each reading the feed and failing. Only the tile's own retry may count, if a slow run reaches it.
  for (int hover = 0; hover < 3; ++hover) {
    const int before = reads.load();
    window().Hover(row, gfx::Rect(60, 130, 0, 0));
    ASSERT_TRUE(base::test::RunUntil([&] { return card_now(row).has_value(); }));
    EXPECT_GT(reads.load(), before);
    if (hover < 2) {
      window().Hover(std::nullopt, std::nullopt);
      ASSERT_TRUE(
          base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
    }
  }
  EXPECT_GE(reads.load(), 4);
  EXPECT_LE(window().GmailFeedMissesForTesting(*feed), 2);

  // Gmail is back and the pointer stays on the pill: the tile's own retry, 5 s after the launch read, lists the mail.
  failing = false;
  const base::ElapsedTimer since_recovery;
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> now = card_now(row);
    const base::ListValue* items =
        now ? now->FindListByDottedPath("props.mailItems") : nullptr;
    return items && items->size() == 1u;
  }));
  EXPECT_LT(since_recovery.Elapsed(), base::Seconds(25));
  EXPECT_EQ(window().GmailFeedMissesForTesting(*feed), 0);

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Rio relaunches, the feed fails once, and a sleeping favorite is hovered
// within 0.6 s of that failure. With real clocks and one hover, the hover reads the feed again and the card lists the
// mail, without waking the row. A fake feed stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsGmailSleepingCardHoveredRightAfterAFailedLaunchReadListsTheMail) {
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* reads, const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        // Only the first read fails.
        if (++*reads == 1) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        std::string entries;
        for (int i = 1; i <= 2; ++i) {
          const std::string n = base::NumberToString(i);
          entries += base::StrCat(
              {"<entry><title>Subject ", n,
               "</title><summary>s</summary><link rel=\"alternate\" "
               "href=\"https://mail.google.com/mail?message_id=",
               n,
               "&amp;view=conv\" type=\"text/html\"/>"
               "<modified>2026-11-17T08:00:0",
               n, "Z</modified><issued>2026-11-17T08:00:0", n,
               "Z</issued><id>tag:mail,2004:", n,
               "</id><author><name>Sender ", n,
               "</name><email>s@mail.test</email></author></entry>"});
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
             "me@x.com</title><fullcount>2</fullcount>",
             entries, "</feed>"}));
        return response;
      },
      base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };

  // The relaunch: the favorite comes back asleep, with no page and no title count, and its first read fails.
  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (2) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_FALSE(Contents(row));
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return reads.load() == 1 && !window().GmailFeedReadingForTesting();
  }));

  // Hovered once, right after the failure: that hover itself asks for the read, it does not wait for the tile's retry.
  const base::ElapsedTimer since_failure;
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  EXPECT_LT(since_failure.Elapsed(), base::Milliseconds(600));
  EXPECT_TRUE(window().GmailFeedReadingForTesting());

  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> now = card_now(row);
    const base::ListValue* items =
        now ? now->FindListByDottedPath("props.mailItems") : nullptr;
    return items && items->size() == 2u;
  }));
  const std::optional<base::DictValue> card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "mail");
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  EXPECT_EQ(reads.load(), 2);
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  EXPECT_FALSE(model().FindContents(row));

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// The favorite's first feed read fails as Rio relaunches, then Gmail answers. With real
// clocks and no test clock push, a card opened on that failed read fills in with the list by itself within seconds
// (the quick retry), on the same card, and the next hover lists the mail at once. A fake Gmail page and feed stand in
// for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsGmailCardAfterAFailedLaunchReadListsTheMailInSeconds) {
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* reads, const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/mail/u/0/") {
          response->set_content_type("text/html");
          response->set_content(
              "<!doctype html><title>Inbox (2) - me@x.com - Gmail</title>");
          return response;
        }
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        // Only the first read fails.
        if (++*reads == 1) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        std::string entries;
        for (int i = 1; i <= 2; ++i) {
          const std::string n = base::NumberToString(i);
          entries += base::StrCat(
              {"<entry><title>Subject ", n,
               "</title><summary>s</summary><link rel=\"alternate\" "
               "href=\"https://mail.google.com/mail?message_id=",
               n,
               "&amp;view=conv\" type=\"text/html\"/>"
               "<modified>2026-11-17T08:00:0",
               n, "Z</modified><issued>2026-11-17T08:00:0", n,
               "Z</issued><id>tag:mail,2004:", n,
               "</id><author><name>Sender ", n,
               "</name><email>s@mail.test</email></author></entry>"});
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
             "me@x.com</title><fullcount>2</fullcount>",
             entries, "</feed>"}));
        return response;
      },
      base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());
  base::test::ScopedRunLoopTimeout wait(FROM_HERE, base::Seconds(40));

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto listed = [&](const std::string& row) {
    const std::optional<base::DictValue> card = card_now(row);
    const base::ListValue* items =
        card ? card->FindListByDottedPath("props.mailItems") : nullptr;
    return items ? items->size() : size_t{0};
  };

  // The relaunch: the favorite, badge on, reads its feed as it comes back, and that read fails.
  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (2) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return reads.load() >= 1;
  }));

  // Hovered right after it failed: the card shows the live title's count, then lists the mail by itself.
  const base::ElapsedTimer opened;
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] { return card_now(row).has_value(); }));
  std::optional<base::DictValue> card = card_now(row);
  const std::string instance = *card->FindString("instanceId");
  if (reads.load() == 1) {
    EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "title");
    EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  }
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return listed(row) == 2u;
  }));
  EXPECT_LT(opened.Elapsed(), base::Seconds(15));
  card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(*card->FindString("instanceId"), instance);
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  EXPECT_GE(reads.load(), 2);

  // The next hover lists the mail at once.
  window().Hover(std::nullopt, std::nullopt);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  EXPECT_EQ(listed(row), 2u);

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// After a failed read, the open card's other redraws keep its last good mail too. The Gmail
// page's title changes without changing the inbox count (a chat notification), the tab change redraws the card
// (OnTabChangedAt()), and the card still lists the mail rather than collapse to the title's count under the pointer.
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsOpenGmailCardKeepsItsMailThroughATitleChangeAfterAFailedRead) {
  std::atomic<bool> failing = false;
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* failing, std::atomic<int>* reads,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/mail/u/0/") {
          response->set_content_type("text/html");
          response->set_content(
              "<!doctype html><title>Inbox (1) - me@x.com - Gmail</title>"
              "<script>function showInbox(n) {"
              "document.title = 'Inbox (' + n + ') - me@x.com - Gmail'; }"
              "function notify() { document.title = 'Sender 1 says hi'; }"
              "</script>");
          return response;
        }
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*reads;
        if (*failing) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        response->set_content_type("application/atom+xml; charset=UTF-8");
        response->set_content(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
            "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
            "me@x.com</title><fullcount>1</fullcount><entry><title>Subject "
            "1</title><summary>s</summary><link rel=\"alternate\" "
            "href=\"https://mail.google.com/mail?message_id=1&amp;view=conv\" "
            "type=\"text/html\"/><modified>2026-11-12T08:00:00Z</modified>"
            "<issued>2026-11-12T08:00:00Z</issued><id>tag:mail,2004:1</id>"
            "<author><name>Sender 1</name><email>s@mail.test</email></author>"
            "</entry></feed>");
        return response;
      },
      base::Unretained(&failing), base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };

  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (1) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  ASSERT_TRUE(base::test::RunUntil([&] { return reads.load() >= 1; }));
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::DictValue> card = card_now(row);
    return card && card->FindIntByDottedPath("props.unread") == 1 &&
           card->FindListByDottedPath("props.mailItems") &&
           card->FindListByDottedPath("props.mailItems")->size() == 1u;
  }));

  // The minute passes with the card open, and the read that follows fails: the card keeps its mail.
  failing = true;
  const int before = reads.load();
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return window().GmailRecheckArmedForTesting();
  }));
  window().ExpireGmailFeedForTesting();
  window().FireGmailRecheckForTesting();
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return reads.load() > before;
  }));
  content::RunAllTasksUntilIdle();

  // A chat notification retitles the page with no inbox count; the last count (1) stands and the card keeps its list.
  ASSERT_TRUE(content::ExecJs(Contents(row), "notify()"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return Contents(row)->GetTitle() == u"Sender 1 says hi"; }));
  content::RunAllTasksUntilIdle();
  const std::optional<base::DictValue> card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 1);
  ASSERT_TRUE(card->FindListByDottedPath("props.mailItems"));
  EXPECT_EQ(card->FindListByDottedPath("props.mailItems")->size(), 1u);
  EXPECT_NE(*card->FindStringByDottedPath("props.mailSource"), "title");
  EXPECT_TRUE(shell().IsPassiveVisible(2));

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A feed that never answered gives the open card nothing to keep. An asleep Gmail favorite
// (no title count) whose every read fails shows the plain card; hovering it again while that card is open never turns
// it into a "0 unread" mail card drawn from the feed.
IN_PROC_BROWSER_TEST_F(CluTabsGmailLikeBrowserTest,
                       CluTabsOpenGmailCardShowsNoFeedMailWhenNoReadEverAnswered) {
  std::atomic<int> reads = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* reads, const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*reads;
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
        return response;
      },
      base::Unretained(&reads)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  auto card_now = [&](const std::string& row) -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };

  // Asleep: the row is never activated, so it has no page and no title count.
  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_FALSE(Contents(row));
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return reads.load() >= 1 && card_now(row).has_value();
  }));
  content::RunAllTasksUntilIdle();
  std::optional<base::DictValue> card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_NE(*card->FindStringByDottedPath("props.kind"), "mail");

  // The pointer comes back while the card is open (hoverEnter holds it and sends tabs.hover again).
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  content::RunAllTasksUntilIdle();
  card = card_now(row);
  ASSERT_TRUE(card);
  EXPECT_NE(*card->FindStringByDottedPath("props.kind"), "mail");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));

  window().Hover(std::nullopt, std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A window a cross-profile switch hid opens no card, even when a row's hover timer runs out
// after the switch (tabs.hover arrives late).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsHiddenWindowOpensNoHoverCard) {
  NewTab init;
  init.url = "https://example.test/a";
  init.title = "A";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Pinned(space(), "", 0), model().NowMs())
          .value();
  model().Commit();
  window().SetHiddenBySwitch(true);
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(shell().IsPassiveVisible(2));
  window().SetHiddenBySwitch(false);
  window().Hover(row, gfx::Rect(60, 130, 0, 0));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return shell().IsPassiveVisible(2); }));
  window().Hover(std::nullopt, std::nullopt);
}

// Gmail dot review: a favorite whose feed starts failing after it answered (an account signed out) re-reads it a
// minute after the first failure, then two minutes, doubling up to 30, and an ok answer starts the wait over at a
// minute. Before any ok answer the first failures re-read within seconds instead
// (CluTabsGmailDotRereadsStaleAndFailedAnswers). A fake feed server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailDotBacksOffAFailingFeed) {
  std::atomic<bool> offline = false;
  std::atomic<int> requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* offline, std::atomic<int>* requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*requests;
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (*offline) {
          response->set_code(net::HTTP_SERVICE_UNAVAILABLE);
          return response;
        }
        response->set_content_type("application/atom+xml");
        response->set_content(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
            "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
            "me@x.com</title><fullcount>3</fullcount></feed>");
        return response;
      },
      base::Unretained(&offline), base::Unretained(&requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  NewTab init;
  init.url = "https://mail.google.com/mail/u/0/#inbox";
  init.title = "Inbox (3) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  auto mail_unread = [&] {
    return window()
        .CurrentState()
        .FindDict("tabs")
        ->FindDict(row)
        ->Find("mailUnread")
        ->Clone();
  };
  // The answer to read `count` has come back: a recheck is armed only once no read runs.
  auto answered = [&](int count) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      std::ignore = window().CurrentState();
      return requests.load() == count && window().GmailRecheckArmedForTesting();
    }));
  };
  // A minute passes and the recheck runs. A read it starts leaves no recheck armed while it runs.
  auto minute_later = [&] {
    window().ExpireGmailFeedForTesting();
    window().FireGmailRecheckForTesting();
    std::ignore = window().CurrentState();
  };

  answered(1);
  ASSERT_TRUE(base::test::RunUntil([&] { return mail_unread().is_int(); }));
  offline = true;
  minute_later();
  answered(2);
  EXPECT_TRUE(mail_unread().is_none());
  // One failure: re-read a minute later.
  minute_later();
  answered(3);
  // Two failures in a row: a minute is not enough, the read waits for the second.
  minute_later();
  EXPECT_TRUE(window().GmailRecheckArmedForTesting());
  EXPECT_EQ(requests.load(), 3);
  offline = false;
  minute_later();
  ASSERT_TRUE(base::test::RunUntil([&] { return mail_unread().is_int(); }));
  EXPECT_EQ(mail_unread().GetInt(), 3);
  answered(4);

  // The ok answer starts the wait over: the next failure is re-read a minute later.
  offline = true;
  minute_later();
  answered(5);
  EXPECT_TRUE(mail_unread().is_none());
  minute_later();
  answered(6);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail newest-wins review: a read that fails on the connection (here it times out, the server never answering) is
// retried on the minute however many fail in a row, never on the HTTP backoff, and once the network is back the
// favorite reads at once, without waiting out its minute. A fake feed server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailDotRetriesConnectionErrorsWhenOnline) {
  std::atomic<bool> offline = true;
  std::atomic<int> requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* offline, std::atomic<int>* requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          return nullptr;
        }
        ++*requests;
        if (*offline) {
          // No answer at all: the read times out, as with the connection down.
          return std::make_unique<net::test_server::HungResponse>();
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("application/atom+xml");
        response->set_content(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
            "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
            "me@x.com</title><fullcount>3</fullcount></feed>");
        return response;
      },
      base::Unretained(&offline), base::Unretained(&requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  NewTab init;
  init.url = "https://mail.google.com/mail/u/0/#inbox";
  init.title = "Inbox (3) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  auto mail_unread = [&] {
    return window()
        .CurrentState()
        .FindDict("tabs")
        ->FindDict(row)
        ->Find("mailUnread")
        ->Clone();
  };
  auto answered = [&](int count) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      std::ignore = window().CurrentState();
      return requests.load() == count && window().GmailRecheckArmedForTesting();
    }));
  };

  // Five connection failures in a row: each is re-read within a minute, where Gmail's own failures would wait 16.
  for (int read = 1; read <= 5; ++read) {
    answered(read);
    EXPECT_TRUE(mail_unread().is_none());
    EXPECT_LE(window().GmailRecheckDelayForTesting(), base::Seconds(60))
        << read;
    if (read < 5) {
      window().ExpireGmailFeedForTesting();
      window().FireGmailRecheckForTesting();
    }
  }

  // The network comes back: the favorite reads now, with its minute still to run.
  offline = false;
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  ASSERT_TRUE(base::test::RunUntil([&] { return mail_unread().is_int(); }));
  EXPECT_EQ(mail_unread().GetInt(), 3);
  EXPECT_EQ(requests.load(), 6);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail newest-wins review: a live Gmail row's tile dot and card share one rule, the newer of the feed's answer and
// the live page's own title count, in any language. A title that changes after the feed answered and disagrees asks
// the feed again at once, without a hover or a stale answer, and the new answer decides both; one disagreement asks
// once, never on every snapshot. A fake Gmail page and feed stand in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailNewerTitleAsksTheFeedAgain) {
  std::atomic<int> inbox_count = 1;
  std::atomic<int> requests = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.SetSSLConfig(HttpsCertFor({"mail.google.com"}));
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* inbox, std::atomic<int>* requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url != "/mail/u/0/feed/atom") {
          response->set_content_type("text/html");
          response->set_content("<title>Gmail</title>");
          return response;
        }
        ++*requests;
        const int count = *inbox;
        std::string entries;
        for (int i = 0; i < count; ++i) {
          entries += base::StrCat(
              {"<entry><title>Subject ", base::NumberToString(i),
               "</title><issued>2026-11-10T12:0", base::NumberToString(i),
               ":00Z</issued><author><name>Sender</name></author></entry>"});
        }
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
             "me@x.com</title><fullcount>",
             base::NumberToString(count), "</fullcount>", entries, "</feed>"}));
        return response;
      },
      base::Unretained(&inbox_count), base::Unretained(&requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  base::expected<std::string, std::string> created = window().CreateRow(
      gmail.GetURL("mail.google.com", "/mail/u/0/"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(created.has_value());
  const std::string row = created.value();
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  auto tab = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  auto set_title = [&](const std::string& title) {
    ASSERT_TRUE(content::ExecJs(Contents(row),
                                "document.title = '" + title + "'"));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return Contents(row)->GetTitle() == base::UTF8ToUTF16(title);
    }));
  };
  auto card = [&]() -> std::optional<base::DictValue> {
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    if (!base::test::RunUntil([&] { return shell().IsPassiveVisible(2); })) {
      return std::nullopt;
    }
    std::optional<base::DictValue> found;
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        found = s.GetDict().Clone();
      }
    }
    window().Hover(std::nullopt, std::nullopt);
    EXPECT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
    return found;
  };

  // The inbox title and the feed agree on 1: the feed decides, its message listed.
  set_title("Inbox (1) - me@x.com - Gmail");
  std::optional<base::DictValue> shown = card();
  ASSERT_TRUE(shown);
  EXPECT_EQ(*shown->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(shown->FindIntByDottedPath("props.unread"), 1);
  EXPECT_EQ(shown->FindListByDottedPath("props.mailItems")->size(), 1u);
  EXPECT_EQ(tab().FindInt("mailUnread"), 1);
  EXPECT_EQ(tab().FindInt("titleUnread"), 1);
  const int after_first = requests.load();

  // The message is read in the page: the newer title says 0, the feed is asked again at once and agrees.
  inbox_count = 0;
  set_title("Inbox - me@x.com - Gmail");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return requests.load() == after_first + 1 &&
           tab().FindInt("mailUnread") == 0;
  }));
  EXPECT_EQ(tab().FindInt("titleUnread"), 0);
  shown = card();
  ASSERT_TRUE(shown);
  EXPECT_EQ(*shown->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(shown->FindIntByDottedPath("props.unread"), 0);

  // New mail arrives in another language's inbox title: the feed is asked again and both show 2.
  inbox_count = 2;
  set_title("Posteingang (2) - me@x.com - Gmail");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return requests.load() == after_first + 2 &&
           tab().FindInt("mailUnread") == 2;
  }));
  EXPECT_EQ(tab().FindInt("titleUnread"), 2);

  // A title that keeps disagreeing asks once: the feed's newer 2 decides the card, and no snapshot reads again.
  set_title("Recibidos (5) - me@x.com - Gmail");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return requests.load() == after_first + 3 && tab().FindInt("titleUnread") == 5;
  }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::DictValue t = tab();
    return t.FindDouble("mailAt") && t.FindDouble("titleAt") &&
           *t.FindDouble("mailAt") > *t.FindDouble("titleAt");
  }));
  shown = card();
  ASSERT_TRUE(shown);
  EXPECT_EQ(*shown->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(shown->FindIntByDottedPath("props.unread"), 2);
  for (int i = 0; i < 5; ++i) {
    std::ignore = window().CurrentState();
  }
  EXPECT_EQ(requests.load(), after_first + 3);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail newest-wins review: a Gmail favorite off its pinned URL shows its stored title, but its dot and its card both
// read the live page's own title count. With no feed answer (the feed fails), a live title that says nothing unread
// leaves the dot dark and the card plain however many the stored title says, and a live count shows on both. A fake
// Gmail page stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailOffPinnedRowReadsTheLiveTitle) {
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.SetSSLConfig(HttpsCertFor({"mail.google.com"}));
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/mail/u/0/feed/atom") {
          response->set_code(net::HTTP_UNAUTHORIZED);
          return response;
        }
        // The pinned inbox says 4 unread, so the row keeps that title once it leaves.
        response->set_content_type("text/html");
        response->set_content(request.relative_url == "/mail/u/0/"
                                  ? "<title>Inbox (4) - me@x.com - Gmail</title>"
                                  : "<title>Gmail</title>");
        return response;
      }));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  NewTab init;
  init.url = gmail.GetURL("mail.google.com", "/mail/u/0/").spec();
  init.title = "Inbox (4) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(window().ActivateRow(row));
  ASSERT_TRUE(base::test::RunUntil([&] { return Contents(row) != nullptr; }));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  ASSERT_TRUE(content::NavigateToURL(
      Contents(row), gmail.GetURL("mail.google.com", "/mail/u/0/?ogbl")));
  auto tab = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  auto set_title = [&](const std::string& title) {
    ASSERT_TRUE(content::ExecJs(Contents(row),
                                "document.title = '" + title + "'"));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return Contents(row)->GetTitle() == base::UTF8ToUTF16(title);
    }));
  };
  auto card = [&]() -> std::optional<base::DictValue> {
    window().Hover(row, gfx::Rect(60, 130, 0, 0));
    if (!base::test::RunUntil([&] { return shell().IsPassiveVisible(2); })) {
      return std::nullopt;
    }
    std::optional<base::DictValue> found;
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        found = s.GetDict().Clone();
      }
    }
    window().Hover(std::nullopt, std::nullopt);
    EXPECT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
    return found;
  };

  set_title("Inbox - me@x.com - Gmail");
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::DictValue t = tab();
    return t.FindBool("offPinned") == true && t.FindInt("titleUnread") == 0;
  }));
  // The row shows the stored title; the dot's count is the live one, and the feed has no answer.
  EXPECT_EQ(*tab().FindString("title"), "Inbox (4) - me@x.com - Gmail");
  EXPECT_TRUE(tab().Find("mailUnread")->is_none());
  std::optional<base::DictValue> shown = card();
  ASSERT_TRUE(shown);
  EXPECT_EQ(*shown->FindStringByDottedPath("props.kind"), "title");

  set_title("Inbox (6) - me@x.com - Gmail");
  ASSERT_TRUE(
      base::test::RunUntil([&] { return tab().FindInt("titleUnread") == 6; }));
  shown = card();
  ASSERT_TRUE(shown);
  EXPECT_EQ(*shown->FindStringByDottedPath("props.kind"), "mail");
  EXPECT_EQ(*shown->FindStringByDottedPath("props.mailSource"), "title");
  EXPECT_EQ(shown->FindIntByDottedPath("props.unread"), 6);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail previews pass 5: a Gmail page's title is counted only on its account's inbox view, in any language and under
// any product name after the address (a Workspace brand), with any digit grouping. A message, search, label or
// settings view (whose title carries its own text and its own "(N)") says nothing, so the inbox count stands, and the
// count's time moves only when the count changes, never when an interim title comes and goes. A fake Gmail page
// stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailTitleCountsOnlyTheInbox) {
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.SetSSLConfig(HttpsCertFor({"mail.google.com"}));
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/mail/u/0/feed/atom") {
          response->set_code(net::HTTP_UNAUTHORIZED);
          return response;
        }
        response->set_content_type("text/html");
        response->set_content("<title>Gmail</title>");
        return response;
      }));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  base::expected<std::string, std::string> created = window().CreateRow(
      gmail.GetURL("mail.google.com", "/mail/u/0/"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(created.has_value());
  const std::string row = created.value();
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  auto tab = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  // Moves the page to `hash` and titles it `title`, as Gmail does between its views.
  auto show = [&](const std::string& hash, const std::string& title) {
    ASSERT_TRUE(content::ExecJs(
        Contents(row), content::JsReplace("location.hash = $1; "
                                          "document.title = $2",
                                          hash, title)));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return Contents(row)->GetTitle() == base::UTF8ToUTF16(title) &&
             Contents(row)->GetLastCommittedURL().ref() == hash;
    }));
  };
  auto settled = [&](std::optional<int> count) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      const base::DictValue t = tab();
      return count ? t.FindInt("titleUnread") == count
                   : t.Find("titleUnread")->is_none();
    }));
  };
  auto title_at = [&] { return tab().FindDouble("titleAt").value_or(-1); };

  // The inbox in French, grouped with a narrow no-break space, under a Workspace brand.
  show("inbox",
       "Bo\xC3\xAEte de r\xC3\xA9" "ception (1\xE2\x80\xAF" "234) - "
       "moi@acme.com - Acme Mail");
  settled(1234);
  const double first_at = title_at();
  EXPECT_GT(first_at, 0);

  // A message, a search, a label and settings carry their own titles and say nothing: the inbox count stands, and so
  // does its time.
  show("inbox/FMfcgzQXJGmv", "Lunch - moi@acme.com - Acme Mail");
  show("inbox/FMfcgzQXJGmw", "Invoice (2) - moi@acme.com - Acme Mail");
  show("search/invoice", "Search results - moi@acme.com - Acme Mail");
  show("label/Work", "Work (7) - moi@acme.com - Acme Mail");
  show("settings/general", "Settings - moi@acme.com - Acme Mail");
  for (int i = 0; i < 3; ++i) {
    EXPECT_EQ(tab().FindInt("titleUnread"), 1234);
  }
  EXPECT_EQ(title_at(), first_at);

  // Back on the inbox with the same count, after an interim title: the count's time does not move.
  show("inbox", "Gmail");
  show("inbox",
       "Bo\xC3\xAEte de r\xC3\xA9" "ception (1\xE2\x80\xAF" "234) - "
       "moi@acme.com - Acme Mail");
  for (int i = 0; i < 3; ++i) {
    EXPECT_EQ(tab().FindInt("titleUnread"), 1234);
  }
  EXPECT_EQ(title_at(), first_at);

  // A new count on the inbox moves it, with an apostrophe or a space between the digit groups.
  show("", "Posteingang (1'235) - moi@acme.com - Acme Mail");
  settled(1235);
  EXPECT_GT(title_at(), first_at);
  show("inbox", "Inbox (1 236) - moi@acme.com - Gmail");
  settled(1236);
  show("inbox", "Inbox - moi@acme.com - Gmail");
  settled(0);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail previews pass 6: a view addressed by the query on the account's root (the full-window compose, a message link,
// a search) is not the inbox, so its title says nothing and the inbox count stands; harmless parameters ("?ogbl",
// "?tab=rm") still read as the inbox. A fake Gmail page stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailQueryViewsAreNotTheInbox) {
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.SetSSLConfig(HttpsCertFor({"mail.google.com"}));
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (base::EndsWith(request.GetURL().path(), "/feed/atom")) {
          response->set_code(net::HTTP_UNAUTHORIZED);
          return response;
        }
        response->set_content_type("text/html");
        response->set_content("<title>Gmail</title>");
        return response;
      }));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  base::expected<std::string, std::string> created = window().CreateRow(
      gmail.GetURL("mail.google.com", "/mail/u/0/"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(created.has_value());
  const std::string row = created.value();
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  auto tab = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  // Moves the page to `path` in place and titles it `title`.
  auto show = [&](const std::string& path, const std::string& title) {
    ASSERT_TRUE(content::ExecJs(
        Contents(row),
        content::JsReplace("history.pushState(null, '', $1); "
                           "document.title = $2",
                           path, title)));
    const GURL url = gmail.GetURL("mail.google.com", path);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return Contents(row)->GetTitle() == base::UTF8ToUTF16(title) &&
             Contents(row)->GetLastCommittedURL() == url;
    }));
  };
  auto settled = [&](int count) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return tab().FindInt("titleUnread") == count; }));
  };

  show("/mail/u/0/#inbox", "Inbox (5) - me@x.com - Gmail");
  settled(5);
  const double first_at = tab().FindDouble("titleAt").value_or(-1);
  EXPECT_GT(first_at, 0);

  // The compose window without a "(", a message link and a search with their own "(N)": the 5 stands, and its time.
  show("/mail/u/0/?view=cm&fs=1&to=x@y.com", "Compose Mail - me@x.com - Gmail");
  show("/mail?account_id=me@x.com&message_id=abc&view=conv",
       "Invoice (2) - me@x.com - Gmail");
  show("/mail/u/0/?search=inbox", "Results (3) - me@x.com - Gmail");
  for (int i = 0; i < 3; ++i) {
    EXPECT_EQ(tab().FindInt("titleUnread"), 5);
  }
  EXPECT_EQ(tab().FindDouble("titleAt").value_or(-1), first_at);

  // The inbox with harmless parameters counts.
  show("/mail/u/0/?tab=rm&ogbl#inbox", "Inbox (6) - me@x.com - Gmail");
  settled(6);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail previews pass 6: the inbox count stands only on the account it was read on. A row that moves in place to
// another account (another address in its title or another /u/<selector>) drops it until that account's own inbox
// title counts; a view on the same account keeps it. A fake Gmail page stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailTitleCountDropsOnAnotherAccount) {
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.SetSSLConfig(HttpsCertFor({"mail.google.com"}));
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (base::EndsWith(request.GetURL().path(), "/feed/atom")) {
          response->set_code(net::HTTP_UNAUTHORIZED);
          return response;
        }
        response->set_content_type("text/html");
        response->set_content("<title>Gmail</title>");
        return response;
      }));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  base::expected<std::string, std::string> created = window().CreateRow(
      gmail.GetURL("mail.google.com", "/mail/u/0/"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(created.has_value());
  const std::string row = created.value();
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  auto tab = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  auto show = [&](const std::string& path, const std::string& title) {
    ASSERT_TRUE(content::ExecJs(
        Contents(row),
        content::JsReplace("history.pushState(null, '', $1); "
                           "document.title = $2",
                           path, title)));
    const GURL url = gmail.GetURL("mail.google.com", path);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return Contents(row)->GetTitle() == base::UTF8ToUTF16(title) &&
             Contents(row)->GetLastCommittedURL() == url;
    }));
  };
  auto settled = [&](std::optional<int> count) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      const base::DictValue t = tab();
      return count ? t.FindInt("titleUnread") == count
                   : t.Find("titleUnread")->is_none();
    }));
  };

  show("/mail/u/0/#inbox", "Inbox (12) - alice@x.com - Gmail");
  settled(12);
  // Bob's message on account 1 says nothing of his inbox, and alice's 12 is not his.
  show("/mail/u/1/#inbox/FMfcgzQXJGmv", "Lunch - bob@x.com - Gmail");
  settled(std::nullopt);
  show("/mail/u/1/#inbox", "Inbox (3) - bob@x.com - Gmail");
  settled(3);
  // A message on the same account keeps the count.
  show("/mail/u/1/#inbox/FMfcgzQXJGmw", "Invoice (2) - bob@x.com - Gmail");
  for (int i = 0; i < 3; ++i) {
    EXPECT_EQ(tab().FindInt("titleUnread"), 3);
  }
  // Another selector drops it even before the title names an address.
  show("/mail/u/2/#inbox/FMfcgzQXJGmx", "Gmail");
  settled(std::nullopt);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail previews pass 5: a feed answer counts from when its read was sent. A title that changes while the read runs
// is newer than the answer, so it shows and asks the feed again, and the new answer decides. A fake Gmail page and a
// slow feed stand in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailTitleDuringAReadIsNewerThanItsAnswer) {
  std::atomic<int> inbox_count = 5;
  std::atomic<int> requests = 0;
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.SetSSLConfig(HttpsCertFor({"mail.google.com"}));
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* inbox, std::atomic<int>* requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/0/feed/atom") {
          auto page = std::make_unique<net::test_server::BasicHttpResponse>();
          page->set_content_type("text/html");
          page->set_content("<title>Gmail</title>");
          return page;
        }
        // The count is read when the request arrives; the answer lands a second later.
        const int count = *inbox;
        ++*requests;
        auto response =
            std::make_unique<net::test_server::DelayedHttpResponse>(
                base::Seconds(1));
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
             "me@x.com</title><fullcount>",
             base::NumberToString(count), "</fullcount></feed>"}));
        return response;
      },
      base::Unretained(&inbox_count), base::Unretained(&requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  base::expected<std::string, std::string> created = window().CreateRow(
      gmail.GetURL("mail.google.com", "/mail/u/0/"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(created.has_value());
  const std::string row = created.value();
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  auto tab = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  auto set_title = [&](const std::string& title) {
    ASSERT_TRUE(content::ExecJs(Contents(row),
                                "document.title = '" + title + "'"));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return Contents(row)->GetTitle() == base::UTF8ToUTF16(title);
    }));
  };

  set_title("Inbox (5) - me@x.com - Gmail");
  window().Hover(row, gfx::Rect(240, 100, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return requests.load() == 1 && tab().FindInt("mailUnread") == 5;
  }));
  window().Hover(std::nullopt, std::nullopt);

  // The answer goes stale and a hover reads again; new mail lands in the page while that read runs.
  window().ExpireGmailFeedForTesting();
  window().Hover(row, gfx::Rect(240, 100, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] { return requests.load() == 2; }));
  inbox_count = 6;
  set_title("Inbox (6) - me@x.com - Gmail");
  window().Hover(std::nullopt, std::nullopt);

  // The answer (5) was asked for before the title said 6: the title is newer, so the feed is asked again and its 6
  // decides.
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::ignore = window().CurrentState();
    return requests.load() == 3 && tab().FindInt("mailUnread") == 6;
  }));
  EXPECT_EQ(tab().FindInt("titleUnread"), 6);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail previews pass 5: only a lost connection is retried on the minute. A read that fails any other way (a redirect
// loop, an empty answer, and likewise an oversized, invalid or blocked one) is Gmail's failure and backs off like an
// HTTP error. It starts from an ok answer, since before one every failure is retried quickly. A fake feed
// server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsGmailDotBacksOffRedirectLoopsAndJunk) {
  for (const int lost :
       {net::ERR_INTERNET_DISCONNECTED, net::ERR_NETWORK_CHANGED,
        net::ERR_NAME_NOT_RESOLVED, net::ERR_CONNECTION_RESET,
        net::ERR_TIMED_OUT, net::ERR_NETWORK_IO_SUSPENDED,
        net::ERR_HTTP2_PING_FAILED, net::ERR_QUIC_PROTOCOL_ERROR,
        net::ERR_SOCKET_NOT_CONNECTED, net::ERR_NETWORK_ACCESS_DENIED,
        net::ERR_CERT_COMMON_NAME_INVALID, net::ERR_CERT_AUTHORITY_INVALID,
        net::ERR_CERT_DATE_INVALID}) {
    EXPECT_TRUE(CluGmailFeed::ConnectionLost(lost)) << lost;
  }
  for (const int gmails :
       {net::ERR_TOO_MANY_REDIRECTS, net::ERR_INSUFFICIENT_RESOURCES,
        net::ERR_INVALID_RESPONSE, net::ERR_BLOCKED_BY_CLIENT,
        net::ERR_EMPTY_RESPONSE, net::ERR_HTTP_RESPONSE_CODE_FAILURE}) {
    EXPECT_FALSE(CluGmailFeed::ConnectionLost(gmails)) << gmails;
  }

  std::atomic<int> requests = 0;
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == "/mail/u/0/feed/atom") {
          // The first read answers, the second is sent round a redirect loop, the third gets no answer at all.
          const int n = ++*requests;
          if (n == 1) {
            auto ok = std::make_unique<net::test_server::BasicHttpResponse>();
            ok->set_content_type("application/atom+xml");
            ok->set_content(
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
                "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for "
                "me@x.com</title><fullcount>3</fullcount></feed>");
            return ok;
          }
          if (n == 2) {
            auto loop = std::make_unique<net::test_server::BasicHttpResponse>();
            loop->set_code(net::HTTP_FOUND);
            loop->AddCustomHeader("Location", "/mail/u/0/loop");
            return loop;
          }
          return std::make_unique<net::test_server::RawHttpResponse>("", "");
        }
        if (request.relative_url == "/mail/u/0/loop") {
          auto loop = std::make_unique<net::test_server::BasicHttpResponse>();
          loop->set_code(net::HTTP_FOUND);
          loop->AddCustomHeader("Location", "/mail/u/0/loop");
          return loop;
        }
        return nullptr;
      },
      base::Unretained(&requests)));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  NewTab init;
  init.url = "https://mail.google.com/mail/u/0/#inbox";
  init.title = "Inbox (3) - me@x.com - Gmail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  model().Commit();
  auto answered = [&](int count) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      std::ignore = window().CurrentState();
      return requests.load() == count && window().GmailRecheckArmedForTesting();
    }));
  };
  auto minute_later = [&] {
    window().ExpireGmailFeedForTesting();
    window().FireGmailRecheckForTesting();
    std::ignore = window().CurrentState();
  };

  answered(1);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->FindInt(
               "mailUnread") == 3;
  }));
  minute_later();
  answered(2);
  minute_later();
  answered(3);
  // Two of Gmail's failures in a row: a minute is not enough, the read waits for the second.
  EXPECT_GT(window().GmailRecheckDelayForTesting(), base::Seconds(60));
  minute_later();
  EXPECT_TRUE(window().GmailRecheckArmedForTesting());
  EXPECT_EQ(requests.load(), 3);
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A feed asked for by address (/mail/u/bob@x.com/feed/atom, as a /u/<address>/ row or an
// account_id= message link reads) that Google sends on to the account's index path counts when that feed's title
// names the same address, so the card and the dot show bob's mail; one sent to another address's feed is no answer.
// A fake feed server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailAddressFeedFollowsItsIndexRedirect) {
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const std::string& url = request.relative_url;
        // bob is account 1 and eve is signed out; Google sends each address's feed to an index path.
        const std::string to = url == "/mail/u/bob@x.com/feed/atom"   ? "/mail/u/1/feed/atom"
                               : url == "/mail/u/eve@x.com/feed/atom" ? "/mail/u/0/feed/atom"
                                                                      : std::string();
        if (!to.empty()) {
          auto redirect =
              std::make_unique<net::test_server::BasicHttpResponse>();
          redirect->set_code(net::HTTP_FOUND);
          redirect->AddCustomHeader("Location", to);
          return redirect;
        }
        std::string account;
        int count = 0;
        if (url == "/mail/u/1/feed/atom") {
          account = "bob@x.com";
          count = 2;
        } else if (url == "/mail/u/0/feed/atom") {
          account = "alice@x.com";
          count = 7;
        } else {
          return nullptr;
        }
        std::string entries;
        for (int i = 0; i < count; ++i) {
          entries += base::StrCat(
              {"<entry><title>Subject ", base::NumberToString(i),
               "</title><issued>2026-11-10T12:0", base::NumberToString(i),
               ":00Z</issued><author><name>Sender</name></author></entry>"});
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><title>Gmail - Inbox for ",
             account, "</title><fullcount>", base::NumberToString(count),
             "</fullcount>", entries, "</feed>"}));
        return response;
      }));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  int favorite = 0;
  auto insert = [&](const std::string& url, const std::string& title) {
    NewTab init;
    init.url = url;
    init.title = title;
    const std::string id =
        model()
            .mutable_tree()
            .InsertTab(init, DropTarget::Favorite(favorite++), model().NowMs())
            .value();
    model().Commit();
    return id;
  };
  auto card_for = [&](const std::string& row) -> std::optional<base::DictValue> {
    window().Hover(row, gfx::Rect(60, 130, 0, 0));
    if (!base::test::RunUntil([&] { return shell().IsPassiveVisible(2); })) {
      return std::nullopt;
    }
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover" &&
          *s.GetDict().FindStringByDottedPath("props.tabId") == row) {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto close = [&] {
    window().Hover(std::nullopt, std::nullopt);
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  };
  // The row's mailUnread in the published state: the feed's count, or none.
  auto mail_unread = [&](const std::string& row) {
    return window()
        .CurrentState()
        .FindDict("tabs")
        ->FindDict(row)
        ->Find("mailUnread")
        ->Clone();
  };

  // A row left on a message link of bob's: its feed is sent to /u/1/, bob's own, so bob's 2.
  const std::string bob = insert(
      "https://mail.google.com/mail?account_id=bob@x.com&message_id=7&view=conv",
      "Gmail");
  std::optional<base::DictValue> card = card_for(bob);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "feed");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 2);
  EXPECT_EQ(card->FindListByDottedPath("props.mailItems")->size(), 2u);
  EXPECT_EQ(mail_unread(bob).GetInt(), 2);
  close();

  // eve's feed is sent to alice's: no answer, so the plain card and no count, never alice's 7.
  const std::string eve = insert("https://mail.google.com/mail/u/eve@x.com/#inbox",
                                 "Inbox - eve@x.com - Gmail");
  card = card_for(eve);
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
  EXPECT_FALSE(card->FindStringByDottedPath("props.mailSource"));
  EXPECT_TRUE(mail_unread(eve).is_none());
  close();
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// Gmail's card is usable. The overlay holds it open while the pointer is on it (tabs.hover held),
// so the tile's leave keeps it; leaving the card closes it with the 75 ms fade. A click on a message opens that
// message (its feed link) in the row's own tab, waking the asleep row, and closes the card; a live row loads it in
// place. Only a Gmail link into a Gmail row opens. A fake feed server stands in for Gmail (never a real account).
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailCardHoldsAndOpensTheMessage) {
  net::EmbeddedTestServer gmail;
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/mail/u/1/feed/atom") {
          return nullptr;
        }
        auto entry = [](int n) {
          return base::StrCat(
              {"<entry><title>Fake ", base::NumberToString(n),
               "</title><link rel=\"alternate\" "
               "href=\"https://mail.google.com/mail/u/1/#inbox/fake",
               base::NumberToString(n),
               "\" type=\"text/html\"/><issued>2026-11-10T1",
               base::NumberToString(n), ":00:00Z</issued><author><name>Fake "
               "Sender</name></author></entry>"});
        };
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("application/atom+xml");
        response->set_content(base::StrCat(
            {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><feed version=\"0.3\" "
             "xmlns=\"http://purl.org/atom/ns#\"><fullcount>2</fullcount>",
             entry(1), entry(2), "</feed>"}));
        return response;
      }));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());

  NewTab init;
  init.url = "https://mail.google.com/mail/u/1/#inbox";
  init.title = "Inbox (2) - Mail";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Favorite(0), model().NowMs())
          .value();
  NewTab other_init;
  other_init.url = "https://example.com/";
  other_init.title = "Example";
  const std::string other =
      model()
          .mutable_tree()
          .InsertTab(other_init, DropTarget::Favorite(1), model().NowMs())
          .value();
  model().Commit();

  CluTabsHandler tabs(window().GetWeakPtr());
  auto hover = [&](std::optional<std::string> id, mojom::RectPtr anchor,
                   std::optional<bool> held) {
    CallFuture done;
    tabs.Hover(mojom::TabsHoverInput::New(std::move(id), std::move(anchor),
                                          held, std::nullopt),
               done.GetCallback());
    return done.Take();
  };
  auto open_mail = [&](const std::string& id, const std::string& url) {
    CallFuture done;
    tabs.OpenMail(mojom::TabsOpenMailInput::New(id, url), done.GetCallback());
    return done.Take();
  };
  auto card = [&]() -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  auto open_card = [&] {
    ASSERT_TRUE(IsOk(hover(row, mojom::Rect::New(60, 130, 0, 0), std::nullopt)));
    ASSERT_TRUE(
        base::test::RunUntil([&] { return shell().IsPassiveVisible(2); }));
    ASSERT_TRUE(card());
    ASSERT_EQ(card()->FindListByDottedPath("props.mailItems")->size(), 2u);
  };

  // Held: the tile's leave keeps the card, not even closing; a hold for another row changes nothing.
  open_card();
  ASSERT_TRUE(IsOk(hover(row, nullptr, true)));
  ASSERT_TRUE(IsOk(hover(other, nullptr, false)));
  ASSERT_TRUE(IsOk(hover(std::nullopt, nullptr, std::nullopt)));
  ASSERT_TRUE(card());
  EXPECT_FALSE(card()->FindBoolByDottedPath("props.closing").value_or(false));
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  // Leaving the card fades it out, then it goes.
  ASSERT_TRUE(IsOk(hover(row, nullptr, false)));
  ASSERT_TRUE(card());
  EXPECT_TRUE(card()->FindBoolByDottedPath("props.closing").value_or(false));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  EXPECT_FALSE(card());

  // Unheld, the tile's leave closes it as before.
  open_card();
  ASSERT_TRUE(IsOk(hover(std::nullopt, nullptr, std::nullopt)));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));

  // The pointer crossed the card and came back to the tile: the card released its hold and started to fade, and the
  // tile asking for it again brings it back, no longer closing.
  open_card();
  ASSERT_TRUE(IsOk(hover(row, nullptr, true)));
  ASSERT_TRUE(IsOk(hover(row, nullptr, false)));
  ASSERT_TRUE(card());
  ASSERT_TRUE(card()->FindBoolByDottedPath("props.closing").value_or(false));
  ASSERT_TRUE(IsOk(hover(row, mojom::Rect::New(60, 130, 0, 0), std::nullopt)));
  ASSERT_TRUE(card());
  EXPECT_FALSE(card()->FindBoolByDottedPath("props.closing").value_or(false));
  EXPECT_EQ(card()->FindListByDottedPath("props.mailItems")->size(), 2u);
  EXPECT_TRUE(shell().IsPassiveVisible(2));
  ASSERT_TRUE(IsOk(hover(std::nullopt, nullptr, std::nullopt)));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));

  // A title with no unread count (an open message, or an asleep row's stored "Gmail") still gets the feed's message
  // list, so the card holds as any Gmail card does.
  for (const char* title : {"Re: invoice - test@mail.test - Gmail", "Gmail"}) {
    model().mutable_tree().Mutable(row)->title = title;
    model().Commit();
    open_card();
    EXPECT_EQ(*card()->FindStringByDottedPath("props.kind"), "mail") << title;
    ASSERT_TRUE(IsOk(hover(row, nullptr, true)));
    ASSERT_TRUE(IsOk(hover(std::nullopt, nullptr, std::nullopt)));
    ASSERT_TRUE(card()) << title;
    EXPECT_FALSE(card()->FindBoolByDottedPath("props.closing").value_or(false));
    ASSERT_TRUE(IsOk(hover(row, nullptr, false)));
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !shell().IsPassiveVisible(2); }));
  }
  model().mutable_tree().Mutable(row)->title = "Inbox (2) - Mail";
  model().Commit();

  // Refused: a link that is not Gmail's, an http one, and a Gmail link into a row that is not Gmail. Nothing opens.
  open_card();
  for (const std::string& url :
       {std::string("https://example.com/mail"),
        std::string("http://mail.google.com/mail/u/1/#inbox/fake1"),
        std::string("https://mail.google.com.evil.test/x")}) {
    mojom::CallResultPtr refused = open_mail(row, url);
    ASSERT_TRUE(refused->is_error()) << url;
    EXPECT_EQ(Code(refused), mojom::ErrorCode::kRejected) << url;
  }
  EXPECT_EQ(Code(open_mail(other,
                           "https://mail.google.com/mail/u/1/#inbox/fake1")),
            mojom::ErrorCode::kRejected);
  EXPECT_EQ(Code(open_mail(base::Uuid::GenerateRandomV4().AsLowercaseString(),
                           "https://mail.google.com/mail/u/1/#inbox/fake1")),
            mojom::ErrorCode::kNotFound);
  EXPECT_FALSE(model().FindContents(row));
  ASSERT_TRUE(card());

  // A click on the newest message: the asleep row wakes on it, activates, and the card closes at once.
  const std::string newest =
      *(*card()->FindListByDottedPath("props.mailItems"))[0].GetDict().FindString(
          "url");
  EXPECT_EQ(newest, "https://mail.google.com/mail/u/1/#inbox/fake2");
  ASSERT_TRUE(IsOk(hover(row, nullptr, true)));
  ASSERT_TRUE(IsOk(open_mail(row, newest)));
  EXPECT_FALSE(card());
  EXPECT_FALSE(shell().IsPassiveVisible(2));
  EXPECT_EQ(window().ActiveRowId(), row);
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::WebContents* contents = model().FindContents(row);
    return contents && contents->GetVisibleURL() == GURL(newest);
  }));

  // The row is live now: the other message loads in place, in the same page.
  content::WebContents* page = model().FindContents(row);
  open_card();
  ASSERT_TRUE(IsOk(open_mail(row, "https://mail.google.com/mail/u/1/#inbox/fake1")));
  EXPECT_FALSE(card());
  EXPECT_EQ(model().FindContents(row), page);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return page->GetVisibleURL() ==
           GURL("https://mail.google.com/mail/u/1/#inbox/fake1");
  }));

  // An asleep Today row with saved history (the inbox, then a message) wakes on the clicked message, loaded on top of
  // that history as the live row does: Back still reaches the old message and the inbox.
  NewTab today_init;
  today_init.url = "https://mail.google.com/mail/u/1/#inbox/fake1";
  today_init.title = "Gmail";
  today_init.nav_state =
      R"({"index":1,"entries":[{"url":"https://mail.google.com/mail/u/1/#inbox","title":"Inbox"},)"
      R"({"url":"https://mail.google.com/mail/u/1/#inbox/fake1","title":"Fake 1"}]})";
  const std::string today =
      model()
          .mutable_tree()
          .InsertTab(today_init, DropTarget::Today(space(), 0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(model().tree().Get(today)->nav_state.has_value());
  ASSERT_FALSE(model().FindContents(today));
  ASSERT_TRUE(IsOk(open_mail(today, newest)));
  EXPECT_EQ(window().ActiveRowId(), today);
  ASSERT_TRUE(model().tree().Get(today)->nav_state.has_value());
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::WebContents* contents = model().FindContents(today);
    return contents && contents->GetVisibleURL() == GURL(newest);
  }));
  content::NavigationController& history =
      model().FindContents(today)->GetController();
  ASSERT_EQ(history.GetEntryCount(), 3);
  EXPECT_EQ(history.GetEntryAtIndex(0)->GetURL(),
            GURL("https://mail.google.com/mail/u/1/#inbox"));
  EXPECT_EQ(history.GetEntryAtIndex(1)->GetURL(),
            GURL("https://mail.google.com/mail/u/1/#inbox/fake1"));
  EXPECT_EQ(history.GetEntryAtIndex(2)->GetURL(), GURL(newest));
  ASSERT_TRUE(base::test::RunUntil([&] { return history.CanGoBack(); }));
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// The frame hangs an asleep pinned Calendar row's card centered on the row, as it does a loaded one's,
// because the card the browser draws for it is the 257 tall day view, not the 28 tall title pill (hoverCardModel()
// in src/shared/tabs.ts mirrors BuildHoverCard()). Hovers the real row in the frame; the row stays asleep. The
// plain card shown while its events are read sits at the day view's top left, so the day view replaces it in place.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest,
                       CluTabsAsleepPinnedPreviewCardIsCenteredOnItsRow) {
  content::URLLoaderInterceptor interceptor(
      base::BindRepeating(&ServeCalendarFixture));
  NewTab init;
  init.url = "https://calendar.google.com/calendar/u/0/r/week";
  init.title = "Google Calendar";
  const std::string calendar =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Pinned(space(), "", 0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_FALSE(model().FindContents(calendar));
  content::WebContents* frame = shell().frame_contents();
  const std::string row = RowSelector(calendar);
  WaitForSelector(frame, row);
  // Where the card's 273 tall view (the card plus its 8 pt margin) sits when centered on the row, kept in the window.
  const int expected_y =
      content::EvalJs(frame, content::JsReplace(R"((() => {
        const r = document.querySelector($1).getBoundingClientRect();
        const y = Math.round(r.top + r.height / 2 - 128.5 - 8);
        return Math.max(0, Math.min(y, window.innerHeight - 273));
      })())",
                                                row))
          .ExtractInt();
  ASSERT_TRUE(content::ExecJs(
      frame, content::JsReplace(R"((() => {
        const row = document.querySelector($1);
        const r = row.getBoundingClientRect();
        row.dispatchEvent(new PointerEvent('pointerover', {bubbles: true,
            pointerId: 1, clientX: r.left + 20, clientY: r.top + 10}));
      })())",
                                row)));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return shell().IsPassiveVisible(2); }));
  auto open_card = [&]() -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  std::optional<base::DictValue> card = open_card();
  ASSERT_TRUE(card);
  EXPECT_NEAR(card->FindDoubleByDottedPath("rect.y").value_or(-1000),
              expected_y, 1);
  ASSERT_TRUE(base::test::RunUntil([&] {
    card = open_card();
    return card && *card->FindStringByDottedPath("props.kind") == "preview";
  }));
  EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0), 257 + 16);
  EXPECT_NEAR(card->FindDoubleByDottedPath("rect.y").value_or(-1000),
              expected_y, 1);
  EXPECT_FALSE(model().FindContents(calendar));
  window().Hover(std::nullopt, std::nullopt);
}

// Hovering a live Calendar row builds the hidden day page the card reads its events from, its own page in the tab's
// profile, while the tab itself stays as it was (no navigation, reload or unload). Every Google host resolves to the
// test server, so nothing reaches Google and nothing is signed in to; its day page never draws here, so the card is the
// plain card, the row's icon and title.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarRowHasALivePreview) {
  net::EmbeddedTestServer https(net::EmbeddedTestServer::TYPE_HTTPS);
  https.SetSSLConfig(HttpsCertFor({"calendar.google.com"}));
  https.ServeFilesFromSourceDirectory("clu/test/data");
  ASSERT_TRUE(https.Start());
  base::expected<std::string, std::string> calendar = window().CreateRow(
      https.GetURL("calendar.google.com", "/tabs/a.html"),
      std::nullopt, /*activate=*/true);
  ASSERT_TRUE(calendar.has_value());
  content::WebContents* tab = Contents(calendar.value());
  ASSERT_TRUE(content::WaitForLoadStop(tab));
  Open("b.html");
  const int entries = tab->GetController().GetEntryCount();
  const int entry_id =
      tab->GetController().GetLastCommittedEntry()->GetUniqueID();
  const GURL tab_url = tab->GetLastCommittedURL();
  auto card = [&]() -> std::optional<base::DictValue> {
    const base::DictValue state = window().CurrentState();
    for (const base::Value& s : *state.FindDict("windows")
                                     ->FindDict(window().window_id())
                                     ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        return s.GetDict().Clone();
      }
    }
    return std::nullopt;
  };
  window().Hover(calendar.value(), gfx::Rect(240, 100, 0, 0));
  ASSERT_TRUE(shell().IsPassiveVisible(2));
  std::optional<base::DictValue> open = card();
  ASSERT_TRUE(open);
  EXPECT_EQ(*open->FindStringByDottedPath("props.kind"), "title");
  EXPECT_TRUE(open->FindBoolByDottedPath("props.icon").value_or(false));
  EXPECT_FALSE(open->FindStringByDottedPath("props.image"));
  content::WebContents* live = shell().live_preview_contents_for_testing();
  ASSERT_TRUE(live);
  EXPECT_NE(live, tab);
  EXPECT_EQ(live->GetBrowserContext(), tab->GetBrowserContext());
  // The test URL's path is a.html, so the card reads the first account's day view.
  EXPECT_EQ(live->GetVisibleURL(), GURL(DayPageUrl("0")));
  EXPECT_EQ(shell().live_preview_viewport_for_testing(), gfx::Size(1024, 768));
  EXPECT_TRUE(live->IsAudioMuted());
  // The card's page and the tab both keep the default user agent; a phone one gets Google's app pages.
  EXPECT_TRUE(live->GetUserAgentOverride().ua_string_override.empty());
  EXPECT_TRUE(tab->GetUserAgentOverride().ua_string_override.empty());
  // A redraw of the same card (a title change) keeps the same day page, and the card stays plain.
  window().Hover(calendar.value(), gfx::Rect(240, 100, 0, 0));
  EXPECT_EQ(shell().live_preview_contents_for_testing(), live);
  EXPECT_TRUE(IsPlainCard(card()));
  // The tab itself never moved.
  EXPECT_EQ(tab->GetController().GetEntryCount(), entries);
  EXPECT_EQ(tab->GetController().GetLastCommittedEntry()->GetUniqueID(),
            entry_id);
  EXPECT_EQ(tab->GetLastCommittedURL(), tab_url);
  EXPECT_FALSE(tab->WasDiscarded());
  window().Hover(std::nullopt, std::nullopt);
  EXPECT_FALSE(shell().IsPassiveVisible(2));
  EXPECT_FALSE(card());
  // The closed card keeps its day page, never shown; hovering again reuses it.
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  EXPECT_EQ(shell().live_preview_contents_for_testing(), live);
}

// A live Gmail row's card is the mail card, never a live page; with its feed unavailable (the fake feed answers 401) it
// shows the count in the tab's title, read only on the account's inbox view. Moving to a Calendar row switches the
// card and gives that row its own live page at once.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailCardIsNeverAPageAndFollowsThePointer) {
  net::EmbeddedTestServer gmail(net::EmbeddedTestServer::TYPE_HTTPS);
  gmail.SetSSLConfig(HttpsCertFor({"mail.google.com"}));
  gmail.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/mail/u/0/feed/atom") {
          response->set_code(net::HTTP_UNAUTHORIZED);
          return response;
        }
        response->set_content_type("text/html");
        response->set_content("<title>Gmail</title>");
        return response;
      }));
  ASSERT_TRUE(gmail.Start());
  CluGmailFeed::SetFeedOriginForTesting(gmail.base_url());
  base::expected<std::string, std::string> mail = window().CreateRow(
      gmail.GetURL("mail.google.com", "/mail/u/0/"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(mail.has_value());
  ASSERT_TRUE(content::WaitForLoadStop(Contents(mail.value())));
  auto show = [&](const std::string& hash, const std::string& title) {
    ASSERT_TRUE(content::ExecJs(
        Contents(mail.value()),
        content::JsReplace("location.hash = $1; document.title = $2", hash,
                           title)));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return Contents(mail.value())->GetTitle() == base::UTF8ToUTF16(title) &&
             Contents(mail.value())->GetLastCommittedURL().ref() == hash;
    }));
  };
  auto title_unread = [&] {
    return window()
        .CurrentState()
        .FindDict("tabs")
        ->FindDict(mail.value())
        ->FindInt("titleUnread");
  };
  // The same title on a message view says nothing; on the inbox view it counts.
  show("inbox/FMfcgzQXJGmv", "Inbox (12) - me@x.com - Gmail");
  EXPECT_FALSE(title_unread());
  show("inbox", "Inbox (12) - me@x.com - Gmail");
  ASSERT_TRUE(base::test::RunUntil([&] { return title_unread() == 12; }));
  base::expected<std::string, std::string> calendar = window().CreateRow(
      embedded_test_server()->GetURL("calendar.google.com", "/tabs/a.html"),
      std::nullopt, /*activate=*/false);
  ASSERT_TRUE(calendar.has_value());
  window().Hover(mail.value(), gfx::Rect(240, 100, 0, 0));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return shell().IsPassiveVisible(2); }));
  EXPECT_FALSE(shell().live_preview_contents_for_testing());
  const base::DictValue state = window().CurrentState();
  const base::DictValue* card = nullptr;
  for (const base::Value& s :
       *state.FindDict("windows")
            ->FindDict(window().window_id())
            ->FindListByDottedPath("overlay.surfaces")) {
    if (*s.GetDict().FindString("surface") == "tab-hover") {
      card = &s.GetDict();
    }
  }
  ASSERT_TRUE(card);
  EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "mail");
  EXPECT_EQ(*card->FindStringByDottedPath("props.mailSource"), "title");
  EXPECT_EQ(card->FindIntByDottedPath("props.unread"), 12);
  window().Hover(calendar.value(), gfx::Rect(240, 140, 0, 0));
  content::WebContents* next = shell().live_preview_contents_for_testing();
  ASSERT_TRUE(next);
  EXPECT_EQ(next->GetVisibleURL(), GURL(DayPageUrl("0")));
  // Back to the Gmail row: the mail card, and Calendar's day page kept, hidden, for its next hover.
  window().Hover(mail.value(), gfx::Rect(240, 100, 0, 0));
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  EXPECT_EQ(shell().live_preview_contents_for_testing(), next);
  window().Hover(std::nullopt, std::nullopt);
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// A Gmail favorite's card sits on the sidebar just under its own tile for every column, starting where the
// first tile's card starts (the design's left 65), never hung from a later tile's corner out over the page.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsGmailCardStartsInsideTheSidebarForEveryTile) {
  CluGmailFeed::SetFeedOriginForTesting(embedded_test_server()->base_url());
  CluTabsHandler tabs(window().GetWeakPtr());
  std::vector<std::string> ids;
  for (int i = 0; i < 3; ++i) {
    base::expected<std::string, std::string> id = window().CreateRow(
        embedded_test_server()->GetURL(
            "mail.google.com",
            base::StrCat({"/tabs/a.html?u=", base::NumberToString(i)})),
        std::nullopt, /*activate=*/false);
    ASSERT_TRUE(id.has_value());
    CallFuture moved;
    tabs.Move(mojom::TabsMoveInput::New(id.value(), Favorite(i), std::nullopt,
                                        std::nullopt, std::nullopt),
              moved.GetCallback());
    ASSERT_TRUE(IsOk(moved.Get())) << i;
    ids.push_back(id.value());
  }
  content::WebContents* frame = shell().frame_contents();
  const auto tile = [](const std::string& id) {
    return base::StrCat({".clu-favorite[data-tab-id=\"", id, "\"]"});
  };
  WaitForSelector(frame, tile(ids[2]));
  const auto rect_of = [&](const std::string& id) {
    const content::EvalJsResult r = content::EvalJs(
        frame, content::JsReplace(R"(
          (() => {
            const r = document.querySelector($1).getBoundingClientRect();
            return [r.right, r.bottom];
          })())",
                                  tile(id)));
    const base::ListValue& list = r.ExtractList();
    return std::make_pair(list[0].GetDouble(), list[1].GetDouble());
  };
  const double first_right = rect_of(ids[0]).first;
  const int sidebar_right = shell().layout().effective_width;
  for (const std::string& id : ids) {
    const auto [right, bottom] = rect_of(id);
    // A real hover over the tile: React's enter comes from the pointerover.
    ASSERT_TRUE(content::ExecJs(
        frame, content::JsReplace(
                   "document.querySelector($1).dispatchEvent("
                   "new PointerEvent('pointerover', {bubbles: true}))",
                   tile(id))));
    std::optional<gfx::Rect> card;
    ASSERT_TRUE(base::test::RunUntil([&] {
      const base::DictValue state = window().CurrentState();
      for (const base::Value& s :
           *state.FindDict("windows")
                ->FindDict(window().window_id())
                ->FindListByDottedPath("overlay.surfaces")) {
        const base::DictValue& d = s.GetDict();
        if (*d.FindString("surface") == "tab-hover" &&
            *d.FindStringByDottedPath("props.tabId") == id) {
          card = gfx::Rect(*d.FindIntByDottedPath("rect.x"),
                           *d.FindIntByDottedPath("rect.y"),
                           *d.FindIntByDottedPath("rect.width"),
                           *d.FindIntByDottedPath("rect.height"));
          return true;
        }
      }
      return false;
    })) << id;
    // The card's box (inside its 8 pt shadow margin) starts at the first tile's corner, 3.5 over it, inside the
    // sidebar, and its top is 3.5 over this tile's bottom.
    EXPECT_NEAR(card->x() + 8, first_right - 3.5, 1) << id;
    EXPECT_LT(card->x() + 8, sidebar_right) << id;
    EXPECT_LE(first_right, right + 0.5) << id;
    EXPECT_NEAR(card->y() + 8, bottom - 3.5, 1) << id;
    ASSERT_TRUE(content::ExecJs(
        frame, content::JsReplace(
                   "document.querySelector($1).dispatchEvent("
                   "new PointerEvent('pointerout', {bubbles: true}))",
                   tile(id))));
    window().Hover(std::nullopt, std::nullopt);
  }
  CluGmailFeed::SetFeedOriginForTesting(GURL());
}

// There is no card for Google Meet. Hovering a Meet pinned row, asleep or with any account, gives the plain title
// pill: no preview kind, no site and no live page.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsMeetRowHasNoPreviewCard) {
  int index = 0;
  for (const char* url : {"https://meet.google.com/?authuser=1",
                          "https://meet.google.com/abc-defg-hij"}) {
    SCOPED_TRACE(url);
    NewTab init;
    init.url = url;
    init.title = "Google Meet";
    const std::string row =
        model()
            .mutable_tree()
            .InsertTab(init, DropTarget::Pinned(space(), "", index++),
                       model().NowMs())
            .value();
    model().Commit();
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    const base::DictValue state = window().CurrentState();
    const base::DictValue* card = nullptr;
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        card = &s.GetDict();
      }
    }
    ASSERT_TRUE(card);
    EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
    const std::string* site = card->FindStringByDottedPath("props.site");
    EXPECT_TRUE(!site || site->empty());
    EXPECT_FALSE(shell().live_preview_contents_for_testing());
    EXPECT_FALSE(model().FindContents(row));
    window().Hover(std::nullopt, std::nullopt);
  }
}

// Asleep Calendar and Meet pinned rows whose account cannot be read (a Workspace /a/<domain>/ page, a selector that is
// neither an index nor an address, selectors that disagree) keep the title pill with no live page, never account 0's
// day. Every Google host resolves to the test server, so nothing reaches Google.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsUnreadableAccountRowsKeepTheTitlePill) {
  int index = 0;
  for (const char* url :
       {"https://calendar.google.com/a/company.com/",
        "https://calendar.google.com/calendar/u/abc/r",
        "https://calendar.google.com/calendar/u/1/r?authuser=2",
        "https://meet.google.com/?authuser=1&account_id=2"}) {
    SCOPED_TRACE(url);
    NewTab init;
    init.url = url;
    init.title = "Google Calendar";
    const std::string row =
        model()
            .mutable_tree()
            .InsertTab(init, DropTarget::Pinned(space(), "", index++),
                       model().NowMs())
            .value();
    model().Commit();
    ASSERT_FALSE(model().FindContents(row));
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    ASSERT_TRUE(shell().IsPassiveVisible(2));
    EXPECT_FALSE(shell().live_preview_contents_for_testing());
    const base::DictValue state = window().CurrentState();
    const base::DictValue* card = nullptr;
    for (const base::Value& s :
         *state.FindDict("windows")
              ->FindDict(window().window_id())
              ->FindListByDottedPath("overlay.surfaces")) {
      if (*s.GetDict().FindString("surface") == "tab-hover") {
        card = &s.GetDict();
      }
    }
    ASSERT_TRUE(card);
    EXPECT_EQ(*card->FindStringByDottedPath("props.kind"), "title");
    EXPECT_EQ(card->FindDoubleByDottedPath("rect.height").value_or(0), 28 + 16);
    EXPECT_FALSE(model().FindContents(row));
    window().Hover(std::nullopt, std::nullopt);
  }
}

// Any other site keeps the title card, with no live page and no snapshot.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsOtherSiteRowHasNoLivePreview) {
  net::EmbeddedTestServer https(net::EmbeddedTestServer::TYPE_HTTPS);
  https.SetSSLConfig(HttpsCertFor({"github.com"}));
  https.ServeFilesFromSourceDirectory("clu/test/data");
  ASSERT_TRUE(https.Start());
  base::expected<std::string, std::string> row = window().CreateRow(
      https.GetURL("github.com", "/tabs/a.html"),
      std::nullopt, /*activate=*/true);
  ASSERT_TRUE(row.has_value());
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row.value())));
  Open("b.html");
  window().Hover(row.value(), gfx::Rect(240, 100, 0, 0));
  ASSERT_TRUE(shell().IsPassiveVisible(2));
  EXPECT_FALSE(shell().live_preview_contents_for_testing());
  const base::DictValue state = window().CurrentState();
  for (const base::Value& s : *state.FindDict("windows")
                                   ->FindDict(window().window_id())
                                   ->FindListByDottedPath("overlay.surfaces")) {
    if (*s.GetDict().FindString("surface") == "tab-hover") {
      EXPECT_EQ(*s.GetDict().FindStringByDottedPath("props.kind"), "title");
      EXPECT_FALSE(s.GetDict().FindStringByDottedPath("props.image"));
    }
  }
  window().Hover(std::nullopt, std::nullopt);
}

// A loaded Google Calendar pinned row shows its next event under the title, read from that tab's own page
// without reloading it; a page with no event and a Today row show nothing (a row with no page has no contents and
// gets no subtitle). A fake calendar page
// served at calendar.google.com, never a real calendar.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarRowShowsItsNextEvent) {
  net::EmbeddedTestServer https(net::EmbeddedTestServer::TYPE_HTTPS);
  net::EmbeddedTestServer::ServerCertificateConfig cert;
  cert.dns_names = {"calendar.google.com"};
  https.SetSSLConfig(cert);
  https.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response =
            std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("text/html");
        // Each load counts itself, so a reload would show.
        const std::string count =
            "<script>sessionStorage.loads = "
            "Number(sessionStorage.loads || 0) + 1</script>";
        if (request.relative_url == "/day") {
          // Midnight has passed (12:00am), 11:59pm is next, and a chip with no time is junk.
          response->set_content(
              "<title>Google Calendar</title>" + count +
              "<div data-eventchip>Standup 12:00am to 12:15am</div>"
              "<div data-eventchip>Lunch Q3 2026</div>"
              "<div data-eventchip>Late call 11:59pm</div>");
        } else if (request.relative_url == "/meeting") {
          // A meeting that spans the whole day is in progress.
          response->set_content(
              "<title>Google Calendar</title>" + count +
              "<div data-eventchip>12:00am to 11:59pm, Offsite</div>"
              "<div data-eventchip>Late call 11:59pm</div>");
        } else {
          response->set_content("<title>Google Calendar</title>" + count +
                                "<p>No events</p>");
        }
        return response;
      }));
  ASSERT_TRUE(https.Start());

  base::expected<std::string, std::string> made = window().CreateRow(
      https.GetURL("calendar.google.com", "/day"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  content::WebContents* page = Contents(row);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const int entry = page->GetController().GetLastCommittedEntry()->GetUniqueID();
  auto subtitle = [&]() -> std::optional<std::string> {
    const base::DictValue state = window().CurrentState();
    const std::string* value =
        state.FindDict("tabs")->FindDict(row)->FindString("subtitle");
    return value ? std::optional<std::string>(*value) : std::nullopt;
  };
  // A Today row shows none.
  EXPECT_EQ(subtitle(), std::nullopt);

  ASSERT_TRUE(window().TogglePin(row).has_value());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return subtitle() == "Event at 11:59 PM"; }));
  // Read from the page as it was: same entry, loaded once.
  EXPECT_EQ(page->GetController().GetLastCommittedEntry()->GetUniqueID(),
            entry);
  EXPECT_EQ(content::EvalJs(page, "sessionStorage.loads"), "1");

  // A page with no event clears it.
  ASSERT_TRUE(content::NavigateToURL(
      page, https.GetURL("calendar.google.com", "/empty")));
  ASSERT_TRUE(base::test::RunUntil([&] { return !subtitle().has_value(); }))
      << subtitle().value_or("(none)");

  // Back on a page with an event, it shows again.
  ASSERT_TRUE(content::NavigateToURL(
      page, https.GetURL("calendar.google.com", "/day")));
  ASSERT_TRUE(base::test::RunUntil([&] { return subtitle().has_value(); }));

  // During a meeting the row says how long ago it began ("Event began 73m ago"), before the
  // next event's time. The page and the test read the clock a moment apart, so one minute either way.
  ASSERT_TRUE(content::NavigateToURL(
      page, https.GetURL("calendar.google.com", "/meeting")));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return subtitle().value_or("").starts_with("Event began ");
  }));
  base::Time::Exploded local;
  base::Time::Now().LocalExplode(&local);
  const int since_midnight = local.hour * 60 + local.minute;
  const std::string line = *subtitle();
  ASSERT_TRUE(line.ends_with("m ago")) << line;
  int began = -1;
  ASSERT_TRUE(base::StringToInt(
      std::string_view(line).substr(12, line.size() - 12 - 5), &began))
      << line;
  EXPECT_LE(began, since_midnight + 1) << line;
  EXPECT_GE(began, since_midnight - 1) << line;
}

// A pinned Google Calendar row shows the page's live title. Calendar rewrites its URL on every view (/r to
// /r/week/2026/11/11), and those views of the pinned account are the pinned page: the row is never off its pinned
// URL there and its title follows the page, while another account's view keeps the pinned title. A row the user
// renamed keeps its name. A fake calendar page served at calendar.google.com, never a real calendar.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarRowShowsTheLiveTitle) {
  net::EmbeddedTestServer https(net::EmbeddedTestServer::TYPE_HTTPS);
  net::EmbeddedTestServer::ServerCertificateConfig cert;
  cert.dns_names = {"calendar.google.com"};
  https.SetSSLConfig(cert);
  https.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response =
            std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("text/html");
        response->set_content("<title>Calendar</title>");
        return response;
      }));
  ASSERT_TRUE(https.Start());
  base::expected<std::string, std::string> made = window().CreateRow(
      https.GetURL("calendar.google.com", "/calendar/u/0/r"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  content::WebContents* page = Contents(row);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  ASSERT_TRUE(window().TogglePin(row).has_value());
  auto view = [&](const std::string& path, const std::string& title) {
    ASSERT_TRUE(content::ExecJs(
        page, content::JsReplace("history.pushState({}, '', $1); "
                                 "document.title = $2",
                                 path, title)));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return page->GetTitle() == base::UTF8ToUTF16(title) &&
             page->GetLastCommittedURL().path() == path;
    }));
  };
  auto row_state = [&] {
    return window().CurrentState().FindDict("tabs")->FindDict(row)->Clone();
  };
  view("/calendar/u/0/r/week/2026/11/11",
       "Example.com - Calendar - Week of November 9, 2026");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return tree().Get(row)->title ==
           "Example.com - Calendar - Week of November 9, 2026";
  }));
  EXPECT_FALSE(row_state().FindBool("offPinned").value_or(true));
  EXPECT_EQ(*row_state().FindString("title"),
            "Example.com - Calendar - Week of November 9, 2026");
  view("/calendar/u/0/r/day", "Example.com - Calendar - Wednesday");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return tree().Get(row)->title == "Example.com - Calendar - Wednesday";
  }));
  // Another account's calendar is off the pinned page: the row keeps the pinned page's title.
  view("/calendar/u/1/r", "Other account - Calendar");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return row_state().FindBool("offPinned").value_or(false); }));
  EXPECT_EQ(tree().Get(row)->title, "Example.com - Calendar - Wednesday");
}

// Google serves Calendar a different icon per day. A Calendar row's stored icon from another day maps to
// the same icon for today; any other site, icon or junk maps to nothing.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarIconIsTodays) {
  const GURL page("https://calendar.google.com/calendar/u/0/r");
  EXPECT_EQ(DatedIconUrl(page,
                         GURL("https://calendar.google.com/googlecalendar/"
                              "images/favicons_2020q4/calendar_9.ico"),
                         11),
            GURL("https://calendar.google.com/googlecalendar/images/"
                 "favicons_2020q4/calendar_11.ico"));
  EXPECT_EQ(DatedIconUrl(page,
                         GURL("https://ssl.gstatic.com/calendar/images/"
                              "dynamiclogo_2020q4/calendar_31_2x.png"),
                         1),
            GURL());
  EXPECT_EQ(DatedIconUrl(page,
                         GURL("https://ssl.gstatic.com/calendar/images/"
                              "calendar_09.png?v=2#x"),
                         3),
            GURL("https://ssl.gstatic.com/calendar/images/calendar_03.png"));
  // Today's icon, another site's page or icon host, an icon without a day, and junk days map to nothing.
  const GURL nine(
      "https://calendar.google.com/googlecalendar/images/calendar_9.ico");
  EXPECT_EQ(DatedIconUrl(page, nine, 9), GURL());
  EXPECT_EQ(DatedIconUrl(GURL("https://example.com/"), nine, 11), GURL());
  EXPECT_EQ(DatedIconUrl(GURL("http://calendar.google.com/"), nine, 11),
            GURL());
  EXPECT_EQ(DatedIconUrl(page, GURL("https://evil.test/calendar_9.ico"), 11),
            GURL());
  EXPECT_EQ(DatedIconUrl(page, GURL("https://calendar.google.com/favicon.ico"),
                         11),
            GURL());
  EXPECT_EQ(DatedIconUrl(page,
                         GURL("https://calendar.google.com/calendar_123.ico"),
                         11),
            GURL());
  EXPECT_EQ(DatedIconUrl(page, GURL("https://calendar.google.com/calendar_.ico"),
                         11),
            GURL());
  EXPECT_EQ(DatedIconUrl(page, GURL("https://calendar.google.com/calendar_ab.ico"),
                         11),
            GURL());
  EXPECT_EQ(DatedIconUrl(page, nine, 0), GURL());
  EXPECT_EQ(DatedIconUrl(page, nine, 32), GURL());
  EXPECT_EQ(DatedIconUrl(page, GURL("not a url"), 11), GURL());
  // Each Calendar account's page gets its own lookup and dated swap (u/1 never keeps yesterday's
  // icon because u/0 took the origin's one lookup); any other site is looked up once per origin.
  EXPECT_EQ(IconBackfillKey(GURL("https://calendar.google.com/calendar/u/1/r#x")),
            "https://calendar.google.com/calendar/u/1/r");
  EXPECT_NE(IconBackfillKey(page),
            IconBackfillKey(GURL("https://calendar.google.com/calendar/u/1/r")));
  EXPECT_EQ(IconBackfillKey(GURL("https://example.com/a")),
            IconBackfillKey(GURL("https://example.com/b")));
  CluIconBackfill backfill(browser()->GetProfile(), base::DoNothing());
  backfill.Version(page);
  backfill.Version(GURL("https://calendar.google.com/calendar/u/1/r"));
  backfill.Version(page);
  EXPECT_EQ(backfill.lookups_for_testing(), 2u);
  backfill.Version(GURL("https://example.com/a"));
  backfill.Version(GURL("https://example.com/b"));
  EXPECT_EQ(backfill.lookups_for_testing(), 3u);
}

// While a Google Calendar row shows, the window arms a timer for the next local midnight; when the date
// changes the icons are looked up again (a new backfill, so a Calendar row's icon becomes today's) and the rows
// republish. No row for Calendar, no timer.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarRowRefreshesWhenTheDateChanges) {
  window().CurrentState();
  EXPECT_FALSE(window().calendar_day_timer_running_for_testing());
  NewTab init;
  init.url = "https://calendar.google.com/calendar/u/0/r";
  init.title = "Calendar";
  const std::string calendar =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Pinned(space(), "", 0), model().NowMs())
          .value();
  model().Commit();
  ASSERT_TRUE(base::test::RunUntil([&] {
    window().CurrentState();
    return window().calendar_day_timer_running_for_testing();
  }));
  // The timer runs on wall time (it re-aims after the Mac sleeps) for just past the next local
  // date, never a midnight already passed (the 25 hour day the clocks go back).
  const base::Time now = base::Time::Now();
  EXPECT_EQ(window().CalendarDayRunTimeForTesting(),
            NextCalendarDay(now) + base::Seconds(1));
  EXPECT_GT(window().CalendarDayRunTimeForTesting(), now + base::Seconds(59));
  EXPECT_LE(window().CalendarDayRunTimeForTesting(), now + base::Hours(26));
  const CluIconBackfill* before = window().icon_backfill_for_testing();
  EXPECT_TRUE(before);
  window().FireCalendarDayForTesting();
  EXPECT_FALSE(window().icon_backfill_for_testing());
  // The republish arms the next midnight and makes a new backfill for the asleep row.
  ASSERT_TRUE(base::test::RunUntil([&] {
    window().CurrentState();
    return window().calendar_day_timer_running_for_testing() &&
           window().icon_backfill_for_testing();
  }));
  EXPECT_FALSE(model().FindContents(calendar));
}

// A page that behaves like Google Calendar, served at https://calendar.google.com by an interceptor (never
// the real Calendar, nothing signed in, nothing reaches Google). Its icon carries today's day (calendar_13.png on the
// 13th; with a query, another image of the same day). It draws a moment after it loads, as Calendar does: the header (the menu
// button and the logo, then Today, < > and the month), Create and the mini month at the card's width, and event chips
// with Calendar's hidden text ("4:30pm to 5pm, Title, November 12, 2026"): yesterday's and today's, so only today's
// may count. `window.expected` is the row's line the page should give ("" late at night, when it has no chip left).
std::string SolidPng(SkColor color) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(color);
  const std::optional<std::vector<uint8_t>> png =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, /*discard_transparency=*/false);
  return png ? std::string(png->begin(), png->end()) : std::string();
}

constexpr char kCalendarFixture[] = R"HTML(<!doctype html>
<title>Example.com - Calendar - Thursday</title>
<style>
  body { margin: 0; font: 14px sans-serif; }
  header { display: flex; align-items: center; height: 56px; padding-left: 16px; }
  #left { display: flex; align-items: center; width: 222px; }
  #menu { width: 48px; height: 48px; }
  #logo { width: 160px; }
  #today { width: 89px; height: 40px; border-radius: 20px; }
  #create { margin: 12px 16px; width: 136px; height: 56px; }
  #month { margin-left: 24px; width: 196px; }
  #month p { margin: 8px 0; height: 20px; }
  #month div { display: grid; grid-template-columns: repeat(7, 28px); height: 24px; }
</style>
<header role="banner"></header>
<main id="side"></main>
<script>
const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
  'November', 'December'];
const long = (d) => months[d.getMonth()] + ' ' + d.getDate() + ', ' + d.getFullYear();
const twelve = (h) => ((h + 11) % 12) + 1;
const now = new Date();
// Today's dated icon, as Calendar serves it.
document.head.insertAdjacentHTML('beforeend', '<link id="icon" rel="icon" href="/calendar_' + now.getDate() + '.png">');
const yesterday = new Date(now.getTime() - 24 * 3600 * 1000);
window.expected = '';
// The week view stands for a page with no Today button at all; the month view is Calendar in German.
const german = location.pathname.endsWith('/r/month');
setTimeout(() => {
  if (!location.pathname.endsWith('/r/week')) document.querySelector('header').innerHTML =
    '<div id="left"><button id="menu" aria-label="Main menu"></button><a id="logo">Calendar</a></div>' +
    (german ? '<div id="center"><button id="today" aria-label="Heute">Heute</button>' +
      '<button aria-label="Vorherige Woche"><i>chevron_left</i></button>' +
      '<button aria-label="N\u00e4chste Woche"><i>chevron_right</i></button>'
    : '<div id="center"><button id="today" aria-label="Today, ' + long(now) + '">Today</button>' +
      '<button aria-label="Previous week">&lt;</button><button aria-label="Next week">&gt;</button>') +
    '<span>' + months[now.getMonth()] + ' ' + now.getFullYear() + '</span></div>';
  // The mini month: November 2026, today the 12th, in its second row.
  let grid = '<p>November 2026</p><div><b>S</b><b>M</b><b>T</b><b>W</b><b>T</b><b>F</b><b>S</b></div>';
  for (let row = 0, day = 1; row < 6; row++) {
    grid += '<div>';
    for (let col = 0; col < 7; col++, day++) {
      grid += day === 12 ? '<b id="todaycell">' + day + '</b>' : '<b>' + (day <= 30 ? day : '') + '</b>';
    }
    grid += '</div>';
  }
  let chips = '';
  if (now.getHours() < 21) {
    const h = now.getHours();
    chips += '<div data-eventchip data-eventid="y">' + twelve(h + 1) + ':00' + (h + 1 < 12 ? 'am' : 'pm') +
      ' to ' + twelve(h + 2) + (h + 2 < 12 ? 'am' : 'pm') + ', Yesterday, ' + long(yesterday) + '</div>';
    chips += '<div data-eventchip data-eventid="t">' + twelve(h + 2) + ':30' + (h + 2 < 12 ? 'am' : 'pm') +
      ' to ' + twelve(h + 3) + (h + 3 < 12 ? 'am' : 'pm') + ', Review, ' + long(now) + '</div>';
    window.expected = 'Event at ' + twelve(h + 2) + ':30 ' + (h + 2 < 12 ? 'AM' : 'PM');
  }
  document.getElementById('side').innerHTML = '<button id="create">Create</button><div id="month">' + grid +
    '</div>' + chips;
}, 400);
</script>)HTML";

// A page that behaves like Google Calendar's companion view (/calendar/u/N/companion, the narrow day view of Google's
// side panel), laid out at the card's measures: hour rows 42 pt apart with their labels ("11 AM"), the red now line,
// today's meetings as colored chips with Calendar's hidden text ("12pm to 1pm, Title, November 13, 2026") and a video
// icon, the gear and + buttons at the bottom right. The day grid draws 400 ms after the page loads, as Calendar does,
// scrolled to midnight until something scrolls it. The html element's lang picks the hour labels Google draws: "en"
// 12-hour ("11 AM"), "ko" ("<AM word> 11<hour word>"), "zh" ("<AM word>11<hour word>"), "de" ("11 Uhr"), "ar"
// (Arabic-Indic digits), "none" (no hour labels: a day view in a shape the card's script does not know). Its
// data-shift attribute draws the now line and the meetings that many hours from the Mac's clock, as Google does for
// an account whose own time zone differs from the Mac's. scripts/chromium/calendar-companion.test.ts runs the day
// grid script on it in headless Chromium. The card does not show Google's companion view (it draws nothing as a
// top-level page); the day grid script gates the hidden day page (kCalendarDayFixture), and this page stays as its
// shape test in every language and clock.
constexpr char kCalendarCompanionFixture[] = R"HTML(<!doctype html>
<html lang="en">
<title>Google Calendar</title>
<style>
  body { margin: 0; background: #f8f9fa; font: 14px/18px sans-serif; color: #3c4043; }
  #grid { position: absolute; inset: 0; overflow-y: auto; }
  #day { position: relative; height: 1008px; }
  .hour { position: absolute; left: 0; right: 0; height: 42px; border-top: 1px solid #e7e8e9; box-sizing: border-box; }
  .hour span { position: absolute; left: 5px; top: 5px; font-size: 12px; color: #70757a; }
  #now { position: absolute; left: 40px; right: 5px; height: 2px; background: #b3261e; }
  #now::before { content: ''; position: absolute; left: -6px; top: -5px; width: 12px; height: 12px;
    border-radius: 6px; background: #b3261e; }
  .chip { position: absolute; border-radius: 4px; background: #f3cfd3; color: #b3261e; padding: 2px 4px;
    box-sizing: border-box; overflow: hidden; font-size: 13px; }
  .chip i { position: absolute; right: 6px; top: 6px; width: 10px; height: 7px; border: 1px solid #b3261e; }
  .a11y { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
  #fab { position: fixed; right: 9px; bottom: 9px; display: flex; gap: 8px; }
  #fab button { width: 32px; height: 32px; border-radius: 16px; border: 0; }
  #settings { background: #e8e8e8; }
  #create { background: #fff; box-shadow: 0 1px 3px rgb(0 0 0 / 30%); }
</style>
<div id="grid"><div id="day"></div></div>
<div id="fab"><button id="settings" aria-label="Settings">&#9881;</button><button id="create"
  aria-label="Create">+</button></div>
<script>
const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
  'November', 'December'];
const now = new Date(Date.now() + Number(document.documentElement.dataset.shift || 0) * 3600000);
const today = months[now.getMonth()] + ' ' + now.getDate() + ', ' + now.getFullYear();
const lang = document.documentElement.lang;
const twelve = (h) => ((h + 11) % 12) + 1;
const label = (h) => lang === 'ko' ? (h < 12 ? '\uc624\uc804 ' : '\uc624\ud6c4 ') + twelve(h) + '\uc2dc'
  : lang === 'zh' ? (h < 12 ? '\u4e0a\u5348' : '\u4e0b\u5348') + twelve(h) + '\u70b9'
  : lang === 'de' ? h + ' Uhr'
  : lang === 'ar' ? String(twelve(h)).replace(/\d/g, (d) => String.fromCharCode(0x660 + Number(d))) +
    (h < 12 ? ' \u0635' : ' \u0645')
  : lang === 'none' ? ''
  : twelve(h) + (h < 12 ? ' AM' : ' PM');
const half = (h) => (((h + 11) % 12) + 1) + (h < 12 ? 'am' : 'pm');
window.expected = '';
// Google draws in animation frames, which a page that is hidden and not captured never gets.
setTimeout(() => requestAnimationFrame(() => {
  let html = '';
  for (let h = 0; h < 24; h++) html += '<div class="hour" style="top:' + h * 42 + 'px">' + (h && label(h) ? '<span>' +
    label(h) + '</span>' : '') + '</div>';
  html += '<div id="now" style="top:' + Math.round((now.getHours() * 60 + now.getMinutes()) * 42 / 60) + 'px"></div>';
  const next = now.getHours() + 1;
  if (next < 24) {
    html += '<div class="chip" data-eventchip data-eventid="a" style="top:' + (next * 42 + 1) +
      'px;left:49px;width:92px;height:40px"><span class="a11y">' + half(next) + ' to ' + half((next + 1) % 24) +
      ', Executive sync, Accepted, ' + today + '</span>Executive sync<i></i></div>';
    html += '<div class="chip" data-eventchip data-eventid="b" style="top:' + (next * 42 + 1) +
      'px;left:143px;width:92px;height:19px"><span class="a11y">' + half(next) + ' to ' + half(next) +
      ', Review, Accepted, ' + today + '</span>Review<i></i></div>';
    window.expected = 'Event at ' + (((next + 11) % 12) + 1) + ':00 ' + (next < 12 ? 'AM' : 'PM');
  }
  document.getElementById('day').innerHTML = html;
}), 400);
</script>)HTML";

// A page that behaves like Google Calendar's day view of today as a top-level page
// (/calendar/u/N/r/day), the page the Calendar card reads its events from. Its markup follows the structure of
// Google's day view, sanitized, with made-up events: a grid with the day's column header and its all-day row, then a
// scroller with the hour labels 48 px apart ("1 AM") and the day's gridcell. Each event chip is a role=button with
// data-eventchip and data-eventid, Google's hidden description first ("12pm to 1pm, Title, Organizer, Accepted, Room,
// November 19, 2026"), then its visible part (aria-hidden): the title, and the time for an event long enough for two
// lines ("12 – 1pm"), or one line "Title, 9:30pm" for a short one. An all-day chip has no time. The grid draws 400 ms
// after the load, as Calendar does, with its chips, or `data-late` ms after it. The html element's lang picks
// how Google writes the times: "en" 12-hour, "en-GB" 24-hour ("12:00 to 13:00"), "de" ("12:00 bis 13:00",
// its word for all day); data-empty draws no chips (a clear day). The events, from the Mac's clock: "Team offsite" all
// day; "Breakfast, with the team" two hours ago (a title with a comma, ended); "Executive sync" for the next hour from
// the next whole hour and "Review" in its first half hour (overlapping); "Standup" for 15 minutes at h+3:30. Those past
// midnight are left out. window.expectedEvents is what the card must list, window.expectedLine the row's next event.
// scripts/chromium/calendar-day.test.ts runs the card's events script on it in headless Chromium.
constexpr char kCalendarDayFixture[] = R"HTML(<!doctype html>
<html lang="en">
<title>Google Calendar - Day</title>
<style>
  body { margin: 0; font: 14px/18px sans-serif; color: #3c4043; background: #fff; }
  header { height: 64px; }
  [role="grid"] { position: absolute; top: 64px; left: 256px; right: 0; bottom: 0; display: flex; flex-direction: column; }
  .head { flex: none; padding-left: 72px; }
  .allday { min-height: 24px; }
  .allday [data-eventchip] { height: 22px; margin: 1px 0; border-radius: 4px; background: #039be5; color: #fff; }
  #grid { position: relative; flex: 1; overflow-y: scroll; }
  .inner { position: relative; height: 1152px; }
  [role="rowheader"] { position: absolute; left: 0; top: 0; width: 64px; height: 100%; }
  .hour { position: absolute; right: 8px; font-size: 10px; color: #70757a; }
  [role="gridcell"].day { position: absolute; left: 72px; right: 8px; top: 0; height: 100%; border-left: 1px solid #dadce0; }
  .chip { position: absolute; box-sizing: border-box; border-radius: 4px; background: #039be5; color: #fff; padding: 2px 6px;
    overflow: hidden; font-size: 12px; }
  .XuJrye { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
</style>
<header role="banner"><div>Calendar</div></header>
<div role="main"><div role="grid" aria-readonly="true">
  <div class="head" role="presentation">
    <div role="columnheader"><h2><div>Thu</div><div id="date"></div></h2></div>
    <div role="row" class="allday"><div role="gridcell" id="allday"><div role="presentation" id="allchips"></div></div></div>
  </div>
  <div id="grid" role="presentation"><div class="inner">
    <div role="rowheader" id="hours"></div>
    <div role="row"><div role="gridcell" class="day"><div role="presentation" id="chips"></div></div></div>
  </div></div>
</div></div>
<script>
const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
  'November', 'December'];
const html = document.documentElement;
const lang = html.lang;
const now = new Date();
const today = months[now.getMonth()] + ' ' + now.getDate() + ', ' + now.getFullYear();
const twelve = (h) => ((h + 11) % 12) + 1;
const half = (m) => (m % 1440 < 720 ? 'am' : 'pm');
const short = (m) => twelve(Math.floor(m / 60) % 24) + (m % 60 ? ':' + String(m % 60).padStart(2, '0') : '');
const clock = (m) => String(Math.floor(m / 60) % 24).padStart(2, '0') + ':' + String(m % 60).padStart(2, '0');
const word = lang === 'de' ? ' bis ' : ' to ';
// The hidden description's time and the visible time, as Google writes them in each clock.
const said = (s, e) => lang === 'en' ? short(s) + half(s) + word + short(e) + half(e) : clock(s) + word + clock(e);
const shown = (s, e) => lang === 'en' ? (half(s) === half(e) ? short(s) : short(s) + half(s)) + ' – ' + short(e) + half(e)
  : clock(s) + ' – ' + clock(e);
const at = (m) => lang === 'en' ? short(m) + half(m) : clock(m);
const h = now.getHours();
const events = [{ title: 'Team offsite', allDay: true }];
if (h >= 2) events.push({ title: 'Breakfast, with the team', start: (h - 2) * 60, end: (h - 1) * 60 });
if (h + 2 <= 24) events.push({ title: 'Executive sync', start: (h + 1) * 60, end: (h + 2) * 60 });
if (h + 1 < 24) events.push({ title: 'Review', start: (h + 1) * 60, end: (h + 1) * 60 + 30 });
if (h + 4 <= 24) events.push({ title: 'Standup', start: (h + 3) * 60 + 30, end: (h + 3) * 60 + 45 });
const drawn = html.dataset.empty ? [] : events;
window.expectedEvents = drawn.map((e) => ({ start: e.allDay ? 0 : e.start, end: e.allDay ? 1440 : e.end, title: e.title,
  allDay: !!e.allDay })).sort((a, b) => (b.allDay - a.allDay) || (a.start - b.start) || (a.end - b.end));
const next = drawn.filter((e) => !e.allDay && e.start >= h * 60 + now.getMinutes()).sort((a, b) => a.start - b.start)[0];
window.expectedLine = next ? 'Event at ' + twelve(Math.floor(next.start / 60)) + ':' +
  String(next.start % 60).padStart(2, '0') + (next.start < 720 ? ' AM' : ' PM') : '';
const chip = (e, i) => {
  const desc = (e.allDay ? (lang === 'de' ? 'Ganztägig' : 'All day') : said(e.start, e.end)) + ', ' + e.title +
    ', Rio Tester, Accepted, No location, ' + today;
  const long = !e.allDay && e.end - e.start >= 45;
  const style = e.allDay ? '' : ' style="top:' + e.start * 0.8 + 'px;height:' + Math.max(e.end - e.start, 15) * 0.8 +
    'px;left:' + (e.title === 'Review' ? '50%' : '0') + ';width:' + (e.title === 'Executive sync' || e.title ===
    'Review' ? '50%' : '100%') + '"';
  return '<div role="button" tabindex="0" data-eventchip="" data-eventid="ev' + i + '" data-opens-details="true" class="' +
    (e.allDay ? '' : 'chip') + '"' + style + '><div class="XuJrye">' + desc + '</div><div aria-hidden="true">' +
    (e.allDay ? '<span>' + e.title + '</span>'
      : long ? '<div><span>' + e.title + '</span></div><div><span>' + shown(e.start, e.end) + '</span></div>'
      : '<div><span>' + e.title + ', ' + at(e.start) + '</span></div>') + '</div></div>';
};
setTimeout(() => requestAnimationFrame(() => {
  document.getElementById('date').textContent = String(now.getDate());
  let hours = '';
  for (let i = 1; i < 24; i++) hours += '<div class="hour" style="top:' + (i * 48 - 6) + 'px"><span>' +
    (lang === 'en' ? twelve(i) + (i < 12 ? ' AM' : ' PM') : clock(i * 60)) + '</span></div>';
  document.getElementById('hours').innerHTML = hours;
  const chips = () => {
    document.getElementById('allchips').innerHTML = drawn.filter((e) => e.allDay).map(chip).join('');
    document.getElementById('chips').innerHTML = drawn.filter((e) => !e.allDay).map((e, i) => chip(e, i + 1)).join('');
  };
  if (html.dataset.late) setTimeout(chips, Number(html.dataset.late));
  else chips();
}), 400);
</script>)HTML";

bool ServeCalendarFixture(content::URLLoaderInterceptor::RequestParams* params) {
  const GURL& url = params->url_request.url;
  // other.test: another site with its own icon (the same page), for a navigation from it to Calendar.
  if (!url.SchemeIs(url::kHttpsScheme) ||
      (url.host() != "calendar.google.com" && url.host() != "other.test")) {
    return false;
  }
  // Dated icons, /calendar_<day>.png: red, or blue with a query (the same day's icon changing).
  if (url.path().starts_with("/calendar_") && url.path().ends_with(".png")) {
    content::URLLoaderInterceptor::WriteResponse(
        "HTTP/1.1 200 OK\nContent-Type: image/png\n\n",
        SolidPng(url.has_query() ? SK_ColorBLUE : SK_ColorRED),
        params->client.get());
    return true;
  }
  // The card's day page (/r/day) is the stand-in day view; the companion fixture stays for the day grid
  // script's shape tests (scripts/chromium/calendar-companion.test.ts).
  content::URLLoaderInterceptor::WriteResponse(
      "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
      url.path().ends_with("/r/day")       ? kCalendarDayFixture
      : url.path().ends_with("/companion") ? kCalendarCompanionFixture
                                           : kCalendarFixture,
      params->client.get());
  return true;
}

// The card's day page for Calendar account `account`.
std::string DayPageUrl(std::string_view account) {
  return base::StrCat(
      {"https://calendar.google.com/calendar/u/", account, "/r/day"});
}

// The open tab hover card in `window`'s state, or nullopt.
std::optional<base::DictValue> OpenHoverCard(CluWindowState& window) {
  const base::DictValue state = window.CurrentState();
  for (const base::Value& s : *state.FindDict("windows")
                                   ->FindDict(window.window_id())
                                   ->FindListByDottedPath("overlay.surfaces")) {
    if (*s.GetDict().FindString("surface") == "tab-hover") {
      return s.GetDict().Clone();
    }
  }
  return std::nullopt;
}

// Whether `card` is the plain card, the row's icon and title.
bool IsPlainCard(const std::optional<base::DictValue>& card) {
  return card && *card->FindStringByDottedPath("props.kind") == "title" &&
         card->FindBoolByDottedPath("props.icon").value_or(false);
}

// The events `card` lists when it is the day view, else nullopt.
std::optional<base::ListValue> DayCardEvents(
    const std::optional<base::DictValue>& card) {
  if (!card || *card->FindStringByDottedPath("props.kind") != "preview") {
    return std::nullopt;
  }
  const base::ListValue* events = card->FindListByDottedPath("props.events");
  return events ? std::optional<base::ListValue>(events->Clone())
                : std::nullopt;
}

// The events a stand-in day page drew (kCalendarDayFixture's window.expectedEvents), as the card's props list them.
base::ListValue ExpectedEvents(content::WebContents* day) {
  return content::EvalJs(day, "window.expectedEvents").ExtractList().Clone();
}

// A pinned Calendar row takes the live tab's own icon, as an image the frame shows (data:), and
// follows it when the page's icon changes, never an older stored one; another day's icon gives today's. Its second line is today's next event, read again until the page has drawn its chips (they arrive after the
// page loads, with no other change to the window): yesterday's chip never counts.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarRowTakesTheLiveIconAndTodaysNextEvent) {
  content::URLLoaderInterceptor interceptor(
      base::BindRepeating(&ServeCalendarFixture));
  base::expected<std::string, std::string> made = window().CreateRow(
      GURL("https://calendar.google.com/calendar/u/0/r"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  content::WebContents* page = Contents(row);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  ASSERT_TRUE(window().TogglePin(row).has_value());
  auto field = [&](const char* name) -> std::optional<std::string> {
    const base::DictValue state = window().CurrentState();
    const std::string* value =
        state.FindDict("tabs")->FindDict(row)->FindString(name);
    return value ? std::optional<std::string>(*value) : std::nullopt;
  };

  ASSERT_TRUE(base::test::RunUntil([&] {
    return field("favicon").value_or("").starts_with("data:image/png;base64,");
  }));
  const std::string first_icon = *field("favicon");
  ASSERT_TRUE(content::ExecJs(
      page,
      "document.getElementById('icon').href = '/calendar_' + new Date().getDate() + '.png?v=2'"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::string icon = field("favicon").value_or("");
    return icon.starts_with("data:image/png;base64,") && icon != first_icon;
  }));
  // A tab whose own icon is another day's (open since then) shows today's
  // icon, fetched and stored for the page (favicon2, "cluIcon=d<today>"), never the tab's.
  ASSERT_TRUE(content::ExecJs(
      page,
      "document.getElementById('icon').href = '/calendar_' + (new Date().getDate() % 28 + 1) + '.png'"));
  base::Time::Exploded now;
  base::Time::Now().LocalExplode(&now);
  const std::string dated =
      base::StrCat({"d", base::NumberToString(now.day_of_month)});
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::string icon = field("favicon").value_or("");
    return icon.starts_with("chrome://favicon2/") &&
           icon.find(dated) != std::string::npos;
  }));

  const std::string expected =
      content::EvalJs(page, "window.expected").ExtractString();
  if (expected.empty()) {
    // After 9 pm the page has no chip left today: the row shows no line.
    EXPECT_EQ(field("subtitle"), std::nullopt);
  } else {
    ASSERT_TRUE(
        base::test::RunUntil([&] { return field("subtitle") == expected; }));
  }
}

// Hovering the Calendar row opens the 240 x 257 card as Rio's own day view of
// today's events for the row's account, whatever view the tab is on. The events are read on the account's hidden
// day page (/calendar/u/0/r/day, the stand-in kCalendarDayFixture with Google's day view markup), which never shows:
// the card is the plain card until the first read answers, then lists exactly the events the page drew, all-day first,
// with the hour rows and the now line drawn by the overlay. Later hovers open on the day view at once with no new
// load; a day page whose renderer died is built again while the card keeps the day it knows.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarCardListsTheDaysEvents) {
  std::atomic<int> day_loads = 0;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.host() == "calendar.google.com" &&
            params->url_request.url.path().ends_with("/r/day")) {
          ++day_loads;
        }
        return ServeCalendarFixture(params);
      }));
  base::expected<std::string, std::string> made = window().CreateRow(
      GURL("https://calendar.google.com/calendar/u/0/r/week"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  content::WebContents* tab = Contents(row);
  ASSERT_TRUE(content::WaitForLoadStop(tab));
  ASSERT_TRUE(window().TogglePin(row).has_value());
  Open("b.html");

  window().Hover(row, gfx::Rect(240, 100, 0, 0));
  EXPECT_TRUE(IsPlainCard(OpenHoverCard(window())));
  content::WebContents* day = shell().live_preview_contents_for_testing();
  ASSERT_TRUE(day);
  EXPECT_NE(day, tab);
  EXPECT_EQ(day->GetVisibleURL(), GURL(DayPageUrl("0")));
  std::optional<base::DictValue> card;
  ASSERT_TRUE(base::test::RunUntil([&] {
    card = OpenHoverCard(window());
    EXPECT_TRUE(IsPlainCard(card) || DayCardEvents(card));
    EXPECT_FALSE(shell().live_preview_shown_for_testing());
    return DayCardEvents(card).has_value();
  }));
  const base::ListValue expected = ExpectedEvents(day);
  EXPECT_EQ(*DayCardEvents(card), expected);
  ASSERT_FALSE(expected.empty());
  EXPECT_EQ(*expected.front().GetDict().FindString("title"), "Team offsite");
  EXPECT_TRUE(card->FindBoolByDottedPath("props.grown").value_or(false));
  EXPECT_FALSE(day->IsLoading());
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  // The overlay draws it: six hour rows from the current hour, the now line, and the all-day event in the band.
  content::WebContents* overlay = shell().passive_contents(2);
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(overlay,
                           "document.querySelectorAll('.clu-day-card "
                           ".clu-day-hour').length")
               .ExtractInt() == 6;
  }));
  EXPECT_EQ(content::EvalJs(overlay, "!!document.querySelector('.clu-day-now')"),
            true);
  EXPECT_EQ(content::EvalJs(overlay,
                            "document.querySelector('.clu-day-all-day')"
                            ".textContent"),
            "Team offsite");

  // CalendarLineSourceOf(): the row's second line comes from its own tab while that is awake
  // (kCalendarFixture's "Review" chip at h+2:30), never from the card's day page (its next event at h+1:00).
  auto subtitle = [&]() -> std::optional<std::string> {
    const base::DictValue state = window().CurrentState();
    const std::string* line =
        state.FindDict("tabs")->FindDict(row)->FindString("subtitle");
    return line ? std::optional<std::string>(*line) : std::nullopt;
  };
  auto shows = [&](const std::string& want) {
    return want.empty() ? !subtitle() : subtitle() == want;
  };
  // The tab is in the background, so its timers may run late: its line is known once it drew its chips.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(tab, "!!document.getElementById('create')")
        .ExtractBool();
  }));
  const std::string from_tab =
      content::EvalJs(tab, "window.expected").ExtractString();
  const std::string from_day =
      content::EvalJs(day, "window.expectedLine").ExtractString();
  ASSERT_TRUE(base::test::RunUntil([&] { return shows(from_tab); }));
  // The tab sleeps (Memory Saver discards it): the line comes from the day page, whose day grid drew.
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(tab)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::URGENT));
  ASSERT_TRUE(Contents(row));
  ASSERT_TRUE(Contents(row)->WasDiscarded());
  ASSERT_TRUE(base::test::RunUntil([&] { return shows(from_day); }));
  // Waking, the row keeps the day page's line while its tab loads and until the tab's own first read gives a line.
  ASSERT_TRUE(window().ActivateRow(row));
  tab = Contents(row);
  ASSERT_TRUE(tab);
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<std::string> line = subtitle();
    if (!from_day.empty() && !from_tab.empty()) {
      EXPECT_TRUE(line.has_value());
    }
    return !tab->IsLoading() && shows(from_tab);
  }));
  Open("b.html");
  // The day page keeps rendering while hidden (a hidden capture), so Google keeps drawing its chips.
  EXPECT_TRUE(day->IsBeingCaptured());
  EXPECT_FALSE(day->IsBeingVisiblyCaptured());
  window().Hover(std::nullopt, std::nullopt);
  EXPECT_TRUE(day->IsBeingCaptured());

  // Later hovers open on the day view at once, from the same page, with no new load.
  const int loads = day_loads;
  for (int hover = 0; hover < 2; ++hover) {
    SCOPED_TRACE(hover);
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    card = OpenHoverCard(window());
    ASSERT_TRUE(DayCardEvents(card));
    EXPECT_EQ(*DayCardEvents(card), expected);
    EXPECT_FALSE(card->FindBoolByDottedPath("props.grown").value_or(false));
    EXPECT_EQ(shell().live_preview_contents_for_testing(), day);
    EXPECT_EQ(shell().live_preview_pages_for_testing(), 1u);
    window().Hover(std::nullopt, std::nullopt);
  }
  EXPECT_EQ(day_loads.load(), loads);
  // A day page whose renderer died is built again; the card keeps showing the day it knows meanwhile.
  content::RenderProcessHost* process = day->GetPrimaryMainFrame()->GetProcess();
  content::RenderProcessHostWatcher crashed(
      process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process->Shutdown(content::RESULT_CODE_KILLED);
  crashed.Wait();
  window().Hover(row, gfx::Rect(240, 100, 0, 0));
  EXPECT_EQ(DayCardEvents(OpenHoverCard(window())), expected);
  content::WebContents* fresh = shell().live_preview_contents_for_testing();
  ASSERT_TRUE(fresh);
  EXPECT_FALSE(fresh->IsCrashed());
  ASSERT_TRUE(content::WaitForLoadStop(fresh));
  EXPECT_EQ(fresh->GetLastCommittedURL(), GURL(DayPageUrl("0")));
  window().Hover(std::nullopt, std::nullopt);
}

// The hidden day page loads again at the Mac's midnight, but "today" is the account's. A page that drew
// the account's day before the account's midnight passed answers stale: the card keeps the day it showed, never an
// empty one, and the page loads again in place, after which the card reads the account's new day from it.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarCardReloadsADayPageFromBeforeTheAccountsMidnight) {
  std::atomic<int> day_loads = 0;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.host() == "calendar.google.com" &&
            params->url_request.url.path().ends_with("/r/day")) {
          ++day_loads;
        }
        return ServeCalendarFixture(params);
      }));
  base::expected<std::string, std::string> made = window().CreateRow(
      GURL("https://calendar.google.com/calendar/u/0/r/week"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
  ASSERT_TRUE(window().TogglePin(row).has_value());
  Open("b.html");
  window().Hover(row, gfx::Rect(240, 100, 0, 0));
  content::WebContents* day = shell().live_preview_contents_for_testing();
  ASSERT_TRUE(day);
  std::optional<base::DictValue> card;
  ASSERT_TRUE(base::test::RunUntil([&] {
    card = OpenHoverCard(window());
    return DayCardEvents(card).has_value();
  }));
  const base::ListValue expected = ExpectedEvents(day);
  ASSERT_FALSE(expected.empty());
  window().Hover(std::nullopt, std::nullopt);
  const int loads = day_loads;
  const int64_t document = day->GetPrimaryMainFrame()->GetNavigationId();

  // Google's now line at the current minute, so the day grid script knows the account's clock (the account in the
  // Mac's zone), and the day the page drew set to the day before, as a page left from before the account's midnight
  // has it. The card draws its own day, so the grid script may not run again before the next read: the zone it would
  // find is set too.
  ASSERT_TRUE(content::ExecJs(day, R"(
    const now = new Date();
    const line = document.createElement('div');
    line.style.cssText = 'position:absolute;left:72px;right:8px;height:2px;background:#ea4335;top:' +
        Math.round((now.getHours() * 60 + now.getMinutes()) * 48 / 60) + 'px';
    document.querySelector('.inner').appendChild(line);
  )"));
  ASSERT_TRUE(content::ExecJs(day, R"(
    const now = new Date();
    window.__cluZoneOffset = 0;
    window.__cluPageDay = new Date(now.getFullYear(), now.getMonth(), now.getDate() - 1).getTime();
  )", content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_CHROME_INTERNAL));

  // The next hover reads it: stale, so the page loads again, and the card keeps the day it knew meanwhile.
  window().Hover(row, gfx::Rect(240, 100, 0, 0));
  ASSERT_TRUE(base::test::RunUntil([&] {
    card = OpenHoverCard(window());
    EXPECT_TRUE(!DayCardEvents(card) || *DayCardEvents(card) == expected);
    return day_loads > loads;
  }));
  EXPECT_EQ(day_loads.load(), loads + 1);
  EXPECT_EQ(shell().live_preview_contents_for_testing(), day);
  ASSERT_TRUE(content::WaitForLoadStop(day));
  EXPECT_NE(day->GetPrimaryMainFrame()->GetNavigationId(), document);
  // The new document drew today: the card reads the day from it, and it stays.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().calendar_day_known_for_testing(DayPageUrl("0")) &&
           DayCardEvents(OpenHoverCard(window())) == expected;
  }));
  EXPECT_EQ(day_loads.load(), loads + 1);
  window().Hover(std::nullopt, std::nullopt);
}

// A pinned Calendar row that is asleep (restored after a relaunch, no page) shows its next event
// without a hover. The window builds the account's day page in the background, hidden and rendering while hidden (a
// hidden capture), so the fixture's animation frame draws its grid and chips, and reads the row's line from it once
// its day grid drew, with no other change to the window. It reads the card's events there too, so the
// first hover opens on the day view at once, from that same page. The row never wakes.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsAsleepCalendarRowShowsItsNextEventWithoutAHover) {
  content::URLLoaderInterceptor interceptor(
      base::BindRepeating(&ServeCalendarFixture));
  NewTab init;
  init.url = "https://calendar.google.com/calendar/u/0/r/week";
  init.title = "Google Calendar";
  const std::string row =
      model()
          .mutable_tree()
          .InsertTab(init, DropTarget::Pinned(space(), "", 0), model().NowMs())
          .value();
  model().Commit();
  content::WebContents* page = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    page = shell().live_preview_page_for_testing(DayPageUrl("0"));
    return page && !page->IsLoading();
  }));
  EXPECT_EQ(page->GetVisibleURL(), GURL(DayPageUrl("0")));
  EXPECT_EQ(page->GetBrowserContext(), browser()->GetProfile());
  EXPECT_TRUE(page->IsBeingCaptured());
  EXPECT_FALSE(page->IsBeingVisiblyCaptured());
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  EXPECT_EQ(shell().live_preview_pages_for_testing(), 1u);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(page, "document.querySelectorAll('.hour').length")
               .ExtractInt() == 23;
  }));
  const std::string expected =
      content::EvalJs(page, "window.expectedLine").ExtractString();
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::DictValue state = window().CurrentState();
    const std::string* line =
        state.FindDict("tabs")->FindDict(row)->FindString("subtitle");
    return expected.empty() ? !line : (line && *line == expected);
  }));
  EXPECT_FALSE(model().FindContents(row));

  // The window read the card's events there too, with no hover; the first hover opens on them at once.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return window().calendar_day_known_for_testing(DayPageUrl("0")); }));
  window().Hover(row, gfx::Rect(240, 100, 0, 0));
  std::optional<base::DictValue> card = OpenHoverCard(window());
  ASSERT_TRUE(DayCardEvents(card));
  EXPECT_EQ(*DayCardEvents(card), ExpectedEvents(page));
  EXPECT_EQ(shell().live_preview_contents_for_testing(), page);
  EXPECT_EQ(shell().live_preview_pages_for_testing(), 1u);
  EXPECT_TRUE(page->IsBeingCaptured());
  EXPECT_FALSE(page->IsBeingVisiblyCaptured());
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  window().Hover(std::nullopt, std::nullopt);
  EXPECT_FALSE(model().FindContents(row));
}

// The card keeps one hidden day page per Calendar account and lists that account's
// own events. The tab moving to another view keeps the page as it is (it is today's day view whatever the tab shows,
// so it never loads again); a second account's row gets its own page and its own events, also when the open card moves
// between the rows; a new day starts over: the page loads again in place, and the card is plain until the new day's
// events are read; offline, the card keeps the day it knows and the error page is never read, and back online the
// same page draws again; a fourth account closes the oldest page.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarCardKeepsAPagePerAccountViewAndDay) {
  // Calendar answers ERR_INTERNET_DISCONNECTED while `offline` (the Mac waking before Wi-Fi is back). Account 1's
  // day page names its all-day event "Personal offsite", so the two accounts' days differ.
  std::atomic<bool> offline = false;
  std::atomic<int> day_loads = 0;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (url.host() != "calendar.google.com") {
          return ServeCalendarFixture(params);
        }
        if (offline) {
          params->client->OnComplete(network::URLLoaderCompletionStatus(
              net::ERR_INTERNET_DISCONNECTED));
          return true;
        }
        if (!url.path().ends_with("/r/day")) {
          return ServeCalendarFixture(params);
        }
        ++day_loads;
        std::string page = kCalendarDayFixture;
        if (url.path() == "/calendar/u/1/r/day") {
          base::ReplaceSubstringsAfterOffset(&page, 0, "Team offsite",
                                             "Personal offsite");
        }
        content::URLLoaderInterceptor::WriteResponse(
            "HTTP/1.1 200 OK\nContent-Type: text/html\n\n", page,
            params->client.get());
        return true;
      }));
  auto pinned_row = [&](const char* url) {
    base::expected<std::string, std::string> made =
        window().CreateRow(GURL(url), std::nullopt, /*activate=*/true);
    EXPECT_TRUE(made.has_value());
    const std::string row = made.value();
    EXPECT_TRUE(content::WaitForLoadStop(Contents(row)));
    EXPECT_TRUE(window().TogglePin(row).has_value());
    return row;
  };
  // Hovers `row` until its card is the day view; returns its events.
  auto hover_day = [&](const std::string& row) -> std::optional<base::ListValue> {
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    std::optional<base::ListValue> events;
    EXPECT_TRUE(base::test::RunUntil([&] {
      events = DayCardEvents(OpenHoverCard(window()));
      return events.has_value();
    }));
    return events;
  };
  auto first_title = [](const std::optional<base::ListValue>& events) {
    return events && !events->empty()
               ? *events->front().GetDict().FindString("title")
               : std::string();
  };
  const std::string work =
      pinned_row("https://calendar.google.com/calendar/u/0/r");
  Open("b.html");
  std::optional<base::ListValue> events = hover_day(work);
  content::WebContents* drawn = shell().live_preview_contents_for_testing();
  ASSERT_TRUE(drawn);
  EXPECT_EQ(drawn->GetLastCommittedURL(), GURL(DayPageUrl("0")));
  EXPECT_EQ(events, ExpectedEvents(drawn));
  EXPECT_EQ(first_title(events), "Team offsite");
  window().Hover(std::nullopt, std::nullopt);

  // (1) The tab goes to next week, then to Month: the card is today's day either way, at once, from the same page,
  // never loaded again.
  const int loads = day_loads;
  for (const char* view :
       {"https://calendar.google.com/calendar/u/0/r/week/2026/11/20",
        "https://calendar.google.com/calendar/u/0/r/month"}) {
    SCOPED_TRACE(view);
    ASSERT_TRUE(content::NavigateToURL(Contents(work), GURL(view)));
    window().Hover(work, gfx::Rect(240, 100, 0, 0));
    EXPECT_EQ(DayCardEvents(OpenHoverCard(window())), events);
    EXPECT_EQ(shell().live_preview_contents_for_testing(), drawn);
    EXPECT_FALSE(drawn->IsLoading());
    EXPECT_EQ(shell().live_preview_pages_for_testing(), 1u);
    window().Hover(std::nullopt, std::nullopt);
  }
  EXPECT_EQ(day_loads.load(), loads);

  // (2) A second account's row gets its own page and its own day; the open card moving between the rows lists each
  // row's own account's events at once, never the other's.
  const std::string personal =
      pinned_row("https://calendar.google.com/calendar/u/1/r");
  Open("b.html");
  std::optional<base::ListValue> personal_events = hover_day(personal);
  content::WebContents* second = shell().live_preview_contents_for_testing();
  ASSERT_NE(second, drawn);
  EXPECT_EQ(second->GetLastCommittedURL(), GURL(DayPageUrl("1")));
  EXPECT_EQ(first_title(personal_events), "Personal offsite");
  EXPECT_EQ(shell().live_preview_pages_for_testing(), 2u);
  for (const std::string& row : {work, personal, work}) {
    SCOPED_TRACE(row);
    window().Hover(row, gfx::Rect(240, row == personal ? 140 : 100, 0, 0));
    EXPECT_EQ(DayCardEvents(OpenHoverCard(window())),
              row == work ? events : personal_events);
    EXPECT_EQ(shell().live_preview_contents_for_testing(),
              row == work ? drawn : second);
  }
  window().Hover(std::nullopt, std::nullopt);

  // (3) A new day (the window's midnight timer): every account starts over. The kept page that drew yesterday loads
  // again in place, and the card is plain until the new day's events are read.
  shell().set_live_preview_day_for_testing(
      (base::Time::Now().LocalMidnight() - base::Hours(12)).LocalMidnight());
  window().FireCalendarDayForTesting();
  EXPECT_TRUE(drawn->IsLoading());
  EXPECT_FALSE(window().calendar_day_known_for_testing(DayPageUrl("0")));
  window().Hover(work, gfx::Rect(240, 100, 0, 0));
  EXPECT_TRUE(IsPlainCard(OpenHoverCard(window())));
  EXPECT_EQ(hover_day(work), events);
  EXPECT_EQ(shell().live_preview_contents_for_testing(), drawn);
  window().Hover(std::nullopt, std::nullopt);

  // (4) Offline after a wake: the page's reload commits Chromium's error page, which is never read; the card keeps the
  // day it knows. Back online, the next hover loads the same page again and reads it.
  offline = true;
  content::TestNavigationObserver reloaded(drawn);
  drawn->GetController().Reload(content::ReloadType::NORMAL, false);
  reloaded.Wait();
  EXPECT_TRUE(drawn->GetPrimaryMainFrame()->IsErrorDocument());
  window().Hover(work, gfx::Rect(240, 100, 0, 0));
  EXPECT_EQ(DayCardEvents(OpenHoverCard(window())), events);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return shell().live_preview_gave_up_for_testing(DayPageUrl("0"));
  }));
  EXPECT_EQ(DayCardEvents(OpenHoverCard(window())), events);
  window().Hover(std::nullopt, std::nullopt);
  offline = false;
  window().Hover(work, gfx::Rect(240, 100, 0, 0));
  EXPECT_EQ(shell().live_preview_contents_for_testing(), drawn);
  ASSERT_TRUE(content::WaitForLoadStop(drawn));
  EXPECT_FALSE(drawn->GetPrimaryMainFrame()->IsErrorDocument());
  EXPECT_EQ(DayCardEvents(OpenHoverCard(window())), events);
  window().Hover(std::nullopt, std::nullopt);

  // A third and a fourth account: at most 3 kept pages, the one hovered longest ago (account 1) closed.
  for (const char* url : {"https://calendar.google.com/calendar/u/2/r",
                          "https://calendar.google.com/calendar/u/3/r"}) {
    const std::string row = pinned_row(url);
    Open("b.html");
    ASSERT_TRUE(hover_day(row));
    window().Hover(std::nullopt, std::nullopt);
  }
  EXPECT_EQ(shell().live_preview_pages_for_testing(), kLivePreviewKeptPages);
  window().Hover(personal, gfx::Rect(240, 100, 0, 0));
  EXPECT_NE(shell().live_preview_contents_for_testing(), second);
  window().Hover(std::nullopt, std::nullopt);
}

// The card's events are read in any clock Google writes them in: 24-hour times ("12:00 to 13:00") and
// German ("12:00 bis 13:00"). A day page in a shape the day grid script does not know (no hour labels) is read once it
// has been drawn for kLivePreviewFallbackChecks checks: its events show, never the bare frame and never a guess.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarCardShowsInAnyLanguageAndWithoutToday) {
  static constexpr std::array<const char*, 3> kLangs = {"en-GB", "de", "none"};
  std::atomic<size_t> lang = 0;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (!url.SchemeIs(url::kHttpsScheme) ||
            url.host() != "calendar.google.com" ||
            !url.path().ends_with("/r/day")) {
          return ServeCalendarFixture(params);
        }
        std::string page = kCalendarDayFixture;
        if (std::string_view(kLangs[lang]) == "none") {
          base::ReplaceFirstSubstringAfterOffset(
              &page, 0, "for (let i = 1; i < 24; i++)",
              "for (let i = 1; i < 1; i++)");
        } else {
          base::ReplaceFirstSubstringAfterOffset(
              &page, 0, "<html lang=\"en\">",
              base::StrCat({"<html lang=\"", kLangs[lang], "\">"}));
        }
        content::URLLoaderInterceptor::WriteResponse(
            "HTTP/1.1 200 OK\nContent-Type: text/html\n\n", page,
            params->client.get());
        return true;
      }));
  for (size_t i = 0; i < std::size(kLangs); ++i) {
    const std::string_view which = kLangs[i];
    SCOPED_TRACE(which);
    lang = i;
    // One account per language, so each loads its own page.
    const std::string account = base::NumberToString(i);
    base::expected<std::string, std::string> made = window().CreateRow(
        GURL(base::StrCat(
            {"https://calendar.google.com/calendar/u/", account, "/r/week"})),
        std::nullopt, /*activate=*/true);
    ASSERT_TRUE(made.has_value());
    const std::string row = made.value();
    ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
    ASSERT_TRUE(window().TogglePin(row).has_value());
    Open("b.html");

    const base::ElapsedTimer waited;
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    content::WebContents* day = shell().live_preview_contents_for_testing();
    ASSERT_TRUE(day);
    EXPECT_EQ(day->GetVisibleURL(), GURL(DayPageUrl(account)));
    std::optional<base::ListValue> events;
    ASSERT_TRUE(base::test::RunUntil([&] {
      const std::optional<base::DictValue> card = OpenHoverCard(window());
      EXPECT_TRUE(IsPlainCard(card) || DayCardEvents(card));
      events = DayCardEvents(card);
      return events.has_value();
    }));
    EXPECT_EQ(*events, ExpectedEvents(day));
    if (which == "none") {
      // Never the grid: read after the fallback, counted from the page's load.
      EXPECT_EQ(content::EvalJs(day, "document.querySelectorAll('.hour').length"),
                0);
      EXPECT_GE(waited.Elapsed(),
                kLivePreviewFallbackChecks * kLivePreviewCheckEvery);
    } else {
      EXPECT_EQ(content::EvalJs(day, "document.documentElement.lang"),
                std::string(which));
    }
    window().Hover(std::nullopt, std::nullopt);
  }
}

// What Google answers for the card's day page in the tests below.
enum class DayAnswer {
  // The stand-in day page (kCalendarDayFixture).
  kDay,
  // The day page with no event today at all.
  kEmptyDay,
  // The day page drawing its chips 1.5 s after its hour grid, as Google may.
  kLateChips,
  // Signed out: Google sends the day page to its sign-in page.
  kSignedOut,
  // No network: Chromium's error page.
  kOffline,
  // A page that never draws anything, as Google's companion view does as a top-level page.
  kBlank,
};

// Answers the card's day page (/r/day) as `answer` says, the stand-in sign-in page for
// accounts.google.com, and anything else with ServeCalendarFixture().
bool ServeDayAnswer(content::URLLoaderInterceptor::RequestParams* params,
                    DayAnswer answer) {
  const GURL& url = params->url_request.url;
  if (url.SchemeIs(url::kHttpsScheme) && url.host() == "accounts.google.com") {
    content::URLLoaderInterceptor::WriteResponse(
        "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
        "<!doctype html><title>Sign in - Google Accounts</title><p>Sign in to "
        "continue to Google Calendar</p>",
        params->client.get());
    return true;
  }
  if (!url.SchemeIs(url::kHttpsScheme) || url.host() != "calendar.google.com" ||
      !url.path().ends_with("/r/day")) {
    return ServeCalendarFixture(params);
  }
  std::string page = kCalendarDayFixture;
  switch (answer) {
    case DayAnswer::kDay:
      break;
    case DayAnswer::kEmptyDay:
      base::ReplaceFirstSubstringAfterOffset(
          &page, 0, "<html lang=\"en\">", "<html lang=\"en\" data-empty=\"1\">");
      break;
    case DayAnswer::kLateChips:
      base::ReplaceFirstSubstringAfterOffset(
          &page, 0, "<html lang=\"en\">", "<html lang=\"en\" data-late=\"1500\">");
      break;
    case DayAnswer::kSignedOut:
      page =
          "<!doctype html><script>location.replace('https://"
          "accounts.google.com/ServiceLogin?service=cl&continue=' + "
          "encodeURIComponent(location.href))</script>";
      break;
    case DayAnswer::kOffline:
      params->client->OnComplete(
          network::URLLoaderCompletionStatus(net::ERR_INTERNET_DISCONNECTED));
      return true;
    case DayAnswer::kBlank:
      page = "<!doctype html><title>Google Calendar</title><body></body>";
      break;
  }
  content::URLLoaderInterceptor::WriteResponse(
      "HTTP/1.1 200 OK\nContent-Type: text/html\n\n", page,
      params->client.get());
  return true;
}

// Late in the evening, or on a day with no meeting at all, the Calendar card is
// the day view, never an empty box: its hour rows and the now line on the current hour, with "Nothing else today" in
// its top band. A day whose chips Google draws a while after its hour grid never shows as empty first: an empty answer
// counts only once the page has had kCalendarDayEmptyWait to draw them.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarCardShowsTheDayWithNothingLeft) {
  std::atomic<DayAnswer> answer = DayAnswer::kEmptyDay;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        return ServeDayAnswer(params, answer);
      }));
  for (const DayAnswer day : {DayAnswer::kEmptyDay, DayAnswer::kLateChips}) {
    answer = day;
    // One account each, so each loads its own page.
    const std::string account = base::NumberToString(static_cast<int>(day));
    SCOPED_TRACE(account);
    base::expected<std::string, std::string> made = window().CreateRow(
        GURL(base::StrCat(
            {"https://calendar.google.com/calendar/u/", account, "/r"})),
        std::nullopt, /*activate=*/true);
    ASSERT_TRUE(made.has_value());
    const std::string row = made.value();
    ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
    ASSERT_TRUE(window().TogglePin(row).has_value());
    Open("b.html");
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    content::WebContents* page = shell().live_preview_contents_for_testing();
    ASSERT_TRUE(page);
    // Plain until an answer counts; the day view lists exactly what the page drew, never an empty day first.
    std::optional<base::ListValue> events;
    ASSERT_TRUE(base::test::RunUntil([&] {
      const std::optional<base::DictValue> card = OpenHoverCard(window());
      EXPECT_TRUE(IsPlainCard(card) || DayCardEvents(card));
      events = DayCardEvents(card);
      if (events && day == DayAnswer::kLateChips) {
        EXPECT_FALSE(events->empty());
      }
      return events.has_value();
    }));
    EXPECT_EQ(*events, ExpectedEvents(page));
    EXPECT_EQ(events->empty(), day == DayAnswer::kEmptyDay);
    // The overlay draws the hour rows and the now line; the clear day says so in the band. The late day still has its
    // meeting at h+1 before 11 PM.
    content::WebContents* overlay = shell().passive_contents(2);
    ASSERT_TRUE(overlay);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return content::EvalJs(overlay,
                             "document.querySelectorAll('.clu-day-hour')."
                             "length")
                 .ExtractInt() == 6;
    }));
    EXPECT_EQ(
        content::EvalJs(overlay, "!!document.querySelector('.clu-day-now')"),
        true);
    const int hour = content::EvalJs(page, "new Date().getHours()").ExtractInt();
    const std::string nothing =
        content::EvalJs(overlay,
                        "document.querySelector('.clu-day-nothing')"
                        "?.textContent ?? ''")
            .ExtractString();
    if (day == DayAnswer::kEmptyDay) {
      EXPECT_EQ(nothing, "Nothing else today");
    } else if (hour < 23) {
      EXPECT_EQ(nothing, "");
    }
    window().Hover(std::nullopt, std::nullopt);
  }
}

// A Calendar card whose day page can never be read (signed out, offline, a page that draws nothing, as
// Google's companion view does as a top-level page) is never a white box and never shows a page: the card is the
// plain card, the row's icon and title, from the first hover on, and the next hover opens plain at once while
// the page tries again behind it. When Google answers again, the plain card becomes the day view in the same hover.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarCardThatCannotShowIsPlain) {
  std::atomic<DayAnswer> answer = DayAnswer::kSignedOut;
  std::atomic<int> day_loads = 0;
  std::string signed_out;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.host() == "calendar.google.com" &&
            params->url_request.url.path().ends_with("/r/day")) {
          ++day_loads;
        }
        return ServeDayAnswer(params, answer);
      }));
  auto plain = [&] { return IsPlainCard(OpenHoverCard(window())); };

  for (const DayAnswer cannot :
       {DayAnswer::kSignedOut, DayAnswer::kOffline, DayAnswer::kBlank}) {
    answer = cannot;
    const std::string account = base::NumberToString(static_cast<int>(cannot));
    SCOPED_TRACE(account);
    base::expected<std::string, std::string> made = window().CreateRow(
        GURL(base::StrCat(
            {"https://calendar.google.com/calendar/u/", account, "/r"})),
        std::nullopt, /*activate=*/true);
    ASSERT_TRUE(made.has_value());
    const std::string row = made.value();
    ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
    ASSERT_TRUE(window().TogglePin(row).has_value());
    Open("b.html");
    if (cannot == DayAnswer::kSignedOut) {
      signed_out = row;
    }

    // Plain from the first frame of the first hover while the page gets ready, and still plain once it gave up;
    // no page ever showed.
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    EXPECT_TRUE(plain());
    ASSERT_TRUE(base::test::RunUntil([&] {
      EXPECT_TRUE(plain());
      EXPECT_FALSE(shell().live_preview_shown_for_testing());
      return shell().live_preview_gave_up_for_testing(DayPageUrl(account));
    }));
    std::optional<base::DictValue> open = OpenHoverCard(window());
    ASSERT_TRUE(open);
    EXPECT_EQ(open->FindDoubleByDottedPath("rect.height").value_or(0), 28 + 16);
    EXPECT_FALSE(open->FindStringByDottedPath("props.title")->empty());
    EXPECT_EQ(*open->FindStringByDottedPath("props.tabId"), row);
    EXPECT_FALSE(window().calendar_day_known_for_testing(DayPageUrl(account)));
    window().Hover(std::nullopt, std::nullopt);

    // The next hover is plain at once, and the page tries again behind it.
    const int loads = day_loads;
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    EXPECT_TRUE(plain());
    if (cannot != DayAnswer::kBlank) {
      // Signed out or offline loads again; a drawn-nothing page is checked again in place.
      ASSERT_TRUE(base::test::RunUntil([&] { return day_loads > loads; }));
    }
    EXPECT_FALSE(shell().live_preview_shown_for_testing());
    window().Hover(std::nullopt, std::nullopt);
  }

  // Signed in again: the signed-out account's plain card becomes the day view in the same hover, with its events.
  answer = DayAnswer::kDay;
  window().Hover(signed_out, gfx::Rect(240, 100, 0, 0));
  EXPECT_TRUE(plain());
  std::optional<base::DictValue> card;
  ASSERT_TRUE(base::test::RunUntil([&] {
    card = OpenHoverCard(window());
    return DayCardEvents(card).has_value();
  }));
  content::WebContents* day = shell().live_preview_page_for_testing(
      DayPageUrl(base::NumberToString(static_cast<int>(DayAnswer::kSignedOut))));
  ASSERT_TRUE(day);
  EXPECT_EQ(*DayCardEvents(card), ExpectedEvents(day));
  EXPECT_TRUE(card->FindBoolByDottedPath("props.grown").value_or(false));
  EXPECT_FALSE(shell().live_preview_shown_for_testing());
  window().Hover(std::nullopt, std::nullopt);

  // Signed out again after its events were known: the next hover is plain, never the day it knew.
  answer = DayAnswer::kSignedOut;
  day->GetController().Reload(content::ReloadType::NORMAL, false);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return day->GetLastCommittedURL().host() == "accounts.google.com" &&
           !day->IsLoading();
  }));
  window().Hover(signed_out, gfx::Rect(240, 100, 0, 0));
  EXPECT_TRUE(plain());
  EXPECT_FALSE(DayCardEvents(OpenHoverCard(window())).has_value());
  window().Hover(std::nullopt, std::nullopt);
}

// The first hover of a Calendar row is never a bare white frame. Sampled every 16 ms for the first second, in the
// window state and in the overlay's own document: the card is the plain card (the row's icon and title) while its
// events are read, and the day view only with its hour rows drawn. Signed in (the stand-in day page), the plain card
// turns into the day view in place (`grown`, no grow) once the events are read; signed out or offline it stays plain,
// and the page gives up at its first load, not after 5 s.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsCalendarFirstHoverIsNeverABareFrame) {
  std::atomic<DayAnswer> answer = DayAnswer::kDay;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        return ServeDayAnswer(params, answer);
      }));
  for (const DayAnswer first :
       {DayAnswer::kDay, DayAnswer::kSignedOut, DayAnswer::kOffline}) {
    answer = first;
    const std::string account = base::NumberToString(static_cast<int>(first));
    SCOPED_TRACE(account);
    base::expected<std::string, std::string> made = window().CreateRow(
        GURL(base::StrCat(
            {"https://calendar.google.com/calendar/u/", account, "/r"})),
        std::nullopt, /*activate=*/true);
    ASSERT_TRUE(made.has_value());
    const std::string row = made.value();
    ASSERT_TRUE(content::WaitForLoadStop(Contents(row)));
    ASSERT_TRUE(window().TogglePin(row).has_value());
    Open("b.html");
    const std::string live_url = DayPageUrl(account);
    ASSERT_FALSE(shell().live_preview_page_for_testing(live_url));

    const base::ElapsedTimer hover;
    window().Hover(row, gfx::Rect(240, 100, 0, 0));
    content::WebContents* overlay = shell().passive_contents(2);
    ASSERT_TRUE(overlay);
    int samples = 0;
    int plain_samples = 0;
    std::optional<base::TimeDelta> day_at;
    std::optional<base::TimeDelta> gave_up_at;
    // One look at the card: never a day card without its day, in the state or in the overlay's document.
    auto sample = [&] {
      const std::optional<base::DictValue> open = OpenHoverCard(window());
      ASSERT_TRUE(open);
      ++samples;
      if (DayCardEvents(open)) {
        EXPECT_TRUE(open->FindBoolByDottedPath("props.grown").value_or(false));
        day_at = day_at.value_or(hover.Elapsed());
      } else {
        EXPECT_TRUE(IsPlainCard(open))
            << "not the plain card at " << hover.Elapsed();
        EXPECT_FALSE(open->FindStringByDottedPath("props.title")->empty());
        ++plain_samples;
      }
      EXPECT_EQ(content::EvalJs(overlay, R"JS((() => {
        const card = document.querySelector('.clu-live-card');
        return !card || card.querySelectorAll('.clu-day-hour').length === 6;
      })())JS"),
                true)
          << "bare frame drawn at " << hover.Elapsed();
      EXPECT_FALSE(shell().live_preview_shown_for_testing());
      if (!gave_up_at && shell().live_preview_gave_up_for_testing(live_url)) {
        gave_up_at = hover.Elapsed();
      }
    };
    auto next_sample = [&] {
      base::RunLoop wait;
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, wait.QuitClosure(), base::Milliseconds(16));
      wait.Run();
      sample();
    };
    // The first frame: plain, before any task ran.
    sample();
    EXPECT_EQ(plain_samples, 1);
    while (hover.Elapsed() < base::Seconds(1)) {
      next_sample();
    }
    EXPECT_GT(samples, 5);
    if (first == DayAnswer::kDay) {
      // Read on a fast stand-in within the second, else soon after; the swap kept every sample clean.
      while (!day_at) {
        ASSERT_LT(hover.Elapsed(), base::Seconds(20));
        next_sample();
      }
      ASSERT_TRUE(base::test::RunUntil([&] {
        return content::EvalJs(overlay,
                               "!!document.querySelector('.clu-live-card"
                               "[data-grown] .clu-day-hour')")
            .ExtractBool();
      }));
    } else {
      EXPECT_FALSE(day_at);
      EXPECT_EQ(plain_samples, samples);
      while (!gave_up_at) {
        ASSERT_LT(hover.Elapsed(), base::Seconds(20));
        next_sample();
      }
      // Known at its first load (a check every 100 ms), far before the 5 s 1858 waited.
      EXPECT_LT(*gave_up_at, base::Seconds(3));
    }
    window().Hover(std::nullopt, std::nullopt);
  }
}

// While a navigation to Calendar is pending, the row's icon is never the previous site's live icon
// as a data: URL; it answers by the visible URL, as for any page. Once Calendar commits, the live icon applies.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsPendingCalendarNavigationKeepsTheIconByUrl) {
  content::URLLoaderInterceptor interceptor(
      base::BindRepeating(&ServeCalendarFixture));
  base::expected<std::string, std::string> made = window().CreateRow(
      GURL("https://other.test/"), std::nullopt, /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  content::WebContents* page = Contents(row);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  // The other site's icon has arrived: the entry the row reads has a valid image.
  ASSERT_TRUE(base::test::RunUntil([&] {
    content::NavigationEntry* entry =
        page->GetController().GetLastCommittedEntry();
    return entry && entry->GetFavicon().valid &&
           !entry->GetFavicon().image.IsEmpty();
  }));
  auto favicon = [&] {
    const base::DictValue state = window().CurrentState();
    const std::string* value =
        state.FindDict("tabs")->FindDict(row)->FindString("favicon");
    return value ? *value : std::string();
  };
  EXPECT_FALSE(favicon().starts_with("data:"));

  // The navigation to Calendar is held at its request: Calendar is the visible URL, other.test the committed page.
  const GURL calendar("https://calendar.google.com/calendar/u/0/r");
  content::TestNavigationManager pending(page, calendar);
  page->GetController().LoadURL(calendar, content::Referrer(),
                                ui::PAGE_TRANSITION_TYPED, std::string());
  ASSERT_TRUE(pending.WaitForRequestStart());
  ASSERT_EQ(page->GetVisibleURL(), calendar);
  EXPECT_FALSE(favicon().starts_with("data:"));
  ASSERT_TRUE(pending.WaitForNavigationFinished());
  ASSERT_TRUE(content::WaitForLoadStop(page));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return favicon().starts_with("data:image/png;base64,"); }));
}

// A Calendar row whose page shows no event left today is read again every 5 s only for a while
// after the page loads, then every 30 s like any Calendar row, so an empty evening never wakes the window every 5 s.
IN_PROC_BROWSER_TEST_F(CluTabsBrowserTest, CluTabsEmptyCalendarRowBacksOffItsReads) {
  content::URLLoaderInterceptor interceptor(
      base::BindRepeating(&ServeCalendarFixture));
  // The fixture's chips depend on the hour, so the page is emptied before the row is pinned (and read).
  base::expected<std::string, std::string> made = window().CreateRow(
      GURL("https://calendar.google.com/calendar/u/0/r/week"), std::nullopt,
      /*activate=*/true);
  ASSERT_TRUE(made.has_value());
  const std::string row = made.value();
  content::WebContents* page = Contents(row);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  ASSERT_TRUE(content::ExecJs(
      page, "document.body.textContent = '';"));
  ASSERT_TRUE(window().TogglePin(row).has_value());
  // Within the page's first minute an empty answer is asked again in 5 s.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().calendar_read_delay_for_testing() == base::Seconds(5);
  }));

  // Past the retry window (none here), the next read waits the full 30 s from the last read (not from the
  // snapshot that found it too early).
  window().set_calendar_retry_window_for_testing(base::TimeDelta());
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<base::TimeDelta> delay =
        window().calendar_read_delay_for_testing();
    return delay && *delay > base::Seconds(5);
  }));
  EXPECT_LE(*window().calendar_read_delay_for_testing(), base::Seconds(30));

  // One timer serves every Calendar row. A row that needs a read sooner than the armed one (here the
  // same row, back in its retry window) brings the timer forward instead of waiting out the 30 s.
  window().set_calendar_retry_window_for_testing(base::Hours(1));
  window().MarkDirty();
  window().CurrentState();
  ASSERT_TRUE(window().calendar_read_delay_for_testing());
  EXPECT_LE(*window().calendar_read_delay_for_testing(), base::Seconds(5));
}

}  // namespace
}  // namespace clu
