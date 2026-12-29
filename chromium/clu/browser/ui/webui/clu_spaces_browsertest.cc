// Copyright 2026 The Rio Authors. All rights reserved.

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/base_paths.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/process/process.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/sessions/session_service_test_helper.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/multitask/clu_multitask_hooks.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/spaces/clu_spaces_prefs.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_look.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/views/frame/clu_shell_hooks.h"
#include "clu/browser/ui/webui/clu_haptic.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_space_menu.h"
#if BUILDFLAG(IS_MAC)
#include "clu/browser/ui/webui/clu_menu_appearance.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_peek.h"
#endif
#include "ui/views/controls/webview/webview.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_data_handlers.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_sidebar_peek.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/core/command_storage_manager.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/fullscreen_types.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_launcher.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// Spaces with real Chromium profiles, real windows, the real frame WebUI and the handlers the bridge calls.
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

bool IsOk(const mojom::CallResultPtr& result) {
  return result && result->is_value_json();
}

// Hides Chromium's Profile Picker once its page has loaded on its System Profile. Hidden while that profile still
// loads, the profile is left with no keep-alive and goes, and upstream's BackgroundModeManager::OnExtensionsReady then
// reaches it after its shutdown: a FATAL. A person cannot close the picker before its window shows.
void HideProfilePickerOnceLoaded() {
  ASSERT_TRUE(base::test::RunUntil([] {
    views::WebView* view = ProfilePicker::GetWebViewForTesting();
    content::WebContents* page = view ? view->GetWebContents() : nullptr;
    return page && !page->GetLastCommittedURL().is_empty() &&
           !page->IsLoading();
  }));
  ProfilePicker::Hide();
  ASSERT_TRUE(base::test::RunUntil([] { return !ProfilePicker::IsOpen(); }));
}

std::string Reason(const mojom::CallResultPtr& result) {
  return result && result->is_error()
             ? result->get_error()->reason.value_or(std::string())
             : std::string();
}

base::DictValue ValueOf(const mojom::CallResultPtr& result) {
  std::optional<base::Value> value =
      base::JSONReader::Read(result->get_value_json(), base::JSON_PARSE_RFC);
  return value && value->is_dict() ? std::move(value->GetDict())
                                   : base::DictValue();
}

mojom::DropTargetPtr TodayOf(const std::string& space, int index) {
  return mojom::DropTarget::NewToday(
      mojom::DropTargetToday::New("today", space, index, std::nullopt));
}

constexpr char kStateLog[] = R"(
  new Promise(resolve => {
    const slider = document.querySelector('.clu-space-slider');
    const seen = [];
    const start = performance.now();
    new MutationObserver(() => {
      seen.push(slider.dataset.state);
      if (slider.dataset.state === 'idle' && seen.includes('settling')) {
        resolve({seen, ms: Math.round(performance.now() - start),
                 reduced: document.documentElement.dataset.reducedMotion});
      }
    }).observe(slider, {attributes: true, attributeFilter: ['data-state']});
    window.__cluSliderReady = true;
  }))";

class CluSpacesBrowserTest : public InProcessBrowserTest {
 protected:
  static constexpr char kFixedOrigin[] = "http://probe.clu.test/";

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // The Mac's own reduce-motion setting must not change what the tests see.
    gfx::Animation::SetPrefersReducedMotionForTesting(false);
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    // /slow?N: a page that paints only after N seconds.
    net::test_server::RegisterDefaultHandlers(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    // The first window of a relaunch can be a Blank Window, which has no model.
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return window().model() || window().is_blank(); }));
    ASSERT_TRUE(content::WaitForLoadStop(shell().frame_contents()));
    ASSERT_TRUE(spaces());
    // The registry adopted the startup profile with its Home space.
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !spaces()->list().spaces().empty() &&
             spaces()->LoadedModel(ProfileId());
    }));
  }

  void TearDownOnMainThread() override {
    fixed_origin_.reset();
    CluWindowFade::SetTickObserverForTesting({});
    CluWindowFade::SetPaintGateForTesting({});
    gfx::Animation::SetPrefersReducedMotionForTesting(false);
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluSpacesService* spaces() { return CluSpacesService::Get(); }
  CluShell& shell() { return *CluShell::From(browser()); }
  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }
  CluModelService& model() { return *window().model(); }
  std::string ProfileId() { return spaces()->ProfileIdOf(browser()->GetProfile()); }
  std::vector<std::string> Order() { return spaces()->list().Order(); }

  GURL Url(const std::string& page) {
    return embedded_test_server()->GetURL(base::StrCat({"/", page}));
  }

  // localStorage is per origin, port included, and the test server takes a new port on every launch: data that must
  // survive a restart is stored at one fixed origin, served from clu/test/data.
  GURL FixedOriginUrl(const std::string& page) {
    if (!fixed_origin_) {
      fixed_origin_ =
          content::URLLoaderInterceptor::ServeFilesFromDirectoryAtOrigin(
              "clu/test/data", GURL(kFixedOrigin));
    }
    return GURL(base::StrCat({kFixedOrigin, page}));
  }

  // A space on `profile_id` (the window's profile when empty), made through the handler: the window switches to it.
  std::string Create(CluWindowState& w,
                     const std::string& name,
                     std::optional<std::string> profile_id = std::nullopt) {
    CluSpacesHandler handler(w.GetWeakPtr());
    CallFuture result;
    handler.Create(mojom::SpacesCreateInput::New(name, nullptr, std::nullopt,
                                                 std::move(profile_id)),
                   result.GetCallback());
    EXPECT_TRUE(IsOk(result.Get()));
    return IsOk(result.Get()) ? *ValueOf(result.Get()).FindString("spaceId")
                              : std::string();
  }

  // A Today row on `page` in the space `w` shows, loaded.
  std::string Open(CluWindowState& w, const std::string& page) {
    return OpenUrl(w, Url(page));
  }

  std::string OpenUrl(CluWindowState& w, const GURL& url) {
    base::expected<std::string, std::string> id =
        w.CreateRow(url, std::nullopt, /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(content::WaitForLoadStop(Contents(w, id.value())));
    return id.value();
  }

  content::WebContents* Contents(CluWindowState& w, const std::string& row) {
    tabs::TabInterface* tab = w.FindTab(row);
    return tab ? tab->GetContents() : nullptr;
  }

  // A key chord from the keyboard into the focused page: down, char, up through the page's RenderWidgetHost, which
  // asks the browser first (PreHandleKeyboardEvent) as for a key from the OS. content::SimulateKeyPress() marks its
  // events skip_if_unhandled, which skips the browser's pre-handling, so it cannot test browser keys.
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

  // A two-finger horizontal trackpad drag of 12 wheel events, with the phases a Mac trackpad sends (Chromium's wheel
  // queue requires a phase on Mac).
  void Wheel(content::WebContents* contents, const gfx::Point& at) {
    for (int i = 0; i < 12; ++i) {
      content::SimulateMouseWheelEvent(
          contents, at, gfx::Vector2d(-60, 0),
          i == 0 ? blink::WebMouseWheelEvent::kPhaseBegan
                 : blink::WebMouseWheelEvent::kPhaseChanged);
    }
    content::SimulateMouseWheelEvent(contents, at, gfx::Vector2d(),
                                     blink::WebMouseWheelEvent::kPhaseEnded);
  }

  std::string Probe(CluWindowState& w, const std::string& row) {
    return content::EvalJs(Contents(w, row),
                           "document.getElementById('cookie').textContent + '/' + "
                           "document.getElementById('storage').textContent")
        .ExtractString();
  }

  // A new Clu profile (a real Chromium profile directory).
  std::string NewProfile(const std::string& name) {
    CluProfilesHandler handler(window().GetWeakPtr());
    CallFuture result;
    handler.Create(mojom::ProfilesCreateInput::New(name), result.GetCallback());
    EXPECT_TRUE(IsOk(result.Get()));
    return IsOk(result.Get()) ? *ValueOf(result.Get()).FindString("profileId")
                              : std::string();
  }

  // The window of the group that shows `space_id` once a switch settled, else null.
  CluWindowState* WindowShowing(const std::string& space_id) {
    for (CluWindowState* w : space_actions::AllWindows()) {
      if (w->space_id() == space_id && !w->hidden_by_switch() &&
          w->browser()->GetWindow()->IsVisible() && w->model()) {
        return w;
      }
    }
    return nullptr;
  }

  // The link menu a right-click on `link` in `w`'s page builds.
  std::unique_ptr<TestRenderViewContextMenu> LinkMenu(CluWindowState& w,
                                                      const GURL& link) {
    content::WebContents* page = w.ActiveTab()->GetContents();
    // TestRenderViewContextMenu::Create() leaves out unfiltered_link_url, and without it there are no link items.
    content::ContextMenuParams params;
    params.page_url = params.frame_url = page->GetLastCommittedURL();
    params.link_url = params.unfiltered_link_url = link;
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *page->GetPrimaryMainFrame(), params);
    menu->Init();
    return menu;
  }

  // The rows of the menu's Open Link in Space, or null without the item.
  ui::MenuModel* LinkSpaceRows(TestRenderViewContextMenu& menu) {
    const auto item = menu.GetMenuModelAndItemIndex(kOpenLinkInSpaceCommandId);
    return item ? item->first->GetSubmenuModelAt(item->second) : nullptr;
  }

  // Screenshots go to $CLU_SHOTS_DIR when it is set.
  void Shot(content::WebContents* contents, const std::string& name) {
    std::unique_ptr<base::Environment> env = base::Environment::Create();
    std::optional<std::string> dir = env->GetVar("CLU_SHOTS_DIR");
    if (!dir || !contents || !contents->GetRenderWidgetHostView()) {
      return;
    }
    base::test::TestFuture<const content::CopyFromSurfaceResult&> copy;
    contents->GetRenderWidgetHostView()->CopyFromSurface(
        gfx::Rect(), gfx::Size(), base::TimeDelta(), copy.GetCallback());
    if (!copy.Get().has_value()) {
      return;
    }
    std::optional<std::vector<uint8_t>> png =
        gfx::PNGCodec::EncodeBGRASkBitmap(copy.Get()->bitmap,
                                          /*discard_transparency=*/false);
    if (!png) {
      return;
    }
    base::ScopedAllowBlockingForTesting allow;
    const base::FilePath path =
        base::FilePath::FromUTF8Unsafe(*dir).AppendASCII(name + ".png");
    base::CreateDirectory(path.DirName());
    base::WriteFile(path, *png);
  }

  std::unique_ptr<content::URLLoaderInterceptor> fixed_origin_;
};

// 12.7 box 1: create, rename, recolor, re-icon, reorder, delete; caps; names --------------------------------------------

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesCreateEditReorderAndDeleteThroughTheHandlers) {
  const std::string home = window().space_id();
  CluSpacesHandler handler(window().GetWeakPtr());

  // Create with every field: the window switches to the new space.
  CallFuture created;
  handler.Create(
      mojom::SpacesCreateInput::New(
          "Work",
          mojom::SpaceIcon::NewEmoji(
              mojom::SpaceIconEmoji::New("emoji", "\U0001F4BC")),
          mojom::SpacesCreateInputColor::kTeal, std::nullopt),
      created.GetCallback());
  ASSERT_TRUE(IsOk(created.Get()));
  const std::string work = *ValueOf(created.Get()).FindString("spaceId");
  EXPECT_EQ(window().space_id(), work);
  const SpaceEntry* entry = spaces()->list().FindSpace(work);
  EXPECT_EQ(entry->icon_value, "\U0001F4BC");
  EXPECT_EQ(entry->color, "teal");
  EXPECT_EQ(entry->profile_id, ProfileId());

  // Create without fields: "Space 3", the letter icon, the default profile.
  const std::string third = Create(window(), "");
  EXPECT_EQ(spaces()->list().FindSpace(third)->name, "Space 3");

  // Rename, recolor, re-icon; a 100-character name keeps 60 graphemes; an empty name and a bad emoji are refused.
  CallFuture updated;
  handler.Update(mojom::SpacesUpdateInput::New(
                     third, std::string(100, 'n'),
                     mojom::SpaceIcon::NewLetter(mojom::SpaceIconLetter::New("letter")),
                     mojom::SpacesUpdateInputColor::kPink),
                 updated.GetCallback());
  ASSERT_TRUE(IsOk(updated.Get()));
  EXPECT_EQ(spaces()->list().FindSpace(third)->name, std::string(60, 'n'));
  EXPECT_EQ(spaces()->list().FindSpace(third)->color, "pink");
  CallFuture empty_name;
  handler.Update(mojom::SpacesUpdateInput::New(third, " \t", nullptr,
                                               std::nullopt),
                 empty_name.GetCallback());
  EXPECT_EQ(empty_name.Get()->get_error()->code, mojom::ErrorCode::kBadPayload);
  CallFuture bad_icon;
  handler.Update(
      mojom::SpacesUpdateInput::New(
          third, std::nullopt,
          mojom::SpaceIcon::NewEmoji(mojom::SpaceIconEmoji::New("emoji", "abc")),
          std::nullopt),
      bad_icon.GetCallback());
  EXPECT_EQ(bad_icon.Get()->get_error()->code, mojom::ErrorCode::kBadPayload);
  // The state carries every change.
  const base::DictValue state = window().CurrentState();
  EXPECT_EQ(*state.FindDict("spaces")->FindDict(work)->FindString("name"),
            "Work");
  EXPECT_EQ(state.FindList("spaceOrder")->size(), 3u);

  // Reorder: the third space to -5 clamps to the front, and Ctrl+1 opens it.
  CallFuture reordered;
  handler.Reorder(mojom::SpacesReorderInput::New(third, -5),
                  reordered.GetCallback());
  ASSERT_TRUE(IsOk(reordered.Get()));
  EXPECT_EQ(Order(), (std::vector<std::string>{third, home, work}));
  ASSERT_TRUE(window().RunCommand("spaces.goto3"));
  // The Spaces menu checks the space the window shows.
  EXPECT_EQ(window().CommandChecked("spaces.goto3"), true);
  EXPECT_EQ(window().CommandChecked("spaces.goto1"), false);
  EXPECT_EQ(window().space_id(), work);
  ASSERT_TRUE(window().RunCommand("spaces.goto1"));
  EXPECT_EQ(window().space_id(), third);

  // Delete a space with 2 pinned and 3 Today rows: the window shows the previous space and the archive has all 5.
  ASSERT_TRUE(window().RunCommand("spaces.goto3"));
  for (const char* page : {"tabs/a.html", "tabs/b.html"}) {
    const std::string row = Open(window(), page);
    ASSERT_TRUE(window()
                    .MoveRows({row}, DropTarget::Pinned(work, "", 0), false)
                    .has_value());
  }
  for (const char* page : {"tabs/a.html", "tabs/b.html", "tabs/c.html"}) {
    Open(window(), page);
  }
  // The space header's menu: its items in order, New Folder answers the folder to rename, Rename
  // Space… the space.
  std::vector<std::string> labels;
  for (const MenuItem& item : window().space_menu().BuildSpaceMenu(home)) {
    labels.push_back(item.separator ? "-" : item.label);
  }
  const std::string home_name = spaces()->list().FindSpace(home)->name;
  EXPECT_EQ(labels, (std::vector<std::string>{
                        "Change Space Icon…", "Rename Space…",
                        "Edit Theme Color…", "Set Profile", "-", "New Folder",
                        "Live Folders", "-", "Share Space…",
                        base::StrCat({"Export “", home_name, "” into Folder"}),
                        "-", "Manage Spaces…", "-", "Delete Space"}));
  // Share Space… stays pickable in a space with no pinned tabs.
  ASSERT_TRUE(model().tree().Pinned(third).empty());
  EXPECT_TRUE(std::ranges::contains(
      EnabledLeaves(window().space_menu().BuildSpaceMenu(third)),
      std::string(CluSpaceMenu::kShare)));
  // Set Profile ▸ checks the space's profile instead of writing a mark into its name.
  for (const MenuItem& item : window().space_menu().BuildSpaceMenu(home)) {
    if (item.id == CluSpaceMenu::kProfile) {
      ASSERT_FALSE(item.submenu.empty());
      EXPECT_TRUE(item.submenu[0].checked);
      EXPECT_EQ(item.submenu[0].label.find("✓"), std::string::npos);
    }
  }
  // Export "<name>" into Folder ▸ Home: a folder named after the space at the end of Home's pinned rows, holding
  // copies of its 2 pinned tabs; the space keeps its own.
  const std::string work_name = spaces()->list().FindSpace(work)->name;
  window().space_menu().RunSpaceItem(
      work, base::StrCat({CluSpaceMenu::kExportPrefix, home}));
  ASSERT_FALSE(model().tree().Pinned(home).empty());
  const TabNode* exported = model().tree().Get(model().tree().Pinned(home).back());
  ASSERT_TRUE(exported && exported->is_folder());
  EXPECT_EQ(exported->title_override, work_name);
  EXPECT_EQ(model().tree().Children(exported->id).size(), 2u);
  EXPECT_EQ(model().tree().Pinned(work).size(), 2u);
  EXPECT_EQ(window().space_menu().RunSpaceItem(home, CluSpaceMenu::kRename),
            home);
  // Edit Theme Color… opens the editor marked to wait for the menu's fade.
  window().space_menu().RunSpaceItem(home, CluSpaceMenu::kTheme);
  bool after_menu = false;
  std::string picker;
  for (const base::Value& s : *window()
                                   .CurrentState()
                                   .FindDict("windows")
                                   ->FindDict(window().window_id())
                                   ->FindDict("overlay")
                                   ->FindList("surfaces")) {
    if (*s.GetDict().FindString("surface") == "theme-picker") {
      picker = *s.GetDict().FindString("instanceId");
      after_menu =
          s.GetDict().FindBoolByDottedPath("props.afterMenu").value_or(false);
    }
  }
  EXPECT_TRUE(after_menu);
  ASSERT_TRUE(window().RespondOverlay(picker, base::Value()));
  const std::optional<std::string> folder =
      window().space_menu().RunSpaceItem(home, CluSpaceMenu::kNewFolder);
  ASSERT_TRUE(folder);
  EXPECT_EQ(model().tree().Get(*folder)->title_override, "Untitled");
  const std::vector<MenuItem> menu = window().space_menu().BuildIconMenu(work);
  ASSERT_EQ(menu.size(), 6u);
  EXPECT_FALSE(menu[3].enabled);  // Move Right at the end
  window().space_menu().RunIconItem(work, CluSpaceMenu::kDelete);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().CurrentState().FindDict("windows")->FindDict(
               window().window_id())->FindListByDottedPath(
               "overlay.surfaces")->size() > 0;
  }));
  const base::DictValue confirm =
      (*window().CurrentState().FindDict("windows")->FindDict(
            window().window_id())->FindListByDottedPath("overlay.surfaces"))[0]
          .GetDict()
          .Clone();
  EXPECT_EQ(*confirm.FindString("surface"), "confirm");
  EXPECT_EQ(*confirm.FindStringByDottedPath("props.body"),
            "Its 2 pinned tabs close and its 3 Today tabs move to Archive.");
  ASSERT_TRUE(window().RespondOverlay(*confirm.FindString("instanceId"),
                                      base::Value(true)));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !spaces()->list().FindSpace(work); }));
  EXPECT_EQ(window().space_id(), home);
  base::test::TestFuture<ArchivePage> archive;
  model().ListArchive(std::string(), std::string(), 100, archive.GetCallback());
  EXPECT_EQ(archive.Get().rows.size(), 5u);

  // The last space cannot be deleted: the menu item is off and the handler refuses.
  CallFuture gone_third;
  handler.Delete(mojom::SpacesDeleteInput::New(third), gone_third.GetCallback());
  ASSERT_TRUE(IsOk(gone_third.Get()));
  EXPECT_FALSE(window().space_menu().BuildIconMenu(home)[5].enabled);
  CallFuture last;
  handler.Delete(mojom::SpacesDeleteInput::New(home), last.GetCallback());
  EXPECT_EQ(Reason(last.Get()), "last-space");
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest, CluSpacesCapsAtFiftySpacesAndTwentyProfiles) {
  CluSpacesHandler handler(window().GetWeakPtr());
  while (spaces()->list().spaces().size() < kMaxSpaces) {
    ASSERT_TRUE(spaces()
                    ->CreateSpace(std::nullopt, std::nullopt, std::nullopt,
                                  std::nullopt)
                    .has_value());
  }
  CallFuture more;
  handler.Create(mojom::SpacesCreateInput::New("51st", nullptr, std::nullopt,
                                               std::nullopt),
                 more.GetCallback());
  EXPECT_EQ(Reason(more.Get()), "max-spaces");
  EXPECT_EQ(window().CurrentState().FindList("spaceOrder")->size(), kMaxSpaces);

  // Twenty registry profiles (the directories need not exist for the cap): the next create is refused before
  // Chromium makes anything.
  while (spaces()->list().profiles().size() < kMaxProfiles) {
    spaces()->AddProfileForTesting(
        base::StrCat({"Profile ",
                      base::NumberToString(spaces()->list().profiles().size())}));
  }
  CluProfilesHandler profiles(window().GetWeakPtr());
  CallFuture twenty_first;
  profiles.Create(mojom::ProfilesCreateInput::New("21st"),
                  twenty_first.GetCallback());
  EXPECT_EQ(Reason(twenty_first.Get()), "max-profiles");
  // The default profile and a profile a space uses stay.
  CallFuture default_profile;
  profiles.Delete(mojom::ProfilesDeleteInput::New(ProfileId()),
                  default_profile.GetCallback());
  EXPECT_EQ(Reason(default_profile.Get()), "default-profile");
}

// Corrupt rows in Local State are repaired at launch.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       PRE_CluSpacesJunkInLocalStateIsRepairedAtLaunch) {
  base::ListValue junk_spaces = spaces()->list().SpacesValue();
  junk_spaces.Append(42);
  junk_spaces.Append(base::DictValue()
                         .Set("id", "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa9")
                         .Set("name", std::string(5000, 'x'))
                         .Set("icon_kind", "emoji")
                         .Set("icon_value", "<script>")
                         .Set("color", "chartreuse")
                         .Set("profile_id", "no-such-profile"));
  junk_spaces.Append(base::DictValue().Set("id", "not-a-uuid"));
  base::ListValue junk_profiles = spaces()->list().ProfilesValue();
  junk_profiles.Append(base::DictValue()
                           .Set("id", "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbb9")
                           .Set("dir", "../../escape")
                           .Set("name", "Evil"));
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetList(kCluSpacesPref, std::move(junk_spaces));
  local_state->SetList(kCluProfilesPref, std::move(junk_profiles));
  local_state->SetString(kCluLastSpacePref, "gone");
  local_state->CommitPendingWrite();
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesJunkInLocalStateIsRepairedAtLaunch) {
  const CluSpaceList& list = spaces()->list();
  ASSERT_EQ(list.spaces().size(), 2u);
  ASSERT_EQ(list.profiles().size(), 1u);
  const SpaceEntry* repaired =
      list.FindSpace("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaa9");
  ASSERT_TRUE(repaired);
  EXPECT_EQ(repaired->name, std::string(60, 'x'));
  EXPECT_EQ(repaired->icon_kind, "letter");
  EXPECT_EQ(repaired->color, "slate");
  EXPECT_EQ(repaired->profile_id, ProfileId());
  // "gone" was dropped; the window then showed a real space, which became the last one.
  EXPECT_TRUE(list.FindSpace(window().space_id()));
  EXPECT_EQ(list.last_space(), window().space_id());
}

// A crash inside Local State's 10 s commit interval: clu.db has the new space's pinned tab in its folder, and Local
// State never heard of the space. The space comes back whole and nothing of it falls into Today.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       PRE_CluSpacesASpaceOnlyCluDbKnowsComesBack) {
  PrefService* local_state = g_browser_process->local_state();
  base::ListValue before = local_state->GetList(kCluSpacesPref).Clone();
  const std::string lost =
      spaces()
          ->CreateSpace("Lost", std::nullopt, "teal", std::nullopt)
          .value();
  const std::string folder =
      model()
          .mutable_tree()
          .CreateFolder(lost, "", "Plans", std::nullopt, model().NowMs())
          .value();
  NewTab tab;
  tab.url = "https://kept.test/";
  ASSERT_TRUE(model()
                  .mutable_tree()
                  .InsertTab(tab, DropTarget::Pinned(lost, folder, 0),
                             model().NowMs())
                  .has_value());
  model().Commit();
  base::RunLoop loop;
  model().FlushForTesting(loop.QuitClosure());
  loop.Run();
  local_state->SetList(kCluSpacesPref, std::move(before));
  local_state->CommitPendingWrite();
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASpaceOnlyCluDbKnowsComesBack) {
  const SpaceEntry* lost = nullptr;
  for (const SpaceEntry& space : spaces()->list().spaces()) {
    if (space.name == "Lost") {
      lost = &space;
    }
  }
  ASSERT_TRUE(lost);
  EXPECT_EQ(lost->color, "teal");
  EXPECT_EQ(lost->profile_id, ProfileId());
  const CluTabTree& tree = model().tree();
  ASSERT_EQ(tree.Pinned(lost->id).size(), 1u);
  const std::string folder = tree.Pinned(lost->id)[0];
  EXPECT_TRUE(tree.Get(folder)->is_folder());
  ASSERT_EQ(tree.Children(folder).size(), 1u);
  EXPECT_EQ(tree.Get(tree.Children(folder)[0])->pinned_url,
            "https://kept.test/");
  for (const TabNode* node : tree.All()) {
    EXPECT_FALSE(node->section == Section::kToday &&
                 node->url == "https://kept.test/");
  }
}

// The same crash after a delete: the space the user deleted stays deleted, and its tab is in the archive.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       PRE_CluSpacesADeletedSpaceCluDbStillHasStaysDeleted) {
  const std::string gone =
      spaces()
          ->CreateSpace("Gone", std::nullopt, std::nullopt, std::nullopt)
          .value();
  NewTab tab;
  tab.url = "https://gone.test/";
  ASSERT_TRUE(model()
                  .mutable_tree()
                  .InsertTab(tab, DropTarget::Pinned(gone, "", 0),
                             model().NowMs())
                  .has_value());
  model().Commit();
  base::RunLoop loop;
  model().FlushForTesting(loop.QuitClosure());
  loop.Run();
  PrefService* local_state = g_browser_process->local_state();
  base::ListValue left = local_state->GetList(kCluSpacesPref).Clone();
  left.EraseIf([&](const base::Value& space) {
    return *space.GetDict().FindString("id") == gone;
  });
  base::ListValue deleted;
  deleted.Append(gone);
  local_state->SetList(kCluSpacesPref, std::move(left));
  local_state->SetList(kCluDeletedSpacesPref, std::move(deleted));
  local_state->CommitPendingWrite();
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesADeletedSpaceCluDbStillHasStaysDeleted) {
  for (const SpaceEntry& space : spaces()->list().spaces()) {
    EXPECT_NE(space.name, "Gone");
  }
  for (const TabNode* node : model().tree().All()) {
    EXPECT_NE(node->url, "https://gone.test/");
  }
  base::test::TestFuture<ArchivePage> page;
  model().ListArchive("gone.test", "", 10, page.GetCallback());
  EXPECT_EQ(page.Get().rows.size(), 1u);
}

// A symbol icon set through the handler survives a relaunch, in Local State and in clu.db, beside an emoji icon set
// the same way.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       PRE_CluSpacesSymbolIconSurvivesARelaunch) {
  CluSpacesHandler handler(window().GetWeakPtr());
  CallFuture planet;
  handler.Create(
      mojom::SpacesCreateInput::New(
          "Planet",
          mojom::SpaceIcon::NewSymbol(mojom::SpaceIconSymbol::New(
              "symbol", mojom::SpaceIconSymbolValue::kPlanet)),
          std::nullopt, std::nullopt),
      planet.GetCallback());
  ASSERT_TRUE(IsOk(planet.Get()));
  CallFuture work;
  handler.Create(
      mojom::SpacesCreateInput::New(
          "Work",
          mojom::SpaceIcon::NewEmoji(
              mojom::SpaceIconEmoji::New("emoji", "\U0001F4BC")),
          std::nullopt, std::nullopt),
      work.GetCallback());
  ASSERT_TRUE(IsOk(work.Get()));
  const std::string planet_id = *ValueOf(planet.Get()).FindString("spaceId");
  EXPECT_EQ(spaces()->list().FindSpace(planet_id)->icon_kind, "symbol");
  g_browser_process->local_state()->CommitPendingWrite();
  base::RunLoop loop;
  model().FlushForTesting(loop.QuitClosure());
  loop.Run();
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesSymbolIconSurvivesARelaunch) {
  const SpaceEntry* planet = nullptr;
  const SpaceEntry* work = nullptr;
  for (const SpaceEntry& space : spaces()->list().spaces()) {
    if (space.name == "Planet") {
      planet = &space;
    } else if (space.name == "Work") {
      work = &space;
    }
  }
  ASSERT_TRUE(planet);
  ASSERT_TRUE(work);
  EXPECT_EQ(planet->icon_kind, "symbol");
  EXPECT_EQ(planet->icon_value, "planet");
  EXPECT_EQ(work->icon_kind, "emoji");
  EXPECT_EQ(work->icon_value, "\U0001F4BC");
  // The profile's clu.db mirror read the same icons back.
  const SpaceRow* row = model().FindSpace(planet->id);
  ASSERT_TRUE(row);
  EXPECT_EQ(row->icon_kind, "symbol");
  EXPECT_EQ(row->icon_value, "planet");
  const SpaceRow* work_row = model().FindSpace(work->id);
  ASSERT_TRUE(work_row);
  EXPECT_EQ(work_row->icon_value, "\U0001F4BC");
}

// The Create a Space panel's Create Space sends the name, a symbol icon, the theme color and the profile in one
// spaces.create; the space keeps all four.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesCreatePanelPayloadKeepsTheSymbolIcon) {
  CluSpacesHandler handler(window().GetWeakPtr());
  CallFuture moon;
  handler.Create(
      mojom::SpacesCreateInput::New(
          "Orbit",
          mojom::SpaceIcon::NewSymbol(mojom::SpaceIconSymbol::New(
              "symbol", mojom::SpaceIconSymbolValue::kMoon)),
          mojom::SpacesCreateInputColor::kIndigo, ProfileId()),
      moon.GetCallback());
  ASSERT_TRUE(IsOk(moon.Get()));
  const base::DictValue result = ValueOf(moon.Get());
  const std::string* id = result.FindString("spaceId");
  ASSERT_TRUE(id);
  const SpaceEntry* space = spaces()->list().FindSpace(*id);
  ASSERT_TRUE(space);
  EXPECT_EQ(space->name, "Orbit");
  EXPECT_EQ(space->icon_kind, "symbol");
  EXPECT_EQ(space->icon_value, "moon");
  EXPECT_EQ(space->color, "indigo");
  EXPECT_EQ(space->profile_id, ProfileId());
}

// A row of another space activated directly (the command bar's tab rows) switches the window as a switch does: Local
// State records the space, and with the sidebar hidden the space toast names it.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesActivatingAnotherSpacesRowSwitchesLikeASwitch) {
  const std::string home = window().space_id();
  const std::string work = Create(window(), "Work");
  const std::string row = Open(window(), "spaces/keylog.html");
  ASSERT_TRUE(window().ShowSpace(home));
  ASSERT_EQ(spaces()->list().last_space(), home);
  shell().ToggleSidebar();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return shell().chrome_state().sidebar_hidden; }));

  ASSERT_TRUE(window().ActivateRow(row));
  EXPECT_EQ(window().space_id(), work);
  EXPECT_EQ(spaces()->list().last_space(), work);
  const base::DictValue state = window().CurrentState();
  const base::ListValue* toasts = state.FindDict("windows")
                                      ->FindDict(window().window_id())
                                      ->FindList("toasts");
  ASSERT_TRUE(toasts);
  ASSERT_FALSE(toasts->empty());
  EXPECT_EQ(*toasts->back().GetDict().FindString("text"), "Work");
}

// 12.7 box 2: keys from a focused page, the slide, the swipe ------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesKeysSwitchFromAFocusedPageAndThePageNeverSeesThem) {
  const std::string one = window().space_id();
  const std::string first_row = Open(window(), "spaces/keylog.html");
  const std::string two = Create(window(), "Two");
  const std::string second_row = Open(window(), "spaces/keylog.html");
  const std::string three = Create(window(), "Three");
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_EQ(window().ActiveRowId(), first_row);

  // The keys are high-priority accelerators of the window: Mac runs them before the page.
  views::FocusManager* focus = views::Widget::GetWidgetForNativeWindow(
                                   browser()->GetWindow()->GetNativeWindow())
                                   ->GetFocusManager();
  EXPECT_TRUE(focus->HasPriorityHandler(
      ui::Accelerator(ui::VKEY_1, ui::EF_CONTROL_DOWN)));
  EXPECT_TRUE(focus->HasPriorityHandler(
      ui::Accelerator(ui::VKEY_RIGHT, ui::EF_COMMAND_DOWN | ui::EF_ALT_DOWN)));

  // Ctrl+2 from the focused page switches; the page logged no keydown for it.
  content::WebContents* page = Contents(window(), first_row);
  page->Focus();
  PressKey(page, ui::DomKey::FromCharacter('2'), ui::DomCode::DIGIT2,
           ui::VKEY_2, blink::WebInputEvent::kControlKey);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == two; }));
  // The page swaps in the task after the frame hears of the switch.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == second_row; }));
  EXPECT_EQ(content::EvalJs(page, "window.__keys.join(',')"), "");

  // Ctrl+9 with three spaces does nothing.
  content::WebContents* page_two = Contents(window(), second_row);
  page_two->Focus();
  PressKey(page_two, ui::DomKey::FromCharacter('9'), ui::DomCode::DIGIT9,
           ui::VKEY_9, blink::WebInputEvent::kControlKey);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(window().space_id(), two);

  // Cmd+Option+Right and Left step without wrapping.
  PressKey(page_two, ui::DomKey::ARROW_RIGHT, ui::DomCode::ARROW_RIGHT,
           ui::VKEY_RIGHT,
           blink::WebInputEvent::kAltKey | blink::WebInputEvent::kMetaKey);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().space_id() == three; }));
  // An empty space shows the empty state with no page.
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().page_shown(); }));
  ASSERT_TRUE(window().RunCommand("spaces.next"));
  EXPECT_EQ(window().space_id(), three);
  ASSERT_TRUE(window().RunCommand("spaces.goto1"));
  ASSERT_TRUE(window().RunCommand("spaces.prev"));
  EXPECT_EQ(window().space_id(), one);
  // Switching back restores the tab the space showed last.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == first_row; }));
  EXPECT_TRUE(shell().page_shown());
}

// A switch the user asks for publishes the new space to the frame WebUI before the page view swaps, so the
// strip starts sliding on the frame's compositor while the browser hides one page and shows the other. The page
// follows in the next task; a quicker second switch wins over the first one's page.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesTheFrameHearsOfASwitchBeforeThePageSwaps) {
  const std::string one = window().space_id();
  const std::string first_row = Open(window(), "tabs/a.html");
  const std::string two = Create(window(), "Two");
  const std::string second_row = Open(window(), "tabs/b.html");
  const std::string three = Create(window(), "Three");
  const std::string third_row = Open(window(), "tabs/a.html");
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_EQ(window().ActiveRowId(), first_row);

  bool switched = false;
  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = two},
                              base::BindLambdaForTesting(
                                  [&](bool done) { switched = done; }));
  EXPECT_TRUE(switched);
  // Published already: the state the frame got names Two while the page of One still shows.
  const base::DictValue state = window().CurrentState();
  EXPECT_EQ(*state.FindDict("windows")
                 ->FindDict(window().window_id())
                 ->FindString("activeSpaceId"),
            two);
  EXPECT_EQ(window().ActiveRowId(), first_row);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == second_row; }));
  EXPECT_TRUE(shell().page_shown());

  // Two presses before the page task runs: only the last space's page shows, and it stays.
  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = three});
  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = one});
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == first_row; }));
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(window().space_id(), one);
  EXPECT_EQ(window().ActiveRowId(), first_row);

  // Other callers (a row opened into another space) still swap at once.
  ASSERT_TRUE(window().ShowSpace(three));
  EXPECT_EQ(window().ActiveRowId(), third_row);
}

// The page half of a switch is split over two frames. The incoming page turns visible first, while the
// old one still shows; the view swaps (hiding the old page and laying the window out) a frame later. A switch that
// moves on before its swap leaves no page visible behind the window's own.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASwitchShowsTheIncomingPageAFrameBeforeTheSwap) {
  const std::string one = window().space_id();
  const std::string first_row = Open(window(), "tabs/a.html");
  const std::string two = Create(window(), "Two");
  const std::string second_row = Open(window(), "tabs/b.html");
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_EQ(window().ActiveRowId(), first_row);
  content::WebContents* first = window().FindTab(first_row)->GetContents();
  content::WebContents* second = window().FindTab(second_row)->GetContents();
  ASSERT_EQ(second->GetVisibility(), content::Visibility::HIDDEN);

  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = two});
  // The first half: the incoming page is visible, the old page is still the window's page.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return second->GetVisibility() == content::Visibility::VISIBLE; }));
  EXPECT_EQ(window().ActiveRowId(), first_row);
  EXPECT_EQ(window().pre_shown_page_for_testing(), second);
  // The second half swaps the view and hides the old page.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == second_row; }));
  EXPECT_EQ(window().pre_shown_page_for_testing(), nullptr);
  EXPECT_EQ(second->GetVisibility(), content::Visibility::VISIBLE);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return first->GetVisibility() == content::Visibility::HIDDEN; }));

  // Back to One, then at once a synchronous switch to Two: One's page, shown ahead, goes hidden again.
  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = one});
  // Queued behind the first half (shown ahead), before the swap.
  bool pre_shown = false;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        pre_shown = window().pre_shown_page_for_testing() == first &&
                    first->GetVisibility() == content::Visibility::VISIBLE;
        window().ShowSpace(two);
      }));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == two; }));
  EXPECT_TRUE(pre_shown);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().pre_shown_page_for_testing() == nullptr &&
           first->GetVisibility() == content::Visibility::HIDDEN;
  }));
  EXPECT_EQ(window().ActiveRowId(), second_row);
  EXPECT_EQ(second->GetVisibility(), content::Visibility::VISIBLE);
}

// The page shown ahead of a switch that the user's pick put on screen as the other pane of a split stays visible
// after the swap: the swap hides only a page the window no longer draws.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASwitchKeepsAPreShownSplitPaneVisible) {
  const std::string one = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string two = Create(window(), "Two");
  const std::string x_row = Open(window(), "tabs/a.html");
  const std::string y_row = Open(window(), "tabs/b.html");
  ASSERT_TRUE(window()
                  .multitask()
                  .CreateSplit({y_row, x_row}, SplitDir::kRow, x_row)
                  .has_value());
  ASSERT_EQ(window().ActiveRowId(), x_row);
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* x = window().FindTab(x_row)->GetContents();
  content::WebContents* y = window().FindTab(y_row)->GetContents();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return x->GetVisibility() == content::Visibility::HIDDEN; }));

  // Space Two's target is X. Between the two halves of the switch the user picks Y, which shows X beside it.
  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = two});
  bool picked = false;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        picked = window().pre_shown_page_for_testing() == x &&
                 window().ActivateRow(y_row);
      }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return picked && window().pre_shown_page_for_testing() == nullptr;
  }));
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(window().ActiveRowId(), y_row);
  EXPECT_EQ(y->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_EQ(x->GetVisibility(), content::Visibility::VISIBLE);
}

// A favorite counts as in every space, so the page half of a switch must not keep it. Switching
// away from a favorite shows the new space's last tab, by key and by every other path alike.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASwitchFromAFavoriteShowsTheNewSpacesTab) {
  const std::string one = window().space_id();
  const std::string favorite = Open(window(), "tabs/a.html");
  ASSERT_TRUE(window()
                  .MoveRows({favorite}, DropTarget::Favorite(0), false)
                  .has_value());
  const std::string two = Create(window(), "Two");
  const std::string second_row = Open(window(), "tabs/b.html");
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(window().ActivateRow(favorite));
  ASSERT_EQ(window().ActiveRowId(), favorite);
  ASSERT_TRUE(model().IsInSpace(favorite, two));

  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = two});
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().ActiveRowId() == second_row; }));
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(window().space_id(), two);
  EXPECT_EQ(window().ActiveRowId(), second_row);

  // A row picked in the new space after the switch began still wins over the target.
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(window().ActivateRow(favorite));
  space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = two});
  const std::string picked = Open(window(), "tabs/a.html");
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(window().ActiveRowId(), picked);
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesTheSlideRunsAndReducedMotionCrossFades) {
  const std::string one = window().space_id();
  const std::string two = Create(window(), "Two");
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  // Creating Two and showing One again each slid; the log starts once those slides are over.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-space-slider')"
                           "?.dataset.state ?? ''")
               .ExtractString() == "idle";
  }));

  // The frame slides from the activeSpaceId patch: idle, settling, idle in about 260 ms.
  ASSERT_TRUE(content::ExecJs(frame,
                              "window.__cluSlide = " + std::string(kStateLog),
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  ASSERT_TRUE(window().ShowSpace(two));
  base::DictValue slide =
      content::EvalJs(frame, "window.__cluSlide").ExtractDict().Clone();
  EXPECT_LT(*slide.FindInt("ms"), 600);
  EXPECT_EQ(*slide.FindString("reduced"), "false");
  Shot(frame, "spaces-slide");

  // Reduced motion: the 120 ms cross-fade.
  gfx::Animation::SetPrefersReducedMotionForTesting(true);
  window().MarkDirty();
  window().Flush();
  ASSERT_TRUE(content::ExecJs(frame,
                              "window.__cluSlide = " + std::string(kStateLog),
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  ASSERT_TRUE(window().ShowSpace(one));
  slide = content::EvalJs(frame, "window.__cluSlide").ExtractDict().Clone();
  EXPECT_EQ(*slide.FindString("reduced"), "true");
  EXPECT_LT(*slide.FindInt("ms"), 400);
}

// The favorites belong to the profile. A switch between two spaces of one profile slides only the space's
// own section (its name row, pinned and today tabs); one favorites strip stays outside the slider, so no copy slides
// out with the leaving space and vanishes when the slide ends.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesFavoritesStayOutsideTheSlidingPanels) {
  const std::string one = window().space_id();
  const std::string favorite = Open(window(), "tabs/a.html");
  ASSERT_TRUE(window()
                  .MoveRows({favorite}, DropTarget::Favorite(0), false)
                  .has_value());
  const std::string two = Create(window(), "Two");
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-space-slider')"
                           "?.dataset.state ?? ''")
               .ExtractString() == "idle";
  }));
  static constexpr char kStrips[] = R"(({
    all: document.querySelectorAll('.clu-favorites').length,
    sliding: document.querySelectorAll('.clu-space-slider .clu-favorites')
                 .length,
    outside: document.querySelectorAll('nav.clu-sidebar > .clu-favorites')
                 .length,
  }))";
  const auto expect_one_strip = [&] {
    base::DictValue strips = content::EvalJs(frame, kStrips).ExtractDict().Clone();
    EXPECT_EQ(*strips.FindInt("all"), 1);
    EXPECT_EQ(*strips.FindInt("sliding"), 0);
    EXPECT_EQ(*strips.FindInt("outside"), 1);
  };
  // The favorite reaches the frame a moment after the move, and the strip is away while a new space is made: the count
  // starts once the frame shows the first space again, with the second one's dot.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, content::JsReplace(R"((() => {
               const nav = document.querySelector('nav.clu-sidebar');
               return nav?.dataset.activeSpace === $1 &&
                   !!nav.querySelector('[data-space-id=' + JSON.stringify($2) + ']') &&
                   !!nav.querySelector(':scope > .clu-favorites');
             })())", one, two))
        .ExtractBool();
  }));
  expect_one_strip();

  // Mid-slide: a long slide, caught while the leaving panel is still drawn.
  ASSERT_TRUE(content::ExecJs(frame,
                              "document.documentElement.style.setProperty("
                              "'--t-slow', '3000ms')"));
  ASSERT_TRUE(window().ShowSpace(two));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "!!document.querySelector("
                           "'.clu-space-panel[data-outgoing=\"true\"]')")
        .ExtractBool();
  }));
  expect_one_strip();
  Shot(frame, "spaces-favorites-mid-slide");

  // Settled: still the one strip, with the same favorite.
  ASSERT_TRUE(content::ExecJs(frame,
                              "document.documentElement.style.removeProperty("
                              "'--t-slow')"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-space-slider')"
                           "?.dataset.state ?? ''")
               .ExtractString() == "idle";
  }));
  expect_one_strip();
  EXPECT_EQ(content::EvalJs(frame,
                            "document.querySelectorAll('.clu-favorites "
                            ".clu-favorite[data-tab-id]').length"),
            1);
}

// The first switch to a space the window never showed, by a click on its switcher button, holds no frame (it
// held 183 and 124 ms frames while the new space's pane laid out cold). The frame lays every other space's pane out
// once while idle (SidebarWarmup), so the click finds it warm.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesFirstSwitchByItsButtonHoldsNoFrame) {
  const std::string one = window().space_id();
  Open(window(), "tabs/a.html");
  base::expected<std::string, SpacesError> made = spaces()->CreateSpace(
      std::string("Two"), std::nullopt, std::nullopt, std::nullopt);
  ASSERT_TRUE(made.has_value());
  const std::string two = made.value();
  EXPECT_EQ(window().space_id(), one);
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  ASSERT_EQ(true, content::EvalJs(frame, content::JsReplace(R"(
      new Promise(resolve => {
        const check = () => document.querySelector('[data-space-id="' + $1 + '"]')
            ? resolve(true) : setTimeout(check, 20);
        check();
      }))", two)));
  // Past the warm-up's delay (WARM_DELAY_MS, 600 ms in Sidebar.tsx).
  const base::TimeTicks loaded = base::TimeTicks::Now();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return base::TimeTicks::Now() - loaded > base::Milliseconds(1200);
  }));
  ASSERT_TRUE(content::ExecJs(frame, R"(
      window.cluB68 = [];
      let last = performance.now();
      const tick = (now) => {
        window.cluB68.push(now - last);
        last = now;
        requestAnimationFrame(tick);
      };
      requestAnimationFrame(tick);)"));
  ASSERT_TRUE(content::ExecJs(
      frame, content::JsReplace(
                 "document.querySelector('[data-space-id=\"' + $1 + '\"]').click()",
                 two)));
  ASSERT_TRUE(
      base::test::RunUntil([&] { return window().space_id() == two; }));
  const double longest = content::EvalJs(frame, R"(
      new Promise(resolve => setTimeout(() => {
        // The first sample spans the click itself.
        resolve(Math.max(0, ...window.cluB68.slice(1)));
      }, 800)))")
                             .ExtractDouble();
  EXPECT_LT(longest, 100);
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesSwipeOverTheSidebarSwitchesAndOverThePageDoesNot) {
  const std::string one = window().space_id();
  const std::string row = Open(window(), "tabs/a.html");
  const std::string two = Create(window(), "Two");
  ASSERT_TRUE(window().ShowSpace(one));

  // The drag publishes windows[id].swipe; momentum never moves it; the end switches one space.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 40, false);
  window().Swipe(CluWindowState::SwipePhase::kUpdate, 120, false);
  window().Swipe(CluWindowState::SwipePhase::kUpdate, 900, true);
  const base::DictValue dragging = window().CurrentState();
  const base::DictValue* swipe = dragging.FindDict("windows")
                                     ->FindDict(window().window_id())
                                     ->FindDict("swipe");
  ASSERT_TRUE(swipe);
  EXPECT_GT(*swipe->FindDouble("fraction"), 0);
  EXPECT_LT(*swipe->FindDouble("fraction"), 1);
  EXPECT_EQ(*swipe->FindString("targetSpaceId"), two);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  EXPECT_EQ(window().space_id(), two);
  // The frame's strip rests: the page shows again.
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  EXPECT_TRUE(shell().page_shown());
  ASSERT_TRUE(window().ShowSpace(one));

  // "end" goes to the space the strip showed, also when another switch landed first: one step on from Two would be
  // Three. A new space goes right after the one the window shows.
  ASSERT_TRUE(window().ShowSpace(two));
  const std::string three = Create(window(), "Three");
  ASSERT_TRUE(window().ShowSpace(two));
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false, two);
  EXPECT_EQ(window().space_id(), two);
  window().Swipe(CluWindowState::SwipePhase::kEnd, -120, false, three);
  EXPECT_EQ(window().space_id(), three);
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  ASSERT_TRUE(window().ShowSpace(one));

  // Real wheel events over the page belong to the page.
  content::WebContents* page = Contents(window(), row);
  Wheel(page, gfx::Point(200, 200));
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(window().space_id(), one);

  // Over the sidebar they swipe: the frame's reducer reports the drag, and its end switches.
  content::WebContents* frame = shell().frame_contents();
  const gfx::Rect sidebar = shell().layout().sidebar_rect;
  const gfx::Point over(sidebar.x() + sidebar.width() / 2,
                        sidebar.y() + sidebar.height() / 2);
  const int ticks = SpaceHapticsForTesting();
  // The switches above land in the frame a moment later. A swipe before then starts from Three, the last space.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, content::JsReplace(R"((() => {
        const panels = document.querySelectorAll('.clu-space-panel');
        return panels.length === 1 && panels[0].dataset.spacePanel === $1 &&
            document.querySelector('.clu-space-slider').dataset.state === 'idle';
      })())", one)) == true;
  }));
  Wheel(frame, over);
  EXPECT_TRUE(base::test::RunUntil([&] { return window().space_id() == two; }))
      << "at " << window().space_id() << ", one " << one << ", two " << two
      << ", three " << three << ", strip "
      << content::EvalJs(frame,
                         "document.querySelector('.clu-space-slider').dataset"
                         ".state + ' ' + [...document.querySelectorAll("
                         "'.clu-space-panel')].map((p) => p.dataset.spacePanel)"
                         ".join(' ')")
             .ExtractString();
  // Advanced's "Haptic feedback when switching spaces" is on by default: the swipe ticked once, as it set off.
  EXPECT_EQ(SpaceHapticsForTesting(), ticks + 1);
  CluAppSettings::Get()->SetGlobal(kSpaceHapticKey, base::Value(false));
  EXPECT_FALSE(PerformSpaceHaptic());
  EXPECT_EQ(SpaceHapticsForTesting(), ticks + 1);
}

// One swipe moves one page. A two-finger stream on the sidebar (fingers, then macOS momentum that
// decays and then jitters for over a second) switches exactly one space, and the swipe that closes the Library
// lands on the space it was opened from; its momentum never carries the space list on. Events are paced by the
// clock and yield through MessageChannel tasks, so timer throttling cannot split the stream.
constexpr char kSwipeStream[] = R"(
  (async (fingers) => {
    const tick = () => new Promise((r) => {
      const c = new MessageChannel();
      c.port1.onmessage = () => r();
      c.port2.postMessage(0);
    });
    const jitter = [8, 8, 9, 7, 7, 8, 6, 6, 7, 5, 5, 6, 4, 4, 5, 3, 3, 4, 2, 2, 3];
    const tail = [10, 9, 8.1];
    for (let i = 0; i < 75; i++) tail.push(jitter[i % jitter.length]);
    const sign = Math.sign(fingers);
    const stream = [...Array(13).fill(8 * sign), ...tail.map((d) => d * sign)];
    for (const dx of stream) {
      const until = performance.now() + 16;
      while (performance.now() < until) await tick();
      document.querySelector('.clu-sidebar[data-mode=main]')?.dispatchEvent(
          new WheelEvent('wheel', {deltaX: dx, bubbles: true, cancelable: true}));
    }
    const settle = performance.now() + 600;
    while (performance.now() < settle) await tick();
    return true;
  })($1)
)";

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesSwipeMovesOnePageAndLibraryExitReturns) {
  const std::string one = window().space_id();
  const std::string two = Create(window(), "Two");
  const std::string three = Create(window(), "Three");
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-space-slider')"
                           "?.dataset.state ?? ''")
               .ExtractString() == "idle";
  }));

  // Fingers left, then a long momentum tail: Two, never Three.
  EXPECT_EQ(true, content::EvalJs(frame, content::JsReplace(kSwipeStream, 1)));
  EXPECT_EQ(window().space_id(), two);
  ASSERT_TRUE(window().ShowSpace(one));

  // Fingers right on the first space open the Library; its momentum is swallowed there.
  EXPECT_EQ(true, content::EvalJs(frame, content::JsReplace(kSwipeStream, -1)));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().archive_panel(); }));
  EXPECT_EQ(window().space_id(), one);
  // Fingers left close it, and the closing swipe's momentum reaches the space list without moving it.
  EXPECT_EQ(true, content::EvalJs(frame, content::JsReplace(kSwipeStream, 1)));
  ASSERT_TRUE(base::test::RunUntil([&] { return !window().archive_panel(); }));
  EXPECT_EQ(window().space_id(), one);
  std::ignore = three;
}

// A slow swipe whose fingers rest mid-gesture, or whose frame stalls, must not settle until the
// fingers lift. The browser reports the trackpad's phases as windows[id].wheel (Blink never shows phase ended to the
// DOM), so the sidebar holds the drag through a 400 ms rest and ends it on phase ended. Every wheel event also carries
// the real phase, so the slider stays `dragging` and the space only switches after the lift.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesSwipeEndsOnlyWhenTheFingersLift) {
  const std::string one = window().space_id();
  const std::string two = Create(window(), "Two");
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  auto slider = [&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-space-slider')"
                           "?.dataset.state ?? ''")
        .ExtractString();
  };
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "idle"; }));
  const gfx::Rect sidebar = shell().layout().sidebar_rect;
  const gfx::Point over(sidebar.x() + sidebar.width() / 2,
                        sidebar.y() + sidebar.height() / 2);
  base::DictValue state;
  auto wheel = [&]() -> const base::DictValue* {
    state = window().CurrentState();
    return state.FindDict("windows")
        ->FindDict(window().window_id())
        ->FindDict("wheel");
  };
  ASSERT_TRUE(wheel());
  EXPECT_EQ(wheel()->FindInt("lifts"), 0);

  // Fingers left, slowly: the browser sees real phases.
  for (int i = 0; i < 6; ++i) {
    content::SimulateMouseWheelEvent(
        frame, over, gfx::Vector2d(-12, 0),
        i == 0 ? blink::WebMouseWheelEvent::kPhaseBegan
               : blink::WebMouseWheelEvent::kPhaseChanged);
  }
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return wheel()->FindBool("phased") == true; }));
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "dragging"; }));

  // The fingers rest for 400 ms (no events): still dragging, no switch.
  base::RunLoop rest;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, rest.QuitClosure(), base::Milliseconds(400));
  rest.Run();
  EXPECT_EQ(slider(), "dragging");
  EXPECT_EQ(window().space_id(), one);

  // They move on past the commit share, then lift: one lift, one space on.
  for (int i = 0; i < 8; ++i) {
    content::SimulateMouseWheelEvent(frame, over, gfx::Vector2d(-12, 0),
                                     blink::WebMouseWheelEvent::kPhaseChanged);
  }
  EXPECT_EQ(window().space_id(), one);
  content::SimulateMouseWheelEvent(frame, over, gfx::Vector2d(),
                                   blink::WebMouseWheelEvent::kPhaseEnded);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return wheel()->FindInt("lifts") == 1; }));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == two; }));
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "idle"; }));

  // A mouse wheel after the trackpad gesture (no phase) makes the window unphased again, so a Shift+wheel
  // drag ends on idle instead of waiting for a lift that never comes.
  content::SimulateMouseWheelEvent(frame, over, gfx::Vector2d(-12, 0),
                                   blink::WebMouseWheelEvent::kPhaseNone);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return wheel()->FindBool("phased") == false; }));
  EXPECT_EQ(wheel()->FindInt("lifts"), 1);
}

// A second trackpad swipe right after the first, with no pointer move between, must still switch: the sidebar would
// otherwise take the new swipe's events for the first one's momentum, which keeps coming until the fingers touch
// again. Each gesture's phase began reaches the sidebar as windows[id].wheel.touches and ends that cooldown, so with
// 3 spaces four swipes in a row, each followed by momentum that runs until the next touch, step one space each way:
// one, two, three, two, one.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesSwipesBackToBackEachSwitchOneSpace) {
  const std::string one = window().space_id();
  const std::string two = Create(window(), "Two");
  const std::string three = Create(window(), "Three");
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  auto slider = [&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-space-slider')"
                           "?.dataset.state ?? ''")
        .ExtractString();
  };
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "idle"; }));
  const gfx::Rect sidebar = shell().layout().sidebar_rect;
  const gfx::Point over(sidebar.x() + sidebar.width() / 2,
                        sidebar.y() + sidebar.height() / 2);
  base::DictValue state;
  auto touches = [&] {
    state = window().CurrentState();
    const base::DictValue* wheel = state.FindDict("windows")
                                       ->FindDict(window().window_id())
                                       ->FindDict("wheel");
    return wheel ? wheel->FindInt("touches").value_or(-1) : -1;
  };
  ASSERT_TRUE(window().wheel_watcher_for_testing());
  const int before = touches();
  content::RenderWidgetHost* host =
      frame->GetPrimaryMainFrame()->GetRenderWidgetHost();
  // A momentum event at the pointer, as macOS sends after the fingers lift.
  auto momentum = [&](int dx, blink::WebMouseWheelEvent::Phase phase) {
    blink::WebMouseWheelEvent wheel(blink::WebInputEvent::Type::kMouseWheel,
                                    blink::WebInputEvent::kNoModifiers,
                                    base::TimeTicks::Now());
    wheel.SetPositionInWidget(over.x(), over.y());
    wheel.delta_x = dx;
    wheel.momentum_phase = phase;
    host->ForwardWheelEvent(wheel);
  };
  int swipes = 0;
  // Fingers moving left (dx < 0) go to the next space. The pointer never moves.
  auto swipe = [&](int dx, const std::string& to) {
    ++swipes;
    for (int i = 0; i < 12; ++i) {
      content::SimulateMouseWheelEvent(
          frame, over, gfx::Vector2d(dx, 0),
          i == 0 ? blink::WebMouseWheelEvent::kPhaseBegan
                 : blink::WebMouseWheelEvent::kPhaseChanged);
    }
    EXPECT_EQ(touches(), before + swipes);
    ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "dragging"; }))
        << "swipe " << swipes << " never followed the fingers";
    window().wheel_watcher_for_testing()->OnFingersLifted();
    // The momentum comes every 16 ms until the switch lands, so the next swipe starts inside it with no pause.
    momentum(dx / 3, blink::WebMouseWheelEvent::kPhaseBegan);
    for (int i = 0; i < 60 && window().space_id() != to; ++i) {
      momentum(dx / 3, blink::WebMouseWheelEvent::kPhaseChanged);
      base::RunLoop frame_wait;
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, frame_wait.QuitClosure(), base::Milliseconds(16));
      frame_wait.Run();
    }
    EXPECT_EQ(window().space_id(), to) << "swipe " << swipes;
  };
  swipe(-12, two);
  swipe(-12, three);
  swipe(12, two);
  swipe(12, one);
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "idle"; }));
  EXPECT_EQ(window().space_id(), one);
}

#if BUILDFLAG(IS_MAC)
// The NSEvent monitor is app-wide, so a scroll begun on another window (or with no window) counted as a
// touch in every window, and each one rebuilt and republished its whole state. Only a touch in the frame's own
// NSWindow counts now.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesNativeTouchCountsOnlyInItsOwnWindow) {
  ASSERT_TRUE(content::WaitForLoadStop(shell().frame_contents()));
  CluWheelLiftWatcher* watcher = window().wheel_watcher_for_testing();
  ASSERT_TRUE(watcher);
  base::DictValue state;
  auto touches = [&] {
    state = window().CurrentState();
    const base::DictValue* wheel = state.FindDict("windows")
                                       ->FindDict(window().window_id())
                                       ->FindDict("wheel");
    return wheel ? wheel->FindInt("touches").value_or(-1) : -1;
  };
  const int before = touches();
  int elsewhere = 0;
  watcher->OnNativeTouch(nullptr);
  watcher->OnNativeTouch(&elsewhere);
  EXPECT_EQ(touches(), before);
  ASSERT_TRUE(watcher->native_window_for_testing());
  watcher->OnNativeTouch(watcher->native_window_for_testing());
  EXPECT_EQ(touches(), before + 1);
}
#endif

// Records every Animation.currentTime the frame sets, so a test can check that a settle starts
// one frame into its curve (a Web Animation paints its start time first, so starting at 0 held the strip a frame).
constexpr char kRecordSettleStarts[] = R"(
  window.cluStarts = [];
  const d = Object.getOwnPropertyDescriptor(Animation.prototype, 'currentTime');
  Object.defineProperty(Animation.prototype, 'currentTime', {
    configurable: true,
    get() { return d.get.call(this); },
    set(v) { window.cluStarts.push(v); d.set.call(this, v); },
  });
)";
constexpr char kSettleStartsMove[] =
    "window.cluStarts.length > 0 && Math.min(...window.cluStarts) >= 16";

// After a slow swipe the settle began 106 to 116 ms after the lift, because macOS holds phase
// ended 100 ms for momentum before Chromium sends it. The watcher's native monitor reports the lift at once
// (OnFingersLifted, what the NSEvent monitor calls), so the space switches with no phase ended ever sent, and
// Chromium's late one lifts nothing more. During the drag the neighbor sits one panel width away, the gap the
// commit's % transforms keep (it stepped from 214 to 198 px).
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest, CluSpacesSwipeSettlesOnTheNativeLift) {
  const std::string one = window().space_id();
  const std::string two = Create(window(), "Two");
  ASSERT_TRUE(window().ShowSpace(one));
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  auto slider = [&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-space-slider')"
                           "?.dataset.state ?? ''")
        .ExtractString();
  };
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "idle"; }));
  const gfx::Rect sidebar = shell().layout().sidebar_rect;
  const gfx::Point over(sidebar.x() + sidebar.width() / 2,
                        sidebar.y() + sidebar.height() / 2);
  base::DictValue state;
  auto lifts = [&] {
    state = window().CurrentState();
    const base::DictValue* wheel = state.FindDict("windows")
                                       ->FindDict(window().window_id())
                                       ->FindDict("wheel");
    return wheel ? wheel->FindInt("lifts").value_or(-1) : -1;
  };
  ASSERT_TRUE(window().wheel_watcher_for_testing());
  const int before = lifts();

  for (int i = 0; i < 12; ++i) {
    content::SimulateMouseWheelEvent(
        frame, over, gfx::Vector2d(-12, 0),
        i == 0 ? blink::WebMouseWheelEvent::kPhaseBegan
               : blink::WebMouseWheelEvent::kPhaseChanged);
  }
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "dragging"; }));
  constexpr char kGap[] = R"((() => {
    const cur = document.querySelector(
        '.clu-space-panel:not([data-peer]):not([data-outgoing])');
    const peer = document.querySelector('.clu-space-panel[data-peer]');
    if (!cur || !peer) return -1;
    return Math.round(peer.getBoundingClientRect().x -
        cur.getBoundingClientRect().x - cur.getBoundingClientRect().width);
  })())";
  // The neighbour rests one strip gap (STRIP_GAP, 16 px) past the current panel.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return std::abs(content::EvalJs(frame, kGap).ExtractInt() - 16) <= 1; }));
  EXPECT_EQ(window().space_id(), one);
  ASSERT_TRUE(content::ExecJs(frame, kRecordSettleStarts));

  // The fingers lift: no phase ended reaches the widget, and the space still switches.
  window().wheel_watcher_for_testing()->OnFingersLifted();
  EXPECT_EQ(lifts(), before + 1);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == two; }));
  // Every settle animation (the commit's, and main's switch picking it up) starts at least one frame into its curve,
  // so the settle never holds a frame or two and then steps.
  EXPECT_EQ(true, content::EvalJs(frame, kSettleStartsMove));
  // Chromium's own phase ended, 100 ms later, is not a second lift.
  content::SimulateMouseWheelEvent(frame, over, gfx::Vector2d(),
                                   blink::WebMouseWheelEvent::kPhaseEnded);
  ASSERT_TRUE(base::test::RunUntil([&] { return slider() == "idle"; }));
  EXPECT_EQ(lifts(), before + 1);
  EXPECT_EQ(window().space_id(), two);
}

// Leaving the Library by a swipe swapped it for the space list in one frame, the list
// appearing at x 79.8 or 158.4. Now, as the Library closes, the sidebar slides in from the Library's right edge on
// the exit's curve, with the Library drawn just left of it (.clu-library-exit), and lands on the space it was
// opened from.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesLibraryExitSlidesAsOneStrip) {
  const std::string one = window().space_id();
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  window().SetArchivePanel(true);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "!!document.querySelector('.clu-sidebar-library')")
        .ExtractBool();
  }));
  ASSERT_TRUE(content::ExecJs(frame, R"(
    window.cluExit = null;
    // A fresh Library must not mount in the frame it closed (a one-frame swap, then a stall). The exit
    // must draw the open Library's own node.
    window.cluLib = document.querySelector('.clu-sidebar-library .clu-library');
    new MutationObserver(() => {
      const ghost = document.querySelector('.clu-library-exit');
      const nav = document.querySelector('nav.clu-sidebar');
      // The newest: the Library's own slide may still sit on the reused nav.
      const anim = nav && nav.getAnimations().at(-1);
      if (ghost && anim && !window.cluExit) {
        window.cluExit = {
          from: anim.effect.getKeyframes()[0].transform,
          right: Math.round(ghost.getBoundingClientRect().right -
                            nav.getBoundingClientRect().left),
          same: !!window.cluLib && ghost.contains(window.cluLib),
        };
      }
    }).observe(document.body, {subtree: true, childList: true});
  )"));
  ASSERT_TRUE(content::ExecJs(frame, kRecordSettleStarts));
  const gfx::Rect sidebar = shell().layout().sidebar_rect;
  const gfx::Point over(sidebar.x() + sidebar.width() / 2,
                        sidebar.y() + sidebar.height() / 2);
  // Fingers left past the commit share of the widened sidebar, then lift.
  for (int i = 0; i < 24; ++i) {
    content::SimulateMouseWheelEvent(
        frame, over, gfx::Vector2d(-12, 0),
        i == 0 ? blink::WebMouseWheelEvent::kPhaseBegan
               : blink::WebMouseWheelEvent::kPhaseChanged);
  }
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "document.querySelector('.clu-sidebar-library')"
                           "?.dataset.swipe ?? ''")
               .ExtractString() == "dragging";
  }));
  window().wheel_watcher_for_testing()->OnFingersLifted();
  ASSERT_TRUE(base::test::RunUntil([&] { return !window().archive_panel(); }));
  // The sidebar started off to the right by what the Library still had to go, with the Library flush left of it.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, "!!window.cluExit").ExtractBool();
  }));
  const std::string from =
      content::EvalJs(frame, "window.cluExit.from").ExtractString();
  EXPECT_TRUE(base::StartsWith(from, "translateX(")) << from;
  EXPECT_FALSE(base::StartsWith(from, "translateX(-")) << from;
  EXPECT_NE(from, "translateX(0px)");
  EXPECT_EQ(content::EvalJs(frame, "window.cluExit.right").ExtractInt(), 0);
  EXPECT_EQ(true, content::EvalJs(frame, "window.cluExit.same"));
  // The Library's slide and the sidebar's both start one frame in: no held frame at the lift or the close.
  EXPECT_EQ(true, content::EvalJs(frame, kSettleStartsMove));
  // It finishes: no Library left behind, on the space it was opened from.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame,
                           "!document.querySelector('.clu-library-exit')")
        .ExtractBool();
  }));
  EXPECT_EQ(window().space_id(), one);
}

// 12.7 box 3: profiles isolate cookies and storage, lazy sessions, changing a space's profile -------------------------

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesProfilesIsolateCookiesAndStorage) {
  // Spaces A and B on the default profile, C on a new profile.
  const std::string a = window().space_id();
  const std::string a_row = Open(window(), "spaces/profile-probe.html?set=one");
  EXPECT_EQ(Probe(window(), a_row), "one/one");
  const std::string b = Create(window(), "B");
  const std::string b_row = Open(window(), "spaces/profile-probe.html");
  EXPECT_EQ(Probe(window(), b_row), "one/one");

  const std::string client = NewProfile("Client");
  ASSERT_FALSE(client.empty());
  const std::string c = Create(window(), "C", client);
  // C lives in the other profile: its window took over at the same bounds.
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowShowing(c); }));
  CluWindowState& other = *WindowShowing(c);
  EXPECT_NE(other.profile(), browser()->GetProfile());
  EXPECT_EQ(other.browser()->GetWindow()->GetBounds(),
            browser()->GetWindow()->GetBounds());
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  const std::string c_row = Open(other, "spaces/profile-probe.html");
  EXPECT_EQ(Probe(other, c_row), "none/none");

  // Moving C to the default profile asks first (it has a tab), then reloads its tab there.
  CluSpacesHandler handler(other.GetWeakPtr());
  CallFuture ask;
  handler.SetProfile(
      mojom::SpacesSetProfileInput::New(c, ProfileId(), std::nullopt),
      ask.GetCallback());
  ASSERT_TRUE(IsOk(ask.Get()));
  EXPECT_EQ(*ValueOf(ask.Get()).FindString("status"), "needs-confirmation");
  EXPECT_EQ(ValueOf(ask.Get()).FindInt("tabCount"), 1);
  EXPECT_EQ(spaces()->list().FindSpace(c)->profile_id, client);
  CallFuture moved;
  handler.SetProfile(mojom::SpacesSetProfileInput::New(c, ProfileId(), true),
                     moved.GetCallback());
  ASSERT_TRUE(IsOk(moved.Get()));
  EXPECT_EQ(spaces()->list().FindSpace(c)->profile_id, ProfileId());
  // The window follows C back into the default profile's window, where the probe sees the default profile's data.
  ASSERT_TRUE(base::test::RunUntil([&] {
    CluWindowState* w = WindowShowing(c);
    return w && w->profile() == browser()->GetProfile();
  }));
  ASSERT_TRUE(model().tree().Get(c_row));
  ASSERT_TRUE(window().ActivateRow(c_row));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(window(), c_row)));
  EXPECT_EQ(Probe(window(), c_row), "one/one");
  // A profile a space uses stays; once unused it can go.
  CluProfilesHandler profiles(window().GetWeakPtr());
  CallFuture in_use;
  ASSERT_TRUE(spaces()->SetSpaceProfile(b, client).has_value());
  profiles.Delete(mojom::ProfilesDeleteInput::New(client), in_use.GetCallback());
  EXPECT_EQ(Reason(in_use.Get()), "in-use");
  std::ignore = a;
}

// Spaces ▸ Change Profile ▸ lists the space menu's Set Profile ▸ rows (the space's profile checked and off) and
// its pick moves the space to the picked profile; the space's own profile is no pick.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesChangeProfilePickMovesTheSpace) {
  const std::string client = NewProfile("Client");
  ASSERT_FALSE(client.empty());
  const std::string b = Create(window(), "B");
  auto profile_rows = [&] {
    for (const MenuItem& item : window().space_menu().BuildSpaceMenu(b)) {
      if (item.id == CluSpaceMenu::kProfile) {
        return item.submenu;
      }
    }
    return std::vector<MenuItem>();
  };
  const std::string pick =
      base::StrCat({CluSpaceMenu::kProfilePrefix, client});
  const std::string own =
      base::StrCat({CluSpaceMenu::kProfilePrefix, ProfileId()});
  bool listed = false;
  for (const MenuItem& row : profile_rows()) {
    if (row.id == own) {
      EXPECT_TRUE(row.checked);
      EXPECT_FALSE(row.enabled);
    }
    listed |= row.id == pick && !row.checked && row.enabled;
  }
  EXPECT_TRUE(listed);
  EXPECT_FALSE(window().space_menu().RunSpaceItem(b, own));
  EXPECT_EQ(spaces()->list().FindSpace(b)->profile_id, ProfileId());
  window().space_menu().RunSpaceItem(b, pick);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return spaces()->list().FindSpace(b)->profile_id == client; }));
}

// Sessions are lazy: a profile loads only when a window shows one of its spaces. Data survives a restart.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       PRE_CluSpacesProfilesLoadLazilyAndKeepTheirData) {
  const std::string row =
      OpenUrl(window(), FixedOriginUrl("spaces/profile-probe.html?set=kept"));
  EXPECT_EQ(Probe(window(), row), "kept/kept");
  const std::string client = NewProfile("Client");
  std::ignore = spaces()->CreateSpace("Elsewhere", std::nullopt, std::nullopt,
                                      client);
  g_browser_process->local_state()->CommitPendingWrite();
  base::RunLoop loop;
  model().FlushForTesting(loop.QuitClosure());
  loop.Run();
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesProfilesLoadLazilyAndKeepTheirData) {
  ASSERT_EQ(spaces()->list().profiles().size(), 2u);
  const ProfileEntry& client = spaces()->list().profiles()[1];
  // Not loaded at launch.
  EXPECT_FALSE(g_browser_process->profile_manager()->GetProfileByPath(
      spaces()->ProfilePath(client.id)));
  const std::string elsewhere = spaces()->list().spaces().back().id;
  space_actions::SwitchWindowToSpace(&window(), elsewhere,
                                     /*close_source=*/false);
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowShowing(elsewhere); }));
  // Ready before the first page: the window and its pages are on the profile.
  CluWindowState& other = *WindowShowing(elsewhere);
  EXPECT_EQ(other.profile(), spaces()->LoadedProfile(client.id));
  const std::string row =
      OpenUrl(other, FixedOriginUrl("spaces/profile-probe.html"));
  EXPECT_EQ(Contents(other, row)->GetBrowserContext(),
            spaces()->LoadedProfile(client.id));
  // The default profile's cookie and storage survived the restart; the new profile sees neither.
  EXPECT_EQ(Probe(other, row), "none/none");
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  space_actions::SwitchWindowToSpace(&other, spaces()->list().spaces()[0].id,
                                     false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !window().hidden_by_switch(); }));
  const std::string home_row =
      OpenUrl(window(), FixedOriginUrl("spaces/profile-probe.html"));
  EXPECT_EQ(Probe(window(), home_row), "kept/kept");
}

// A profile Chromium opens no window for (locked by forced sign-in, which Rio never completes) refuses a switch to its
// space like a missing profile: no window, no crash at Browser::Create's CHECK, and the window stays where it was
//. Chromium's Profile Picker opens for it, as Chromium does for a locked profile.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesALockedProfileRefusesTheSwitch) {
  const std::string home = window().space_id();
  const std::string locked = NewProfile("Locked");
  auto elsewhere = spaces()->CreateSpace("Elsewhere", std::nullopt,
                                         std::nullopt, locked);
  ASSERT_TRUE(elsewhere.has_value());
  base::test::TestFuture<Profile*> loaded;
  spaces()->LoadProfile(locked, loaded.GetCallback());
  ASSERT_TRUE(loaded.Get());
  Profile* profile = loaded.Get();

  {
    signin_util::ScopedForceSigninSetterForTesting force_signin(true);
    ProfileAttributesEntry* entry =
        g_browser_process->profile_manager()
            ->GetProfileAttributesStorage()
            .GetProfileAttributesWithPath(profile->GetPath());
    ASSERT_TRUE(entry);
    entry->LockForceSigninProfile(true);
    EXPECT_FALSE(CluSpacesService::CanOpenWindow(*profile));

    // One action, one picker: the switch asks for it once (its LoadProfileForWindow).
    const size_t windows = space_actions::AllWindows().size();
    base::test::TestFuture<bool> switched;
    space_actions::SwitchWindowToSpace(&window(), *elsewhere,
                                       /*close_source=*/false,
                                       switched.GetCallback());
    EXPECT_FALSE(switched.Get());
    EXPECT_EQ(space_actions::AllWindows().size(), windows);
    EXPECT_FALSE(window().switch_pending());
    EXPECT_FALSE(window().hidden_by_switch());
    EXPECT_EQ(window().space_id(), home);
    EXPECT_TRUE(ProfilePicker::IsOpen());
    HideProfilePickerOnceLoaded();
    entry->LockForceSigninProfile(false);
  }

  // Unlocked, with forced sign-in off again, the same switch goes through.
  base::test::TestFuture<bool> unlocked;
  space_actions::SwitchWindowToSpace(&window(), *elsewhere,
                                     /*close_source=*/false,
                                     unlocked.GetCallback());
  EXPECT_TRUE(unlocked.Get());
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowShowing(*elsewhere); }));
  // Closing the picker unloaded the locked profile (upstream's ClearLockedProfilesFirstBrowserKeepAlive), so the
  // switch loaded it again: the same directory, a new Profile.
  EXPECT_EQ(WindowShowing(*elsewhere)->profile(),
            spaces()->LoadedProfile(locked));
  EXPECT_EQ(WindowShowing(*elsewhere)->profile()->GetPath(),
            spaces()->ProfilePath(locked));
}

// Changing the profile of a space a window shows to one forced sign-in locked is refused before a row moves: no window
// could follow the space there, and the window would keep a space its profile no longer has. The space,
// its rows and the window stay, and Chromium's Profile Picker opens.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAProfileChangeIntoALockedProfileIsRefused) {
  const std::string home = window().space_id();
  const std::string source = spaces()->list().FindSpace(home)->profile_id;
  // A tab, so an allowed change would first ask to confirm moving it.
  std::ignore = OpenUrl(window(), FixedOriginUrl("spaces/profile-probe.html"));
  const size_t rows = model().tree().Today(home).size();
  ASSERT_GT(rows, 0u);
  const std::string locked = NewProfile("Locked");
  base::test::TestFuture<Profile*> loaded;
  spaces()->LoadProfile(locked, loaded.GetCallback());
  ASSERT_TRUE(loaded.Get());

  signin_util::ScopedForceSigninSetterForTesting force_signin(true);
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(loaded.Get()->GetPath());
  ASSERT_TRUE(entry);
  entry->LockForceSigninProfile(true);
  EXPECT_TRUE(spaces()->IsProfileLocked(locked));

  base::test::TestFuture<
      base::expected<space_actions::SetProfileResult, SpacesError>>
      done;
  // Refused before the tab-count confirmation: nobody confirms a move that cannot happen.
  space_actions::SetSpaceProfile(home, locked, /*confirmed=*/false,
                                 done.GetCallback());
  ASSERT_FALSE(done.Get().has_value());
  EXPECT_EQ(done.Get().error(), SpacesError::kProfileLocked);
  EXPECT_EQ(spaces()->list().FindSpace(home)->profile_id, source);
  EXPECT_EQ(model().tree().Today(home).size(), rows);
  EXPECT_EQ(window().space_id(), home);
  EXPECT_FALSE(window().switch_pending());
  EXPECT_FALSE(window().hidden_by_switch());
  EXPECT_TRUE(ProfilePicker::IsOpen());
  HideProfilePickerOnceLoaded();
  entry->LockForceSigninProfile(false);
}

// Deleting the space a window shows sends the window to a neighbour whose profile can open a window, never to one
// forced sign-in locked; with no such neighbour the delete is refused before a row goes. No Profile
// Picker opens: nobody asked for the locked profile.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesADeleteNeverFallsBackToALockedProfile) {
  const std::string home = window().space_id();
  const std::string source = spaces()->list().FindSpace(home)->profile_id;
  const std::string locked = NewProfile("Locked");
  auto elsewhere = spaces()->CreateSpace("Elsewhere", std::nullopt,
                                         std::nullopt, locked);
  ASSERT_TRUE(elsewhere.has_value());
  // Elsewhere (locked), Home, Keep: Home's first neighbour is the locked one. Every other space is the locked
  // profile's.
  ASSERT_TRUE(spaces()->ReorderSpace(*elsewhere, 0).has_value());
  auto keep =
      spaces()->CreateSpace("Keep", std::nullopt, std::nullopt, source);
  ASSERT_TRUE(keep.has_value());
  ASSERT_TRUE(
      spaces()->ReorderSpace(*keep, spaces()->list().IndexOf(home) + 1)
          .has_value());
  ASSERT_EQ(spaces()->list().IndexOf(home), 1);
  for (const SpaceEntry& space : spaces()->list().spaces()) {
    if (space.id != home && space.id != *keep) {
      ASSERT_EQ(space.profile_id, locked);
    }
  }
  base::test::TestFuture<Profile*> loaded;
  spaces()->LoadProfile(locked, loaded.GetCallback());
  ASSERT_TRUE(loaded.Get());

  signin_util::ScopedForceSigninSetterForTesting force_signin(true);
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(loaded.Get()->GetPath());
  ASSERT_TRUE(entry);
  entry->LockForceSigninProfile(true);

  base::test::TestFuture<base::expected<void, SpacesError>> deleted;
  space_actions::DeleteSpace(home, deleted.GetCallback());
  ASSERT_TRUE(deleted.Get().has_value());
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowShowing(*keep); }));
  EXPECT_EQ(window().space_id(), *keep);
  EXPECT_FALSE(ProfilePicker::IsOpen());

  // Keep's only neighbour now is the locked space: the delete is refused and nothing goes.
  ASSERT_TRUE(
      window().CreateRow(Url("tabs/a.html"), *keep, /*activate=*/true)
          .has_value());
  const size_t rows = model().tree().Today(*keep).size();
  base::test::TestFuture<base::expected<void, SpacesError>> refused;
  space_actions::DeleteSpace(*keep, refused.GetCallback());
  ASSERT_FALSE(refused.Get().has_value());
  EXPECT_EQ(refused.Get().error(), SpacesError::kProfileLocked);
  EXPECT_TRUE(spaces()->list().FindSpace(*keep));
  EXPECT_EQ(model().tree().Today(*keep).size(), rows);
  EXPECT_EQ(window().space_id(), *keep);
  EXPECT_FALSE(ProfilePicker::IsOpen());
  entry->LockForceSigninProfile(false);
}

// A deleted profile's directory is gone on the next start.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       PRE_CluSpacesADeletedProfilesDirectoryIsRemoved) {
  const std::string doomed = NewProfile("Doomed");
  const base::FilePath path = spaces()->ProfilePath(doomed);
  ASSERT_FALSE(path.empty());
  CluProfilesHandler profiles(window().GetWeakPtr());
  CallFuture deleted;
  profiles.Delete(mojom::ProfilesDeleteInput::New(doomed), deleted.GetCallback());
  ASSERT_TRUE(IsOk(deleted.Get()));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !spaces()->list().FindProfile(doomed); }));
  g_browser_process->local_state()->CommitPendingWrite();
}

// A page of the profile that answers beforeunload with Stay keeps the profile, in Chromium and so in Clu.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAProfileKeptByBeforeUnloadStaysInClu) {
  const std::string kept = NewProfile("Kept");
  base::test::TestFuture<Profile*> loaded;
  spaces()->LoadProfile(kept, loaded.GetCallback());
  ASSERT_TRUE(loaded.Get());
  BrowserWindowInterface* private_window = CreateIncognitoBrowser(loaded.Get());
  ASSERT_TRUE(private_window);
  content::WebContents* page =
      private_window->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(page, Url("tabs/a.html")));
  ASSERT_TRUE(content::ExecJs(
      page,
      "window.keep = true; window.addEventListener('beforeunload', e => { "
      "if (window.keep) { e.preventDefault(); e.returnValue = ''; } });"));
  content::PrepContentsForBeforeUnloadTest(page);

  CluProfilesHandler profiles(window().GetWeakPtr());
  CallFuture deleted;
  profiles.Delete(mojom::ProfilesDeleteInput::New(kept), deleted.GetCallback());
  ASSERT_TRUE(IsOk(deleted.Get()));
  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  ASSERT_TRUE(dialog);
  dialog->view()->CancelAppModalDialog();
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(spaces()->list().FindProfile(kept));
  // The test's teardown closes every window; the page lets it go.
  ASSERT_TRUE(content::ExecJs(page, "window.keep = false"));
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesADeletedProfilesDirectoryIsRemoved) {
  EXPECT_EQ(spaces()->list().profiles().size(), 1u);
  // Chromium's DeleteProfileHelper removes the directory at startup at the latest; the test looks for any profile
  // directory besides the default one.
  base::ScopedAllowBlockingForTesting allow;
  const base::FilePath user_data =
      g_browser_process->profile_manager()->user_data_dir();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !base::PathExists(user_data.AppendASCII("Profile 1"));
  }));
}

// Moving a space to another profile writes Local State at once, not after its 10 s commit interval: a crash right
// after the move must not leave the registry naming the old profile for rows that have left it.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAProfileMoveReachesLocalStateAtOnce) {
  const std::string client = NewProfile("Client");
  const std::string moved =
      spaces()->CreateSpace("Moved", std::nullopt, std::nullopt, std::nullopt)
          .value();
  g_browser_process->local_state()->CommitPendingWrite();
  base::test::TestFuture<
      base::expected<space_actions::SetProfileResult, SpacesError>>
      done;
  space_actions::SetSpaceProfile(moved, client, /*confirmed=*/true,
                                 done.GetCallback());
  ASSERT_TRUE(done.Get().has_value());

  base::FilePath local_state_path;
  ASSERT_TRUE(base::PathService::Get(chrome::DIR_USER_DATA, &local_state_path));
  local_state_path = local_state_path.Append(chrome::kLocalStateFilename);
  auto on_disk = [&] {
    base::ScopedAllowBlockingForTesting allow;
    std::string text;
    if (!base::ReadFileToString(local_state_path, &text)) {
      return std::string();
    }
    std::optional<base::Value> value =
        base::JSONReader::Read(text, base::JSON_PARSE_RFC);
    const base::ListValue* list =
        value && value->is_dict()
            ? value->GetDict().FindListByDottedPath(kCluSpacesPref)
            : nullptr;
    if (!list) {
      return std::string();
    }
    for (const base::Value& space : *list) {
      const std::string* id = space.GetDict().FindString("id");
      if (id && *id == moved) {
        const std::string* profile = space.GetDict().FindString("profile_id");
        return profile ? *profile : std::string();
      }
    }
    return std::string();
  };
  // Well inside the 10 s interval.
  const base::TimeTicks deadline = base::TimeTicks::Now() + base::Seconds(3);
  while (on_disk() != client && base::TimeTicks::Now() < deadline) {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, loop.QuitClosure(), base::Milliseconds(50));
    loop.Run();
  }
  EXPECT_EQ(on_disk(), client);
}

// The cross-profile switch swaps windows with no flash and no doubled frame -------------------------------------------

// The switch shows the new window at once over the old one, already painted, and the old one hides in
// the same step. No frame shows both windows half transparent (two favorites strips, the names over each other).
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesTheCrossProfileSwitchSwapsWithoutADoubledFrame) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  struct Tick {
    float opacity;
    bool source_visible;
    bool frame_ready;
    int presentations;
  };
  std::vector<Tick> ticks;
  CluWindowFade::SetTickObserverForTesting(base::BindRepeating(
      [](std::vector<Tick>* ticks, float opacity, bool source_visible,
         bool frame_ready, int presentations) {
        ticks->push_back({opacity, source_visible, frame_ready, presentations});
      },
      &ticks));
  Shot(shell().frame_contents(), "cross-profile-0-before");
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  // The new profile's engines load with its first window: nothing else loads them, and the bar's engine rows and
  // engine name need them.
  EXPECT_TRUE(base::test::RunUntil([&] {
    return TemplateURLServiceFactory::GetForProfile(other->profile())->loaded();
  }));
  Shot(other->shell().frame_contents(), "cross-profile-1-after");
  ASSERT_EQ(ticks.size(), 2u);
  // The new window shows fully, its frame already drawn with its space, while the old one is still there under it
  // (no blank frame); the next step hides the old one. No step in between has either window part transparent.
  for (const Tick& tick : ticks) {
    EXPECT_EQ(tick.opacity, 1.f);
    EXPECT_TRUE(tick.frame_ready);
  }
  EXPECT_TRUE(ticks.front().source_visible);
  EXPECT_FALSE(ticks.back().source_visible);
  // The new window shows only once its compositor has put the painted frame on screen (the renderer's submission is
  // not enough), and the old one hides only once the new one has presented a frame at full opacity.
  EXPECT_EQ(ticks.front().presentations, 1);
  EXPECT_EQ(ticks.back().presentations, 2);
  EXPECT_FALSE(browser()->GetWindow()->IsVisible());
  EXPECT_TRUE(other->browser()->GetWindow()->IsVisible());
  EXPECT_EQ(other->browser()->GetWindow()->GetBounds(),
            browser()->GetWindow()->GetBounds());
  EXPECT_EQ(other->group_id(), window().group_id());

  // Back again: the hidden sibling shows, no third window is made.
  const size_t windows = space_actions::AllWindows().size();
  space_actions::SwitchWindowToSpace(other, home, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->hidden_by_switch(); }));
  EXPECT_EQ(space_actions::AllWindows().size(), windows);
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_EQ(window().space_id(), home);

  // A second switch inside the fade (a quick second press, key repeat) settles the running fade first: one window
  // stays on screen, never none.
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->FadeRunning(); }));
  space_actions::SwitchWindowToSpace(other, home, false);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !other->FadeRunning() && !window().FadeRunning(); }));
  content::RunAllTasksUntilIdle();
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_FALSE(other->browser()->GetWindow()->IsVisible());
  EXPECT_EQ(window().space_id(), home);
  // While the source of a running switch, a window takes no other switch.
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  EXPECT_TRUE(window().switch_pending());
  base::test::TestFuture<bool> refused;
  space_actions::SwitchWindowToSpace(&window(), home, false,
                                     refused.GetCallback());
  EXPECT_FALSE(refused.Get());
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));

  CluWindowFade::SetTickObserverForTesting({});

  // Closing the window on screen closes its hidden sibling too.
  content::WebContentsDestroyedWatcher gone(window().shell().frame_contents());
  other->browser()->GetWindow()->Close();
  gone.Wait();
}

// A two-finger swipe over the sidebar, as synthetic wheel events one display frame apart (no phases, so the
// 120 ms idle ends it). Resolves once the last event's frame drew. `total` px toward the next space over `n` events.
constexpr char kSidebarSwipe[] = R"(
  window.__cluSwipe = async (total, n) => {
    const slider = document.querySelector('.clu-space-slider');
    const frame = () => new Promise((r) => requestAnimationFrame(() => r()));
    for (let i = 0; i < n; i++) {
      slider.dispatchEvent(new WheelEvent('wheel', {deltaX: total / n, deltaY: 0, bubbles: true, cancelable: true}));
      await frame();
    }
    await frame();
    const peer = document.querySelector('.clu-space-panel[data-peer]');
    const favorites = document.querySelector('.clu-sidebar > .clu-favorites');
    return {
      state: slider.dataset.state || '',
      cross: slider.dataset.cross || '',
      peer: peer ? peer.dataset.spacePanel : '',
      peerText: peer ? peer.textContent : '',
      peerFavorites: peer ? peer.querySelectorAll('.clu-favorite').length : 0,
      favoritesMoved: favorites ? favorites.style.transform !== '' : false,
      // The page card under the covered page: the window's blended color shows through it, never the page's white.
      covered: document.querySelector('.clu-card')?.dataset.covered ?? '',
      cardBackground: getComputedStyle(document.querySelector('.clu-card')).backgroundColor,
    };
  };
  window.__cluRests = () => new Promise((resolve) => {
    const check = () => {
      const slider = document.querySelector('.clu-space-slider');
      if (slider && slider.dataset.state === 'idle' && !document.querySelector('.clu-space-panel[data-peer]')) resolve(true);
      else requestAnimationFrame(check);
    };
    check();
  });
  true;
)";

// The frame has drawn `space` (its switcher dot): a swipe that starts sooner sees no neighbour of another profile.
bool FrameKnowsSpace(content::WebContents* frame, const std::string& space) {
  return base::test::RunUntil([&] {
    return content::EvalJs(frame, base::StrCat({"!!document.querySelector('[data-space-id=\"", space, "\"]')"})) ==
           true;
  });
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesACrossProfileSwipeDrawsBothSidebarsMidDrag) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere =
      spaces()->CreateSpace("Elsewhere", std::nullopt, "violet", client).value();
  // The other profile's window and model exist once it has been shown; it gets a row of its own.
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  Open(*other, "tabs/b.html");
  space_actions::SwitchWindowToSpace(other, home, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->hidden_by_switch(); }));

  // The window publishes the neighbour's sidebar as a preview: its rows under its profile, none in its own tabs.
  const base::DictValue state = window().CurrentState();
  const base::DictValue* preview =
      state.FindDict("spacePreviews")->FindDict(elsewhere);
  ASSERT_TRUE(preview);
  EXPECT_EQ(*preview->FindString("profileId"), client);
  ASSERT_EQ(preview->FindList("today")->size(), 1u);
  const std::string row = (*preview->FindList("today"))[0].GetString();
  EXPECT_FALSE(state.FindDict("tabs")->contains(row));

  // Mid-drag: both sidebars side by side, the neighbour's drawn from the preview, and the page area covered.
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::ExecJs(frame, kSidebarSwipe));
  const base::DictValue mid =
      content::EvalJs(frame, "window.__cluSwipe(48, 12)").ExtractDict().Clone();
  EXPECT_EQ(*mid.FindString("state"), "dragging");
  EXPECT_EQ(*mid.FindString("cross"), "true");
  EXPECT_EQ(*mid.FindString("peer"), elsewhere);
  EXPECT_NE(mid.FindString("peerText")->find("Elsewhere"), std::string::npos);
  // The page fades out with the fingers instead of vanishing at the first frame.
  EXPECT_TRUE(shell().page_shown());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().page_opacity() < 1.f; }));
  EXPECT_EQ(*mid.FindString("covered"), "true");
  EXPECT_NE(*mid.FindString("cardBackground"), "rgb(255, 255, 255)");
  Shot(frame, "swipe-arc-cross-mid-drag");
  // The drag ends short of the commit share and velocity: it springs back (CluSpacesACrossProfileSwipeCancel...).
  EXPECT_EQ(content::EvalJs(frame, "window.__cluRests()"), true);
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().page_opacity() == 1.f; }));
  EXPECT_EQ(content::EvalJs(frame, "document.querySelector('.clu-card').dataset.covered ?? ''"), "");
  EXPECT_EQ(window().space_id(), home);
  EXPECT_FALSE(window().hidden_by_switch());
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesACrossProfileSwipeHandsOffWithoutADoubledFrame) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere =
      spaces()->CreateSpace("Elsewhere", std::nullopt, "violet", client).value();
  struct Tick {
    float opacity;
    bool source_visible;
    bool frame_ready;
    int presentations;
    bool source_active;
  };
  std::vector<Tick> ticks;
  views::Widget* source_widget = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(source_widget);
  CluWindowFade::SetTickObserverForTesting(base::BindRepeating(
      [](std::vector<Tick>* ticks, views::Widget* source, float opacity,
         bool source_visible, bool frame_ready, int presentations) {
        ticks->push_back({opacity, source_visible, frame_ready, presentations,
                          source->ShouldPaintAsActive()});
      },
      &ticks, source_widget));

  // A swipe past the commit share: the strip settles to the neighbour in this window first, then the windows swap.
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::ExecJs(frame, kSidebarSwipe));
  ASSERT_TRUE(FrameKnowsSpace(frame, elsewhere));
  const base::DictValue mid =
      content::EvalJs(frame, "window.__cluSwipe(150, 10)").ExtractDict().Clone();
  EXPECT_EQ(*mid.FindString("cross"), "true");
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }))
      << "slider " << content::EvalJs(frame, "document.querySelector('.clu-space-slider')?.dataset.state ?? ''").ExtractString()
      << ", switch pending " << window().switch_pending() << ", other window " << !!WindowShowing(elsewhere);
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  Shot(other->shell().frame_contents(), "swipe-arc-cross-after");
  // The same swap as a click's: the other window shows whole, already drawn, over this one, then this one hides.
  ASSERT_EQ(ticks.size(), 2u);
  for (const Tick& tick : ticks) {
    EXPECT_EQ(tick.opacity, 1.f);
    EXPECT_TRUE(tick.frame_ready);
  }
  EXPECT_TRUE(ticks.front().source_visible);
  EXPECT_FALSE(ticks.back().source_visible);
  // The target was key from its first frame at opacity 0, yet the window on screen kept its key
  // look (colored window buttons) until it hid; then it looks like any window again.
  EXPECT_TRUE(ticks.front().source_active);
  EXPECT_FALSE(source_widget->ShouldPaintAsActive());
  EXPECT_EQ(other->browser()->GetWindow()->GetBounds(),
            browser()->GetWindow()->GetBounds());
  // The other window rests on the space with its page, no slide of its own; this one rests on its space, unseen,
  // with its page uncovered for when it shows again.
  // The other window's space has no tab, so it shows no page; its frame may still be drawing its first state.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(other->shell().frame_contents(),
                           "document.querySelector('.clu-space-slider')?.dataset.state ?? ''") == "idle";
  }));
  EXPECT_TRUE(shell().page_shown());
  EXPECT_EQ(shell().page_opacity(), 1.f);
  EXPECT_EQ(content::EvalJs(frame, "window.__cluRests()"), true);
  EXPECT_EQ(window().space_id(), home);
  CluWindowFade::SetTickObserverForTesting({});
  // The key look it held for the swap leaves its window buttons working: back on it, its own close button closes it.
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  space_actions::SwitchWindowToSpace(other, home, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->hidden_by_switch(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return !window().FadeRunning(); }));
  content::WebContentsDestroyedWatcher gone(shell().frame_contents());
  ClickCloseButtonForTesting(source_widget);
  gone.Wait();
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesACrossProfileSwipeCancelSpringsBack) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere =
      spaces()->CreateSpace("Elsewhere", std::nullopt, "violet", client).value();
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::ExecJs(frame, kSidebarSwipe));
  ASSERT_TRUE(FrameKnowsSpace(frame, elsewhere));
  // 10% of the width, slowly: under the commit share and the flick speed.
  const base::DictValue mid =
      content::EvalJs(frame, "window.__cluSwipe(24, 8)").ExtractDict().Clone();
  EXPECT_EQ(*mid.FindString("cross"), "true");
  EXPECT_TRUE(*mid.FindBool("favoritesMoved") ||
              !content::EvalJs(frame, "!!document.querySelector('.clu-sidebar > .clu-favorites')").ExtractBool());
  EXPECT_EQ(content::EvalJs(frame, "window.__cluRests()"), true);
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().page_shown(); }));
  EXPECT_EQ(content::EvalJs(frame, "document.querySelector('.clu-sidebar > .clu-favorites')?.style.transform ?? ''"), "");
  EXPECT_EQ(window().space_id(), home);
  EXPECT_FALSE(window().hidden_by_switch());
  EXPECT_FALSE(window().switch_pending());
}

// A swipe no longer hides the page at its first frame. The frame fades it with the fingers and
// back with a spring back; a commit holds the page it switches to until the strip rests and that page has painted,
// then fades it in, so a loading space never shows white.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASwipeFadesThePageAndHoldsTheNextUntilItPaints) {
  const std::string one = window().space_id();
  const std::string first = Open(window(), "tabs/a.html");
  const std::string two = Create(window(), "Two");
  const std::string second = Open(window(), "tabs/b.html");
  // The swipe starts from the space with the page.
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return shell().page_shown() && window().ActiveRowId() == first;
  }));
  auto held = [&] {
    return *window().CurrentState().FindDict("windows")->FindDict(window().window_id())->FindBool("pageHeld");
  };
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  EXPECT_TRUE(shell().page_shown());
  EXPECT_EQ(shell().page_opacity(), 1.f);
  window().Swipe(CluWindowState::SwipePhase::kFade, 0.4, false);
  EXPECT_FLOAT_EQ(shell().page_opacity(), 0.4f);
  // Junk stays in range.
  window().Swipe(CluWindowState::SwipePhase::kFade, -3, false);
  EXPECT_EQ(shell().page_opacity(), CluShell::kHiddenPageOpacity);
  window().Swipe(CluWindowState::SwipePhase::kFade, 7, false);
  EXPECT_EQ(shell().page_opacity(), 1.f);
  // A cancel springs the same page back; the strip resting lands it.
  window().Swipe(CluWindowState::SwipePhase::kFade, 0.3, false);
  window().Swipe(CluWindowState::SwipePhase::kCancel, 30, false);
  window().Swipe(CluWindowState::SwipePhase::kFade, 0.9, false);
  EXPECT_FLOAT_EQ(shell().page_opacity(), 0.9f);
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  EXPECT_EQ(shell().page_opacity(), 1.f);
  EXPECT_FALSE(held());
  // A frame that never says the strip rests (it crashed mid-swipe) gets the page back at the cap.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kFade, 0, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().page_opacity() == 1.f; }));

  // A commit: the page it switches to stays out of sight under the strip, whatever the frame's fades say.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kFade, 0.2, false);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  EXPECT_EQ(window().space_id(), two);
  EXPECT_EQ(shell().page_opacity(), CluShell::kHiddenPageOpacity);
  EXPECT_TRUE(held());
  window().Swipe(CluWindowState::SwipePhase::kFade, 0.8, false);
  EXPECT_EQ(shell().page_opacity(), CluShell::kHiddenPageOpacity);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == second; }));
  EXPECT_TRUE(held());
  // The strip rests: that page has painted, so it fades in and the hold ends.
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
  EXPECT_EQ(shell().page_opacity(), 1.f);

  // A space whose page is still loading: the hold outlasts the strip until that page's first paint.
  const std::string three = Create(window(), "Three");
  base::expected<std::string, std::string> slow =
      window().CreateRow(embedded_test_server()->GetURL("/slow?2"), std::nullopt, /*activate=*/true);
  ASSERT_TRUE(slow.has_value());
  content::WebContents* loading = Contents(window(), slow.value());
  ASSERT_TRUE(window().ShowSpace(two));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == second; }));
  ASSERT_FALSE(loading->CompletedFirstVisuallyNonEmptyPaint());
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == slow.value(); }));
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  EXPECT_EQ(window().space_id(), three);
  EXPECT_TRUE(held());
  EXPECT_EQ(shell().page_opacity(), CluShell::kHiddenPageOpacity);
  ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
  EXPECT_TRUE(loading->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_EQ(shell().page_opacity(), 1.f);

  // A real swipe toward the space of the same profile: the page fades with the fingers over the blended color.
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == first; }));
  content::WebContents* frame = shell().frame_contents();
  ASSERT_TRUE(content::ExecJs(frame, kSidebarSwipe));
  const base::DictValue mid =
      content::EvalJs(frame, "window.__cluSwipe(48, 12)").ExtractDict().Clone();
  EXPECT_EQ(*mid.FindString("state"), "dragging");
  EXPECT_EQ(*mid.FindString("cross"), "");
  EXPECT_TRUE(shell().page_shown());
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().page_opacity() < 1.f; }));
  EXPECT_EQ(*mid.FindString("covered"), "true");
  EXPECT_NE(*mid.FindString("cardBackground"), "rgb(255, 255, 255)");
  Shot(frame, "swipe-arc-same-profile-mid-drag");
  EXPECT_EQ(content::EvalJs(frame, "window.__cluRests()"), true);
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().page_opacity() == 1.f && !held(); }));
  EXPECT_EQ(content::EvalJs(frame, "document.querySelector('.clu-card').dataset.covered ?? ''"), "");
  EXPECT_EQ(window().space_id(), one);
}

// A drag that begins while a held page still waits for its first paint, and springs back after the
// page painted during it, shows that page once the strip rests. The cap left running from before the drag kept it out
// of sight (and still clickable) until it fired.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesADragOverAHeldPageShowsItWhenItSpringsBack) {
  const std::string one = window().space_id();
  const std::string first = Open(window(), "tabs/a.html");
  const std::string later = Create(window(), "Later");
  base::expected<std::string, std::string> slow =
      window().CreateRow(embedded_test_server()->GetURL("/slow?2"), std::nullopt, /*activate=*/true);
  ASSERT_TRUE(slow.has_value());
  content::WebContents* loading = Contents(window(), slow.value());
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == first; }));
  auto held = [&] {
    return *window().CurrentState().FindDict("windows")->FindDict(window().window_id())->FindBool("pageHeld");
  };
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == slow.value(); }));
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  const base::ElapsedTimer since_hold;
  EXPECT_EQ(window().space_id(), later);
  ASSERT_TRUE(held());
  // The next drag begins before that page painted, and it paints during the drag, out of sight.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  ASSERT_FALSE(loading->CompletedFirstVisuallyNonEmptyPaint());
  window().Swipe(CluWindowState::SwipePhase::kFade, 0.5, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return loading->CompletedFirstVisuallyNonEmptyPaint(); }));
  EXPECT_TRUE(held());
  EXPECT_EQ(shell().page_opacity(), CluShell::kHiddenPageOpacity);
  // It springs back: the strip rests and the page fades in now, well before the cap of the first hold.
  window().Swipe(CluWindowState::SwipePhase::kCancel, 30, false);
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
  EXPECT_LT(since_hold.Elapsed(), CluWindowState::kPageHoldCap);
  EXPECT_EQ(shell().page_opacity(), 1.f);
  EXPECT_EQ(window().space_id(), later);
}

// A page out of sight stays drawn. At opacity 0 cc stopped drawing the page and viz throttled its
// renderer to about one frame a second after 3 undrawn frames, so a held page's first paint, and a dragged page's
// animations, waited on that throttle.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAPageOutOfSightKeepsItsFrameRate) {
  const std::string one = window().space_id();
  const std::string first = Open(window(), "tabs/a.html");
  Create(window(), "Two");
  const std::string second = Open(window(), "tabs/b.html");
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return shell().page_shown() && window().ActiveRowId() == first;
  }));
  auto held = [&] {
    return *window().CurrentState().FindDict("windows")->FindDict(window().window_id())->FindBool("pageHeld");
  };
  // Animation frames the page gets in one second. Each one repaints, so each submits a compositor frame (an
  // animation frame that changes nothing submits none, and viz only throttles after undrawn frames).
  auto frames = [&](const std::string& row) {
    return content::EvalJs(Contents(window(), row), R"(
        new Promise((resolve) => {
          let n = 0;
          const tick = () => {
            n++;
            document.body.style.backgroundColor = n % 2 ? 'rgb(250, 250, 250)' : 'rgb(251, 251, 251)';
            requestAnimationFrame(tick);
          };
          requestAnimationFrame(tick);
          setTimeout(() => resolve(n), 1000);
        }))")
        .ExtractInt();
  };
  // A slow drag past the fade: the current page is out of sight under the strip.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kFade, 0, false);
  EXPECT_GE(frames(first), 10);
  EXPECT_EQ(shell().page_opacity(), CluShell::kHiddenPageOpacity);
  EXPECT_GT(shell().PageLayerOpacityForTesting(), 0.f);
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  ASSERT_EQ(shell().page_opacity(), 1.f);
  // A commit: the page it switched to is held under the strip, which has not rested yet.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == second; }));
  ASSERT_TRUE(held());
  EXPECT_GE(frames(second), 10);
  EXPECT_TRUE(held());
  EXPECT_GT(shell().PageLayerOpacityForTesting(), 0.f);
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
  EXPECT_EQ(shell().page_opacity(), 1.f);
}

// A page area with nothing to paint is not held: an empty space's placeholder, a page area that
// shows no page (onboarding) and a crashed page each show at once, never after the 5 s cap.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAPageAreaWithNothingToPaintIsNotHeld) {
  const std::string one = window().space_id();
  const std::string first = Open(window(), "tabs/a.html");
  const std::string empty = Create(window(), "Empty");
  Create(window(), "Stuck");
  const GURL never = Url("tabs/never-paints.html");
  base::expected<std::string, std::string> stuck =
      window().CreateRow(never, std::nullopt, /*activate=*/true);
  ASSERT_TRUE(stuck.has_value());
  content::WebContents* page = Contents(window(), stuck.value());
  ASSERT_TRUE(base::test::RunUntil([&] { return page->GetLastCommittedURL() == never; }));
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == first; }));
  auto held = [&] {
    return *window().CurrentState().FindDict("windows")->FindDict(window().window_id())->FindBool("pageHeld");
  };

  // A swipe into the empty space: its placeholder never paints, so the page area ends its hold as the strip rests.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !shell().page_shown(); }));
  EXPECT_EQ(window().space_id(), empty);
  EXPECT_TRUE(held());
  {
    window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
    const base::ElapsedTimer since;
    ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
    EXPECT_LT(since.Elapsed(), CluWindowState::kPageHoldCap);
  }

  // The space with a page that never paints: a page area that shows no page waits for nothing.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveRowId() == stuck.value() && shell().page_shown(); }));
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  ASSERT_TRUE(held());
  ASSERT_FALSE(page->CompletedFirstVisuallyNonEmptyPaint());
  {
    // As onboarding hides the page view (UpdatePageShown()).
    shell().SetPageShown(false);
    window().HoldPage();
    const base::ElapsedTimer since;
    window().RevealPageWhenPainted();
    ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
    EXPECT_LT(since.Elapsed(), CluWindowState::kPageHoldCap);
    shell().SetPageShown(true);
  }

  // Its renderer crashes while the hold waits for its first paint: the sad tab shows at once.
  content::ScopedAllowRendererCrashes allow_crashes(page);
  {
    window().HoldPage();
    const base::ElapsedTimer since;
    window().RevealPageWhenPainted();
    ASSERT_TRUE(held());
    content::CrashTab(page);
    ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
    EXPECT_LT(since.Elapsed(), CluWindowState::kPageHoldCap);
  }
  // A hold that starts on the crashed page waits for nothing either.
  {
    window().HoldPage();
    const base::ElapsedTimer since;
    window().RevealPageWhenPainted();
    ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
    EXPECT_LT(since.Elapsed(), CluWindowState::kPageHoldCap);
  }
  EXPECT_EQ(shell().page_opacity(), 1.f);
}

// A switch to another profile's empty space holds no page in that profile's window. A new window
// holds until its rows are read, then sees its placeholder; a window that is ready never holds.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAnotherProfilesEmptySpaceIsNotHeld) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere =
      spaces()->CreateSpace("Elsewhere", std::nullopt, "violet", client).value();
  auto held = [](CluWindowState& w) {
    return *w.CurrentState().FindDict("windows")->FindDict(w.window_id())->FindBool("pageHeld");
  };
  const base::ElapsedTimer since_switch;
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !held(*other); }));
  EXPECT_LT(since_switch.Elapsed(), CluWindowState::kPageHoldCap);
  EXPECT_FALSE(other->shell().page_shown());
  EXPECT_EQ(other->shell().page_opacity(), 1.f);

  // Back, then to it again: its window shows the empty space already, so the fade holds nothing.
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  space_actions::SwitchWindowToSpace(other, home, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->hidden_by_switch(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return !window().FadeRunning(); }));
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  EXPECT_FALSE(held(*other));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  EXPECT_FALSE(held(*other));
  EXPECT_EQ(other->shell().page_opacity(), 1.f);
}

// W2 (next-1478 verify): leaving a just-made space while its 🙌 card showed left the card on, so every later switch
// back (a swipe, Ctrl+2) drew only the card. The space draws its name and rows when the window comes back.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesANewSpaceCardEndsWhenTheWindowLeavesIt) {
  const std::string one = window().space_id();
  Open(window(), "tabs/a.html");
  content::WebContents* frame = shell().frame_contents();
  const std::string two = Create(window(), "Two");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, "!!document.querySelector('.clu-new-space-card')") == true;
  }));
  // Ctrl+1 at once, inside the card's second.
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, "document.querySelector('.clu-sidebar')?.dataset.activeSpace ?? ''") == one;
  }));
  // Past the card's freshness (2 s), Ctrl+2.
  base::RunLoop later;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, later.QuitClosure(), base::Milliseconds(2500));
  later.Run();
  ASSERT_TRUE(window().ShowSpace(two));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, "!!document.querySelector('.clu-sidebar .clu-space-panel[data-space-panel=\"" + two + "\"]:not([data-outgoing])')") == true;
  }));
  EXPECT_EQ(content::EvalJs(frame, "!!document.querySelector('.clu-new-space-card')"), false);
  EXPECT_EQ(content::EvalJs(frame, "!!document.querySelector('.clu-sidebar .clu-url-pill, .clu-sidebar .clu-url-host')"), true);
  Shot(frame, "new-space-card-ends-after-leaving");
}

#if BUILDFLAG(IS_MAC)
// With the window in macOS full screen, switching to a space of another profile stays in that full-screen
// space. The other profile's window joins it over the whole screen, the full-screen window stays under it (hiding it
// would end the space), no window opens a full-screen space of its own, and switching back or on to a third profile
// stays there too.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASwitchInFullScreenStaysInThatFullScreen) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  const std::string third = NewProfile("Third");
  const std::string farther = spaces()
                                  ->CreateSpace("Farther", std::nullopt,
                                                "green", third)
                                  .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(host);
  const gfx::Rect screen = host->GetWindowBoundsInScreen();

  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(guest);
  // The full-screen window keeps its space under the other profile's window, which covers the screen in it.
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());
  EXPECT_TRUE(other->browser()->GetWindow()->IsVisible());
  EXPECT_FALSE(other->browser()->GetWindow()->IsFullscreen());
  EXPECT_EQ(FullScreenHostOf(guest), host);
  EXPECT_EQ(guest->GetWindowBoundsInScreen(), screen);

  // On to a third profile: it joins the same space, and the one it leaves lets go of it.
  space_actions::SwitchWindowToSpace(other, farther, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->hidden_by_switch(); }));
  CluWindowState* third_window = WindowShowing(farther);
  ASSERT_TRUE(third_window);
  ASSERT_TRUE(base::test::RunUntil([&] { return !third_window->FadeRunning(); }));
  views::Widget* far_guest = views::Widget::GetWidgetForNativeWindow(
      third_window->browser()->GetWindow()->GetNativeWindow());
  EXPECT_EQ(FullScreenHostOf(far_guest), host);
  EXPECT_FALSE(other->browser()->GetWindow()->IsVisible());
  EXPECT_EQ(FullScreenHostOf(guest), nullptr);
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());

  // Back home: the full-screen window is the one on screen again, and nothing else is left in its space.
  space_actions::SwitchWindowToSpace(third_window, home, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return third_window->hidden_by_switch(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return !window().FadeRunning(); }));
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());
  EXPECT_FALSE(third_window->browser()->GetWindow()->IsVisible());
  EXPECT_EQ(FullScreenHostOf(far_guest), nullptr);
  EXPECT_EQ(window().space_id(), home);

  // Out of full screen, a switch swaps windows as before: the source hides.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  EXPECT_FALSE(browser()->GetWindow()->IsVisible());
  EXPECT_EQ(FullScreenHostOf(guest), nullptr);
}

// True when `controller` is in no fullscreen transition: a callback deferred until one completes (a popup opened
// from a page in full screen) runs at once.
bool FullscreenTransitionComplete(FullscreenController* controller) {
  auto ran = std::make_shared<bool>(false);
  controller->RunOrDeferUntilTransitionIsComplete(base::BindOnce(
      [](std::shared_ptr<bool> ran) { *ran = true; }, ran));
  return *ran;
}

// The window that joined a full-screen space is the one the user works in. The host under it stays out
// of Cmd+' and the Window menu; the guest shows no window buttons of its own and follows the host's revealed bar. A
// page's full screen in the guest fills it in place. ⌃⌘F in the guest leaves the host's full screen: the guest
// becomes a window of its own, the host hides, and nothing is left in a fullscreen transition.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAJoinedWindowOwnsFocusButtonsAndFullScreen) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(host);
  EXPECT_FALSE(SkippedByWindowCyclingForTesting(host));
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(guest), host);

  // The host is skipped by window cycling and gives activation to the guest; its bar keeps the buttons, the guest
  // has none.
  EXPECT_TRUE(SkippedByWindowCyclingForTesting(host));
  EXPECT_TRUE(WindowButtonsShownForTesting(host));
  EXPECT_FALSE(WindowButtonsShownForTesting(guest));

  // The guest's top row takes the host's bar reveal, which a window out of full screen otherwise ignores.
  other->shell().SetTitlebarReveal(24, 72);
  EXPECT_EQ(other->shell().titlebar_reveal(), 24);
  other->shell().SetTitlebarReveal(0, 0);

  // The guest's controller counts it as full screen (the View menu reads Exit Full Screen); the host is its own.
  EXPECT_TRUE(IsInJoinedFullScreen(other->browser()));
  EXPECT_FALSE(IsInJoinedFullScreen(browser()));

  // A page's full screen in the guest fills it in place, with no full-screen transition of its own.
  Open(*other, "tabs/b.html");
  content::WebContents* page =
      other->browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(page);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  FullscreenController* controller =
      ExclusiveAccessManager::From(other->browser())->fullscreen_controller();
  controller->EnterFullscreenModeForTab(page->GetPrimaryMainFrame());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return controller->IsWindowFullscreenForTabOrPending(); }));
  EXPECT_FALSE(other->browser()->GetWindow()->IsFullscreen());
  EXPECT_EQ(FullScreenHostOf(guest), host);
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());
  controller->ExitFullscreenModeForTab(page);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !controller->IsWindowFullscreenForTabOrPending(); }));
  EXPECT_EQ(FullScreenHostOf(guest), host);

  // ⌃⌘F in the guest: the host leaves full screen, the guest stays on screen as a window of its own.
  controller->ToggleBrowserFullscreenMode(/*user_initiated=*/true);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !browser()->GetWindow()->IsFullscreen() &&
           !browser()->GetWindow()->IsVisible();
  }));
  EXPECT_EQ(FullScreenHostOf(guest), nullptr);
  EXPECT_TRUE(other->browser()->GetWindow()->IsVisible());
  EXPECT_FALSE(other->browser()->GetWindow()->IsFullscreen());
  EXPECT_FALSE(SkippedByWindowCyclingForTesting(host));
  EXPECT_FALSE(other->shell().chrome_state().fullscreen);
  other->shell().SetTitlebarReveal(24, 72);
  EXPECT_EQ(other->shell().titlebar_reveal(), 0);
  // The guest's controller saw the window leave full screen: no transition left open, nothing it started.
  EXPECT_FALSE(IsInJoinedFullScreen(other->browser()));
  EXPECT_TRUE(FullscreenTransitionComplete(controller));
  EXPECT_FALSE(controller->IsControllerInitiatedFullscreen());

  // The guest's own full screen works as any window's, in a space of its own.
  controller->ToggleBrowserFullscreenMode(/*user_initiated=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return other->browser()->GetWindow()->IsFullscreen(); }));
  EXPECT_EQ(FullScreenHostOf(guest), guest);
  controller->ToggleBrowserFullscreenMode(/*user_initiated=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !other->browser()->GetWindow()->IsFullscreen(); }));
}

// A window that joined another's full screen publishes full screen, so its floating sidebar draws
// no window buttons (the host's bar buttons sit over its top row and the guest's own are hidden). Its layout still
// follows its own chrome state.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAJoinedWindowsFloatingSidebarDrawsNoWindowButtons) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(host);
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(guest), host);
  EXPECT_FALSE(other->shell().chrome_state().fullscreen);
  EXPECT_FALSE(WindowButtonsShownForTesting(guest));
  auto published_fullscreen = [&] {
    return other->CurrentState()
        .FindDict("windows")
        ->FindDict(other->window_id())
        ->FindBool("fullscreen");
  };
  EXPECT_EQ(published_fullscreen(), true);

  // The guest's floating sidebar, opened as the frame's hot zone does, renders without the drawn window buttons.
  if (!other->shell().chrome_state().sidebar_hidden) {
    other->shell().ToggleSidebar();
  }
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !other->shell().sidebar_anim(); }));
  other->sidebar_peek().set_pointer_on_peek_for_testing(true);
  content::WebContents* peek_contents =
      other->shell().passive_contents(CluWindowSidebarPeek::kPeekSlot);
  ASSERT_TRUE(peek_contents);
  ASSERT_TRUE(content::WaitForLoadStop(peek_contents));
  CluShellHandler handler(other->GetWeakPtr());
  base::test::TestFuture<mojom::CallResultPtr> done;
  handler.SetSidebarPeek(
      mojom::ShellSetSidebarPeekInput::New(true, std::nullopt, std::nullopt),
      done.GetCallback());
  const mojom::CallResultPtr result = done.Take();
  ASSERT_TRUE(result && result->is_value_json());
  ASSERT_TRUE(other->sidebar_peek().is_open());
  EXPECT_EQ(true, content::EvalJs(peek_contents, R"(
      new Promise(resolve => {
        const check = () =>
            document.querySelector('[data-shell="sidebar-peek"]')
                ? resolve(true) : setTimeout(check, 20);
        check();
      }))"));
  EXPECT_EQ(false,
            content::EvalJs(peek_contents,
                            "!!document.querySelector('[data-shell=\"peek-lights\"]')"));

  // Out of the host's full screen the guest is a window of its own and publishes no full screen.
  ExclusiveAccessManager::From(other->browser())
      ->fullscreen_controller()
      ->ToggleBrowserFullscreenMode(/*user_initiated=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return FullScreenHostOf(guest) == nullptr; }));
  EXPECT_EQ(published_fullscreen(), false);
}

// A page's full screen in the joined guest runs as Chromium's browser to tab full screen, with no window
// change. It fills the window, Escape and document.exitFullscreen() end it, an extension's full screen leaves nothing
// pending, and the host leaving its full screen ends a page's full screen in the guest. After each step the guest's
// controller is in no transition, so a popup deferred until one completes opens at once.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAPageFullScreenInAJoinedWindowFillsAndEnds) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(host);
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(guest), host);

  Open(*other, "tabs/b.html");
  content::WebContents* page =
      other->browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(page);
  ASSERT_TRUE(content::WaitForLoadStop(page));
  ExclusiveAccessManager* access =
      ExclusiveAccessManager::From(other->browser());
  FullscreenController* controller = access->fullscreen_controller();
  EXPECT_TRUE(access->context()->IsFullscreen());
  EXPECT_FALSE(other->browser()->GetWindow()->IsFullscreen());
  const auto fills = [&] {
    const ShellLayout& layout = other->shell().layout();
    return layout.page_rect == gfx::Rect(layout.content_size);
  };
  const auto page_fullscreen = [&] {
    return content::EvalJs(page, "!!document.fullscreenElement")
        .ExtractBool();
  };
  // Resolves once the page is out of full screen (at once when it already is).
  constexpr char kWaitForExit[] =
      "document.fullscreenElement ? new Promise(r => "
      "document.addEventListener('fullscreenchange', () => r(true), "
      "{once: true})) : true";
  EXPECT_FALSE(fills());

  // The page's own request: full screen in place, the page fills the window.
  ASSERT_TRUE(content::ExecJs(page,
                              "document.documentElement.requestFullscreen()"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return controller->IsTabFullscreen() && fills(); }));
  EXPECT_TRUE(page_fullscreen());
  EXPECT_EQ(controller->GetFullscreenState(page).target_mode,
            content::FullscreenMode::kContent);
  EXPECT_TRUE(other->shell().chrome_state().content_fullscreen);
  EXPECT_FALSE(other->browser()->GetWindow()->IsFullscreen());
  EXPECT_EQ(FullScreenHostOf(guest), host);
  EXPECT_TRUE(FullscreenTransitionComplete(controller));

  // Escape ends it; the guest and the host stay in the host's full screen.
  EXPECT_TRUE(controller->HandleUserPressedEscape());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !controller->IsWindowFullscreenForTabOrPending() && !fills();
  }));
  EXPECT_TRUE(content::ExecJs(page, kWaitForExit));
  EXPECT_FALSE(page_fullscreen());
  EXPECT_EQ(FullScreenHostOf(guest), host);
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());
  EXPECT_TRUE(access->context()->IsFullscreen());
  EXPECT_TRUE(FullscreenTransitionComplete(controller));

  // So does the page's document.exitFullscreen().
  ASSERT_TRUE(content::ExecJs(page,
                              "document.documentElement.requestFullscreen()"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return controller->IsTabFullscreen() && fills(); }));
  EXPECT_TRUE(content::ExecJs(page, "document.exitFullscreen()"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !controller->IsWindowFullscreenForTabOrPending() && !fills();
  }));
  EXPECT_FALSE(page_fullscreen());
  EXPECT_EQ(FullScreenHostOf(guest), host);
  EXPECT_TRUE(FullscreenTransitionComplete(controller));

  // An extension's full screen (chrome.windows.update toggles it, the window itself not being full screen): the
  // guest already covers the screen, so nothing changes and nothing stays pending. The host keeps its full screen
  // and the guest's top row still follows its bar.
  controller->ToggleBrowserFullscreenModeWithExtension(
      GURL("chrome-extension://abcdefghijklmnopabcdefghijklmnop/"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return FullscreenTransitionComplete(controller); }));
  EXPECT_FALSE(controller->IsExtensionFullscreenOrPending());
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());
  EXPECT_EQ(FullScreenHostOf(guest), host);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !other->shell().chrome_state().content_fullscreen; }));
  EXPECT_FALSE(fills());
  other->shell().SetTitlebarReveal(24, 72);
  EXPECT_EQ(other->shell().titlebar_reveal(), 24);
  other->shell().SetTitlebarReveal(0, 0);

  // The host leaves its full screen while the page is full screen in the guest: the page's full screen ends with
  // it, and the guest becomes a window of its own with its normal layout.
  ASSERT_TRUE(content::ExecJs(page,
                              "document.documentElement.requestFullscreen()"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return controller->IsTabFullscreen() && fills(); }));
  ExclusiveAccessManager::From(browser())
      ->fullscreen_controller()
      ->ToggleBrowserFullscreenMode(/*user_initiated=*/true);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !browser()->GetWindow()->IsFullscreen() &&
           FullScreenHostOf(guest) == nullptr &&
           !controller->IsWindowFullscreenForTabOrPending() && !fills();
  }));
  EXPECT_TRUE(content::ExecJs(page, kWaitForExit));
  EXPECT_FALSE(page_fullscreen());
  EXPECT_FALSE(IsInJoinedFullScreen(other->browser()));
  EXPECT_FALSE(access->context()->IsFullscreen());
  EXPECT_FALSE(controller->IsControllerInitiatedFullscreen());
  EXPECT_TRUE(FullscreenTransitionComplete(controller));
  EXPECT_TRUE(other->browser()->GetWindow()->IsVisible());
  EXPECT_FALSE(other->shell().chrome_state().fullscreen);
}

// The host's bar close button sits over the joined guest's top row, so it closes the guest the user sees,
// and the hidden host goes with it, never the other way round.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesTheHostsCloseButtonClosesTheJoinedWindow) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  EXPECT_EQ(FullScreenHostOf(views::Widget::GetWidgetForNativeWindow(
                other->browser()->GetWindow()->GetNativeWindow())),
            host);
  content::WebContentsDestroyedWatcher guest_gone(other->shell().frame_contents());
  content::WebContentsDestroyedWatcher host_gone(window().shell().frame_contents());
  ClickCloseButtonForTesting(host);
  // A failing line says whether the click closed a window at all, and which one stayed, where Wait() ran into the
  // launcher's timeout. The guest goes first; the hidden host goes with it.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return guest_gone.IsDestroyed() || host_gone.IsDestroyed(); }));
  EXPECT_TRUE(guest_gone.IsDestroyed());
  EXPECT_TRUE(base::test::RunUntil([&] { return host_gone.IsDestroyed(); }));
}

// A switch that closes its source (an imported space) made from a joined guest joins the host's space
// too. The host keeps its full screen under the new window; nothing lands on the desktop.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAClosingGuestsTargetJoinsTheHost) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  const std::string third = NewProfile("Third");
  const std::string farther = spaces()
                                  ->CreateSpace("Farther", std::nullopt,
                                                "green", third)
                                  .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));

  content::WebContentsDestroyedWatcher gone(other->shell().frame_contents());
  space_actions::SwitchWindowToSpace(other, farther, /*close_source=*/true);
  gone.Wait();
  CluWindowState* third_window = WindowShowing(farther);
  ASSERT_TRUE(third_window);
  ASSERT_TRUE(base::test::RunUntil([&] { return !third_window->FadeRunning(); }));
  views::Widget* far_guest = views::Widget::GetWidgetForNativeWindow(
      third_window->browser()->GetWindow()->GetNativeWindow());
  EXPECT_EQ(FullScreenHostOf(far_guest), host);
  EXPECT_TRUE(browser()->GetWindow()->IsFullscreen());
  EXPECT_TRUE(SkippedByWindowCyclingForTesting(host));
  EXPECT_FALSE(WindowButtonsShownForTesting(far_guest));
}

// The full-screen window closes while a window of another profile is joined to its space
// (CluWindowState::ValidateSpace() closing the hidden window when its profile has no space left, or the profile
// going). The joined window leaves the space before the full-screen window hides: it becomes a window of its own at
// the full-screen window's windowed bounds, shows its own window buttons, and can open a full screen of its own.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAClosingFullScreenWindowLetsItsGuestGo) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  const gfx::Rect windowed = browser()->GetWindow()->GetBounds();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(host);
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(guest), host);
  ASSERT_TRUE(SkippedByWindowCyclingForTesting(host));

  // The close ValidateSpace() runs on a hidden window. The guest is let go inside it, before the window hides.
  content::WebContentsDestroyedWatcher host_gone(
      window().shell().frame_contents());
  browser()->GetWindow()->Close();
  EXPECT_EQ(FullScreenHostOf(guest), nullptr);
  host_gone.Wait();
  content::RunAllTasksUntilIdle();

  ui::BaseWindow* left = other->browser()->GetWindow();
  EXPECT_EQ(FullScreenHostOf(guest), nullptr);
  EXPECT_TRUE(left->IsVisible());
  EXPECT_FALSE(left->IsFullscreen());
  EXPECT_EQ(left->GetBounds(), windowed);
  EXPECT_FALSE(SkippedByWindowCyclingForTesting(guest));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return WindowButtonsShownForTesting(guest); }));
  ExclusiveAccessManager* access =
      ExclusiveAccessManager::From(other->browser());
  ASSERT_TRUE(access);
  EXPECT_FALSE(access->fullscreen_controller()->IsFullscreenForBrowser());

  // ⌃⌘F opens a full screen of the window's own.
  ui_test_utils::ToggleFullscreenModeAndWait(other->browser());
  EXPECT_TRUE(left->IsFullscreen());
  EXPECT_EQ(FullScreenHostOf(guest), guest);
}

// Restart to Update from a full-screen window that other profiles' space windows had joined must not crash, or
// relaunch as one regular window per space. A quit begins with chrome::OnClosingAllBrowsers(true) before any window
// closes. The next launch restores both windows, the host in full screen and its guest joined to it again
// (kCluRestoreJoinedPref), and the full-screen window the quit closes keeps its guest where it is (no release into
// windows the same quit is closing). A cancelled quit forgets the
// lists; the restored window takes its full screen once.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesQuittingFromAJoinedFullScreenKeepsBothWindows) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(host);
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  ASSERT_TRUE(base::test::RunUntil([&] { return !other->FadeRunning(); }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(guest), host);
  Open(*other, "tabs/a.html");
  const std::string shown = other->profile()->GetBaseName().AsUTF8Unsafe();
  const std::string hidden =
      browser()->GetProfile()->GetBaseName().AsUTF8Unsafe();
  const gfx::Rect windowed = host->GetRestoredBounds();
  ASSERT_FALSE(windowed.IsEmpty());

  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  // Cmd+Q sends it before the downloads alert, whose Don't Quit never sends the cancel: nothing counts as closing
  // until the quit closes windows (CloseAllBrowsersAndQuit()).
  EXPECT_FALSE(IsClosingAllWindows());
  browser_shutdown::SetTryingToQuit(true);
  EXPECT_TRUE(IsClosingAllWindows());
  const base::ListValue& last_active =
      local_state->GetList(prefs::kProfilesLastActive);
  EXPECT_EQ(last_active.size(), 2u);
  EXPECT_TRUE(std::ranges::contains(last_active, base::Value(shown)));
  EXPECT_TRUE(std::ranges::contains(last_active, base::Value(hidden)));
  base::ListValue full_screen;
  full_screen.Append(
      base::DictValue().Set("profile", hidden).Set("window", 0));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  EXPECT_TRUE(local_state->GetList(kCluRestoreHiddenPref).empty());
  base::ListValue joined;
  joined.Append(base::DictValue()
                    .Set("profile", shown)
                    .Set("window", 0)
                    .Set("host_profile", hidden)
                    .Set("host_window", 0));
  EXPECT_EQ(local_state->GetList(kCluRestoreJoinedPref), joined);
  // The quit closes the full-screen window under the guest: the guest leaves the host's child windows before the
  // host orders out (a bridged child left there fails a DCHECK). It takes the host's windowed bounds,
  // so the session saves those and not the display's frame, and leaving full screen after the relaunch goes back to
  // the windowed size.
  content::WebContentsDestroyedWatcher host_gone(
      window().shell().frame_contents());
  browser()->GetWindow()->Close();
  EXPECT_EQ(guest->GetWindowBoundsInScreen(), windowed);
  EXPECT_EQ(FullScreenHostOf(guest), nullptr);
  host_gone.Wait();
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(guest->IsClosed());
  EXPECT_EQ(WindowShowing(elsewhere), other);

  // A page's "Stay" cancels the quit.
  browser_shutdown::SetTryingToQuit(false);
  chrome::OnClosingAllBrowsers(false);
  EXPECT_FALSE(IsClosingAllWindows());
  EXPECT_TRUE(local_state->GetList(kCluRestoreFullScreenPref).empty());
  EXPECT_TRUE(local_state->GetList(kCluRestoreJoinedPref).empty());

  // The next launch: its first window takes the list out of Local State, and a window opened any other way than by
  // session restore (Cmd+N) ends it, so no later window of that profile enters full screen. A bare profile name
  // (what older builds wrote) names that profile's first window.
  LeaveFullScreenOf(guest);
  other->browser()->GetWindow()->Show();
  base::ListValue expected;
  expected.Append(shown);
  space_actions::ResetLaunchFullScreenForTesting();
  local_state->SetList(kCluRestoreFullScreenPref, expected.Clone());
  space_actions::RestoreFullScreenOnceForTesting(other, false);
  EXPECT_TRUE(local_state->GetList(kCluRestoreFullScreenPref).empty());
  space_actions::RestoreFullScreenOnceForTesting(other, true);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(other->browser()->GetWindow()->IsFullscreen());

  // A list a quit of this process writes (one Don't Quit stopped) is for the next launch, never read by this one.
  space_actions::ResetLaunchFullScreenForTesting();
  space_actions::RestoreFullScreenOnceForTesting(other, true);
  local_state->SetList(kCluRestoreFullScreenPref, expected.Clone());
  space_actions::RestoreFullScreenOnceForTesting(other, true);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(other->browser()->GetWindow()->IsFullscreen());
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), expected);

  // The session restore's window of that profile comes back in full screen, once.
  space_actions::ResetLaunchFullScreenForTesting();
  space_actions::RestoreFullScreenOnceForTesting(other, true);
  EXPECT_TRUE(local_state->GetList(kCluRestoreFullScreenPref).empty());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return other->browser()->GetWindow()->IsFullscreen(); }));
  space_actions::ResetLaunchFullScreenForTesting();
}

// With two windows of one profile, the one in full screen comes back in full screen, not the
// first window session restore brings back. Session restore reopens a profile's windows oldest first, so each
// window's place among its profile's windows names it.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesQuitRestoresTheWindowThatWasInFullScreen) {
  Open(window(), "tabs/a.html");
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  ui_test_utils::ToggleFullscreenModeAndWait(second);

  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  base::ListValue full_screen;
  full_screen.Append(base::DictValue()
                         .Set("profile", browser()
                                             ->GetProfile()
                                             ->GetBaseName()
                                             .AsUTF8Unsafe())
                         .Set("window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  chrome::OnClosingAllBrowsers(false);
  EXPECT_TRUE(local_state->GetList(kCluRestoreFullScreenPref).empty());

  // The relaunch: the older window comes back first and stays a window; the second one enters full screen.
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  ASSERT_FALSE(second->GetWindow()->IsFullscreen());
  space_actions::ResetLaunchFullScreenForTesting();
  local_state->SetList(kCluRestoreFullScreenPref, full_screen.Clone());
  space_actions::RestoreFullScreenOnceForTesting(&window(), true);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(browser()->GetWindow()->IsFullscreen());
  space_actions::RestoreFullScreenOnceForTesting(second_window, true);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return second->GetWindow()->IsFullscreen(); }));
  EXPECT_FALSE(browser()->GetWindow()->IsFullscreen());

  // Junk entries (no profile, a negative place, not a dict) are skipped.
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  base::ListValue junk;
  junk.Append(base::DictValue().Set("window", 0));
  junk.Append(base::DictValue()
                  .Set("profile", browser()
                                      ->GetProfile()
                                      ->GetBaseName()
                                      .AsUTF8Unsafe())
                  .Set("window", -1));
  junk.Append(7);
  space_actions::ResetLaunchFullScreenForTesting();
  local_state->SetList(kCluRestoreFullScreenPref, std::move(junk));
  space_actions::RestoreFullScreenOnceForTesting(&window(), true);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(browser()->GetWindow()->IsFullscreen());
  space_actions::ResetLaunchFullScreenForTesting();
}

// A Mini window never comes back with session restore, so an older one open at quit holds
// no place. Main window A, then a Mini window, then window B in full screen: B is saved as the profile's window 1 and
// comes back in full screen.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesQuitSkipsAnOlderMiniWindowForFullScreen) {
  Open(window(), "tabs/a.html");
  mini_windows::SetShowInactiveForTesting(true);
  ASSERT_TRUE(mini_windows::Open(browser()->GetProfile(),
                                 GURL(url::kAboutBlankURL),
                                 /*command_bar=*/false));
  ASSERT_TRUE(
      base::test::RunUntil([] { return mini_windows::All().size() == 1u; }));
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  ASSERT_LT(mini_windows::All()[0]->browser()->GetSessionID().id(),
            second->GetSessionID().id());
  ui_test_utils::ToggleFullscreenModeAndWait(second);

  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  base::ListValue full_screen;
  full_screen.Append(base::DictValue()
                         .Set("profile", browser()
                                             ->GetProfile()
                                             ->GetBaseName()
                                             .AsUTF8Unsafe())
                         .Set("window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  chrome::OnClosingAllBrowsers(false);

  // The relaunch, with the Mini window still open: A stays a window, B enters full screen.
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  ASSERT_FALSE(second->GetWindow()->IsFullscreen());
  space_actions::ResetLaunchFullScreenForTesting();
  local_state->SetList(kCluRestoreFullScreenPref, full_screen.Clone());
  space_actions::RestoreFullScreenOnceForTesting(&window(), true);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(browser()->GetWindow()->IsFullscreen());
  space_actions::RestoreFullScreenOnceForTesting(second_window, true);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return second->GetWindow()->IsFullscreen(); }));
  EXPECT_FALSE(browser()->GetWindow()->IsFullscreen());
  space_actions::ResetLaunchFullScreenForTesting();
  mini_windows::SetShowInactiveForTesting(false);
}

// A window showing in another window's full screen carries the display's frame, and the
// session saved that frame as its bounds. A real quit (AttemptExit(): BrowserCloseManager shuts the session services
// down before it closes any window, the guest first) saves the host's windowed bounds for it, so the relaunch brings
// it back in full screen and leaving full screen goes back to that windowed size.
// The quit and relaunch pairs: no startup tab, so each window shows what session restore brings back. Chromium puts
// a startup URL in the window that was active at the quit, where it becomes the shown row and the launch unloads the
// restored page, as CluRestoreBrowserTest and CluTabsRelaunchBrowserTest also avoid.
class CluSpacesRelaunchBrowserTest : public CluSpacesBrowserTest {
 protected:
  CluSpacesRelaunchBrowserTest() {
    set_open_about_blank_on_browser_launch(false);
  }

  // The open normal windows, once there are `count` of them and their spaces have loaded, else empty.
  static std::vector<CluWindowState*> LoadedWindows(size_t count) {
    std::vector<CluWindowState*> windows;
    for (CluWindowState* each : space_actions::AllWindows()) {
      if (each->browser()->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
          !each->browser()->IsDeleteScheduled()) {
        windows.push_back(each);
      }
    }
    if (windows.size() != count ||
        !std::ranges::all_of(windows, [](CluWindowState* each) {
          return each->model() && each->model()->loaded();
        })) {
      windows.clear();
    }
    return windows;
  }

  // True once every page of `windows` has stopped loading. Then none may be crashed (a
  // restored page the browser killed as a bad message, as the empty state's placeholder was before 573d3da3).
  static bool PagesSettled(const std::vector<CluWindowState*>& windows) {
    for (CluWindowState* each : windows) {
      TabStripModel* strip = each->browser()->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        if (strip->GetWebContentsAt(i)->IsLoading()) {
          return false;
        }
      }
    }
    return true;
  }
  static void ExpectNoPageCrashed(const std::vector<CluWindowState*>& windows) {
    ASSERT_TRUE(base::test::RunUntil([&] { return PagesSettled(windows); }));
    for (CluWindowState* each : windows) {
      TabStripModel* strip = each->browser()->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        EXPECT_FALSE(strip->GetWebContentsAt(i)->IsCrashed());
      }
    }
  }

  // `window`'s frame on screen.
  static gfx::Rect ScreenBounds(CluWindowState* window) {
    return views::Widget::GetWidgetForNativeWindow(
               window->browser()->GetWindow()->GetNativeWindow())
        ->GetWindowBoundsInScreen();
  }

  // True once `count` normal windows are open, each in a full screen of its own.
  static bool AllInFullScreen(size_t count) {
    const std::vector<CluWindowState*> windows = LoadedWindows(count);
    return !windows.empty() &&
           std::ranges::all_of(windows, [](CluWindowState* each) {
             return each->browser()->GetWindow()->IsFullscreen();
           });
  }
};

// On the tests display (x 1708 to 3148, y 1117 to 2017), where the test binaries open their windows.
constexpr gfx::Rect kGuestWindowedBounds(1780, 1180, 800, 560);

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesAJoinedGuestKeepsItsWindowedBoundsAcrossAQuit) {
  SessionStartupPref::SetStartupPref(
      browser()->GetProfile(), SessionStartupPref(SessionStartupPref::LAST));
  Open(window(), "tabs/b.html");
  browser()->GetWindow()->SetBounds(kGuestWindowedBounds);
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      second->GetWindow()->GetNativeWindow());
  ASSERT_EQ(host->GetRestoredBounds(), kGuestWindowedBounds);
  ASSERT_TRUE(JoinFullScreenOf(host, guest, base::DoNothing()));
  ASSERT_EQ(FullScreenHostOf(guest), host);
  ASSERT_NE(guest->GetWindowBoundsInScreen(), kGuestWindowedBounds);
  second->GetWindow()->Activate();
  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesAJoinedGuestKeepsItsWindowedBoundsAcrossAQuit) {
  BrowserWindowInterface* restored = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (BrowserWindowInterface* each : GetAllBrowserWindowInterfaces()) {
      TabStripModel* strip = each->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        content::NavigationController& controller =
            strip->GetWebContentsAt(i)->GetController();
        if (controller.GetEntryCount() > 0 &&
            controller.GetEntryAtIndex(controller.GetEntryCount() - 1)
                    ->GetURL()
                    .path() == "/tabs/a.html") {
          restored = each;
          return true;
        }
      }
    }
    return false;
  }));
  ASSERT_TRUE(restored->CreatedBySessionRestore());
  // The host and its guest are one profile's two full-screen windows, and each comes back in
  // full screen, one after the other (a same-profile join hides no host, so it is no pair to rejoin). Leaving full
  // screen gives the guest the host's windowed size the quit saved, not the display's frame.
  ASSERT_TRUE(base::test::RunUntil([] { return AllInFullScreen(2); }));
  content::RunAllTasksUntilIdle();
  ui_test_utils::ToggleFullscreenModeAndWait(restored);
  EXPECT_EQ(restored->GetWindow()->GetBounds(), kGuestWindowedBounds);
  space_actions::ResetLaunchFullScreenForTesting();
}

// The quit's bounds for a joined guest survive a session reset. The session has logged one
// command short of its reset threshold, so the guest's bounds command would cross it, and that reset would drop the
// command and rebuild the session from the live windows, where the guest still has the display's frame. The quit now
// resets the session itself before it writes, so no reset comes after its writes.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
    PRE_CluSpacesAJoinedGuestKeepsItsWindowedBoundsThroughASessionReset) {
  SessionStartupPref::SetStartupPref(
      browser()->GetProfile(), SessionStartupPref(SessionStartupPref::LAST));
  Open(window(), "tabs/b.html");
  browser()->GetWindow()->SetBounds(kGuestWindowedBounds);
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      second->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(JoinFullScreenOf(host, guest, base::DoNothing()));
  ASSERT_EQ(FullScreenHostOf(guest), host);
  second->GetWindow()->Activate();
  content::RunAllTasksUntilIdle();

  SessionService* service =
      SessionServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  SessionServiceTestHelper helper(service);
  sessions::CommandStorageManager* storage = helper.command_storage_manager();
  ASSERT_TRUE(base::test::RunUntil([&] { return !storage->pending_reset(); }));
  ASSERT_LT(storage->commands_since_reset(), 249);
  // The guest's own frame, the value a rebuild would write, so only the quit's command can bring the windowed size.
  const gfx::Rect frame = guest->GetWindowBoundsInScreen();
  while (storage->commands_since_reset() < 249) {
    service->SetWindowBounds(second->GetSessionID(), frame,
                             ui::mojom::WindowShowState::kNormal);
  }
  ASSERT_FALSE(storage->pending_reset());
  // The test's teardown quits, as in PRE_CluSpacesAJoinedGuestKeepsItsWindowedBoundsAcrossAQuit.
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
    CluSpacesAJoinedGuestKeepsItsWindowedBoundsThroughASessionReset) {
  BrowserWindowInterface* restored = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (BrowserWindowInterface* each : GetAllBrowserWindowInterfaces()) {
      TabStripModel* strip = each->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        content::NavigationController& controller =
            strip->GetWebContentsAt(i)->GetController();
        if (controller.GetEntryCount() > 0 &&
            controller.GetEntryAtIndex(controller.GetEntryCount() - 1)
                    ->GetURL()
                    .path() == "/tabs/a.html") {
          restored = each;
          return true;
        }
      }
    }
    return false;
  }));
  ASSERT_TRUE(restored->CreatedBySessionRestore());
  // In full screen, then at the windowed size, as in CluSpacesAJoinedGuestKeepsItsWindowedBoundsAcrossAQuit.
  ASSERT_TRUE(base::test::RunUntil([] { return AllInFullScreen(2); }));
  content::RunAllTasksUntilIdle();
  ui_test_utils::ToggleFullscreenModeAndWait(restored);
  EXPECT_EQ(restored->GetWindow()->GetBounds(), kGuestWindowedBounds);
  space_actions::ResetLaunchFullScreenForTesting();
}

// With no startup setting of its own, a quit and relaunch brings
// back every window, each at its bounds and the full-screen one in full screen. Chromium's default (a new tab page)
// restored none and opened one new window. Unlike the tests above, the PRE_ step leaves the startup pref alone.
// On the tests display, as kGuestWindowedBounds.
constexpr gfx::Rect kWindowedBounds(1800, 1200, 900, 600);

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesAQuitBringsBackEveryWindowByDefault) {
  PrefService* pref_service = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(
      pref_service->FindPreference(prefs::kRestoreOnStartup)->IsDefaultValue());
  ASSERT_EQ(SessionStartupPref::GetStartupPref(pref_service).type,
            SessionStartupPref::LAST);
  Open(window(), "tabs/b.html");
  browser()->GetWindow()->SetBounds(kWindowedBounds);
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesAQuitBringsBackEveryWindowByDefault) {
  // The restored window that shows `path`.
  auto showing = [](const char* path) -> BrowserWindowInterface* {
    for (BrowserWindowInterface* each : GetAllBrowserWindowInterfaces()) {
      TabStripModel* strip = each->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        content::NavigationController& controller =
            strip->GetWebContentsAt(i)->GetController();
        if (controller.GetEntryCount() > 0 &&
            controller.GetEntryAtIndex(controller.GetEntryCount() - 1)
                    ->GetURL()
                    .path() == path) {
          return each;
        }
      }
    }
    return nullptr;
  };
  BrowserWindowInterface* first = nullptr;
  BrowserWindowInterface* second = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    first = showing("/tabs/b.html");
    second = showing("/tabs/a.html");
    return first && second;
  }));
  ASSERT_NE(first, second);
  EXPECT_TRUE(first->CreatedBySessionRestore());
  EXPECT_TRUE(second->CreatedBySessionRestore());
  // Full screen comes back from what NoteLaunchWindow() recorded while each window was built
  // (launch_ordinal()), not from CreatedBySessionRestore() when the rows load. In 158 that flag still reads true here,
  // because BrowserInitState::set_is_session_restore(false), which ShowBrowser() calls, ignores its argument; so the
  // code that reads that flag passes this test too, and the check below pins what the code now reads.
  for (BrowserWindowInterface* each : {first, second}) {
    CluWindowState* state = CluWindowState::Get(each->GetUnownedUserDataHost());
    ASSERT_TRUE(state);
    EXPECT_TRUE(state->launch_ordinal().has_value());
  }
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return second->GetWindow()->IsFullscreen(); }));
  EXPECT_FALSE(first->GetWindow()->IsFullscreen());
  EXPECT_EQ(first->GetWindow()->GetBounds(), kWindowedBounds);
  space_actions::ResetLaunchFullScreenForTesting();
}

// Window A shows the empty state and window B, in full screen, shows a row. A's restored placeholder must not make A
// show the space's launch row, B's row, and take B's page into A (A would show B's page windowed, and B would stay in
// full screen with nothing selected). Each window comes back with its own page: B in full screen with its row, A
// windowed with its empty state.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesEachWindowKeepsItsOwnPageAcrossAQuit) {
  browser()->GetWindow()->SetBounds(kWindowedBounds);
  ASSERT_FALSE(window().ActiveTab());
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window && second_window->model();
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  content::RunAllTasksUntilIdle();
  // The space's last shown row, which the launch shows first, is B's.
  ASSERT_FALSE(window().ActiveTab());
  ASSERT_EQ(second_window->ActiveTab()->GetContents()->GetVisibleURL().path(),
            "/tabs/a.html");
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesEachWindowKeepsItsOwnPageAcrossAQuit) {
  CluWindowState* full = nullptr;
  CluWindowState* windowed = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    full = nullptr;
    windowed = nullptr;
    int count = 0;
    for (CluWindowState* each : space_actions::AllWindows()) {
      if (each->browser()->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
          each->browser()->IsDeleteScheduled()) {
        continue;
      }
      ++count;
      (each->browser()->GetWindow()->IsFullscreen() ? full : windowed) = each;
    }
    return count == 2 && full && windowed && full->model() &&
           windowed->model() && full->ActiveTab();
  }));
  // Every posted adoption task has run, so nothing moves the page later.
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(full->launch_ordinal(), 1);
  EXPECT_EQ(windowed->launch_ordinal(), 0);
  EXPECT_TRUE(full->browser()->GetWindow()->IsFullscreen());
  ASSERT_TRUE(full->ActiveTab());
  EXPECT_EQ(full->ActiveTab()->GetContents()->GetVisibleURL().path(),
            "/tabs/a.html");
  EXPECT_FALSE(windowed->ActiveTab());
  EXPECT_FALSE(windowed->browser()->GetWindow()->IsFullscreen());
  EXPECT_EQ(windowed->browser()->GetWindow()->GetBounds(), kWindowedBounds);
  space_actions::ResetLaunchFullScreenForTesting();
}

// Two windows on two spaces, neither with a page to tell its space by. Each comes back on its own
// space, not both on the one shown last.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesEachWindowComesBackOnItsOwnSpace) {
  const std::string home = window().space_id();
  const std::string work =
      spaces()
          ->CreateSpace("Work", std::nullopt, "green", ProfileId())
          .value();
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window && second_window->model();
  }));
  space_actions::SwitchWindowToSpace(second_window, work,
                                     /*close_source=*/false);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return second_window->space_id() == work; }));
  // The space shown last is the first window's.
  spaces()->SetLastSpace(home);
  EXPECT_EQ(window().space_id(), home);
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesEachWindowComesBackOnItsOwnSpace) {
  std::vector<CluWindowState*> windows;
  ASSERT_TRUE(base::test::RunUntil([&] {
    windows = LoadedWindows(2);
    return !windows.empty();
  }));
  content::RunAllTasksUntilIdle();
  std::vector<std::string> names;
  std::ranges::sort(windows, {}, [](CluWindowState* each) {
    return each->launch_ordinal().value_or(-1);
  });
  for (CluWindowState* each : windows) {
    const SpaceEntry* space = spaces()->list().FindSpace(each->space_id());
    names.push_back(space ? space->name : std::string());
  }
  EXPECT_EQ(names, (std::vector<std::string>{"Home", "Work"}));
  space_actions::ResetLaunchFullScreenForTesting();
}

// The Default window in full screen switches to a new space of a Work profile, so a Work window joins its full screen
// with that space's empty state, and the Default window hides under it. The Work window's placeholder never loaded,
// so without a new-tab entry its session holds no navigation and Chromium drops the window. A quit must also not drop
// the Default profile (the rule for a hidden window), or only the Work window comes back, in a full screen of its
// own. Both come back as they were: the Default window in full screen on its space with its page, and the Work window
// joined to that full screen on the Work space, with its empty state and no crashed page.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
    PRE_CluSpacesAJoinedSpaceWindowComesBackJoinedToItsHost) {
  Open(window(), "tabs/a.html");
  browser()->GetWindow()->SetBounds(kWindowedBounds);
  const std::string work = NewProfile("Work");
  const std::string work_space =
      spaces()->CreateSpace("Work", std::nullopt, "violet", work).value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  space_actions::SwitchWindowToSpace(&window(), work_space, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    other = WindowShowing(work_space);
    return other && !other->FadeRunning();
  }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(guest), host);
  ASSERT_FALSE(other->ActiveTab());
  // The user's last click is in the Work window.
  other->browser()->GetWindow()->Activate();
  const std::string shown = other->profile()->GetBaseName().AsUTF8Unsafe();
  const std::string hidden =
      browser()->GetProfile()->GetBaseName().AsUTF8Unsafe();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return g_browser_process->local_state()->GetFilePath(
               prefs::kProfileLastUsed) == other->profile()->GetBaseName();
  }));
  content::RunAllTasksUntilIdle();

  // The quit keeps both profiles: the Default window comes back in full screen and the Work window rejoins it.
  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  const base::ListValue& last_active =
      local_state->GetList(prefs::kProfilesLastActive);
  EXPECT_EQ(last_active.size(), 2u);
  EXPECT_TRUE(std::ranges::contains(last_active, base::Value(shown)));
  EXPECT_TRUE(std::ranges::contains(last_active, base::Value(hidden)));
  base::ListValue full_screen;
  full_screen.Append(base::DictValue().Set("profile", hidden).Set("window", 0));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  EXPECT_TRUE(local_state->GetList(kCluRestoreHiddenPref).empty());
  base::ListValue joined;
  joined.Append(base::DictValue()
                    .Set("profile", shown)
                    .Set("window", 0)
                    .Set("host_profile", hidden)
                    .Set("host_window", 0));
  EXPECT_EQ(local_state->GetList(kCluRestoreJoinedPref), joined);
  chrome::OnClosingAllBrowsers(false);
  // The test's teardown quits and writes them again.
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesAJoinedSpaceWindowComesBackJoinedToItsHost) {
  CluWindowState* host = nullptr;
  CluWindowState* guest = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    host = nullptr;
    guest = nullptr;
    int count = 0;
    for (CluWindowState* each : space_actions::AllWindows()) {
      if (each->browser()->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
          each->browser()->IsDeleteScheduled()) {
        continue;
      }
      ++count;
      if (each->profile()->GetBaseName().AsUTF8Unsafe() ==
          chrome::kInitialProfile) {
        host = each;
      } else {
        guest = each;
      }
    }
    if (count != 2 || !host || !guest || !host->model() ||
        !host->model()->loaded() || !guest->model() ||
        !guest->model()->loaded()) {
      return false;
    }
    views::Widget* host_widget = views::Widget::GetWidgetForNativeWindow(
        host->browser()->GetWindow()->GetNativeWindow());
    views::Widget* guest_widget = views::Widget::GetWidgetForNativeWindow(
        guest->browser()->GetWindow()->GetNativeWindow());
    return FullScreenHostOf(host_widget) == host_widget &&
           FullScreenHostOf(guest_widget) == host_widget;
  }));
  content::RunAllTasksUntilIdle();
  // Both from session restore, each its profile's window 0.
  EXPECT_TRUE(host->browser()->CreatedBySessionRestore());
  EXPECT_TRUE(guest->browser()->CreatedBySessionRestore());
  EXPECT_EQ(host->launch_ordinal(), 0);
  EXPECT_EQ(guest->launch_ordinal(), 0);
  // The Default window owns the full screen and waits under the Work window, as the switch left it; the Work window
  // shows in it and opens none of its own.
  EXPECT_TRUE(host->browser()->GetWindow()->IsFullscreen());
  EXPECT_TRUE(host->hidden_by_switch());
  EXPECT_FALSE(guest->hidden_by_switch());
  EXPECT_EQ(guest->group_id(), host->group_id());
  // The guest joined once the host's enter transition completed, so it covers the host's
  // final full-screen frame, not the windowed one it had while the transition ran.
  EXPECT_EQ(ScreenBounds(guest), ScreenBounds(host));
  // Each on its own space: Default's with its page, Work's with its empty state.
  auto space_name = [&](CluWindowState* window) {
    for (const SpaceEntry& space : spaces()->list().spaces()) {
      if (space.id == window->space_id()) {
        return space.name;
      }
    }
    return std::string();
  };
  EXPECT_EQ(space_name(guest), "Work");
  EXPECT_NE(space_name(host), "Work");
  ASSERT_TRUE(host->ActiveTab());
  EXPECT_EQ(host->ActiveTab()->GetContents()->GetVisibleURL().path(),
            "/tabs/a.html");
  EXPECT_FALSE(guest->ActiveTab());
  // No restored page of either window is crashed, the empty state's placeholder included: its new-tab entry from the
  // quit commits with sequence numbers Blink made (before the fix the browser killed it as a bad message). Checked
  // once every page has stopped loading.
  ExpectNoPageCrashed({host, guest});
  space_actions::ResetLaunchFullScreenForTesting();
}

// Default W1 and W2, each in a full screen of its own on its own macOS space. A profile with
// two full-screen windows restored none (both came back windowed); now both come back in full screen, each entering
// once the other's transition has ended, with its own page.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesTwoFullScreenWindowsOfAProfileComeBack) {
  Open(window(), "tabs/b.html");
  browser()->GetWindow()->SetBounds(kWindowedBounds);
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  content::RunAllTasksUntilIdle();

  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  const std::string profile =
      browser()->GetProfile()->GetBaseName().AsUTF8Unsafe();
  base::ListValue full_screen;
  full_screen.Append(
      base::DictValue().Set("profile", profile).Set("window", 0));
  full_screen.Append(
      base::DictValue().Set("profile", profile).Set("window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  EXPECT_TRUE(local_state->GetList(kCluRestoreHiddenPref).empty());
  EXPECT_TRUE(local_state->GetList(kCluRestoreJoinedPref).empty());
  chrome::OnClosingAllBrowsers(false);
  // The test's teardown quits and writes it again.
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesTwoFullScreenWindowsOfAProfileComeBack) {
  ASSERT_TRUE(base::test::RunUntil([] { return AllInFullScreen(2); }));
  content::RunAllTasksUntilIdle();
  std::vector<CluWindowState*> windows = LoadedWindows(2);
  ASSERT_EQ(windows.size(), 2u);
  std::ranges::sort(windows, {}, &CluWindowState::launch_ordinal);
  EXPECT_EQ(windows[0]->launch_ordinal(), 0);
  EXPECT_EQ(windows[1]->launch_ordinal(), 1);
  constexpr auto paths =
      std::to_array<std::string_view>({"/tabs/b.html", "/tabs/a.html"});
  for (size_t i = 0; i < windows.size(); ++i) {
    EXPECT_TRUE(windows[i]->browser()->CreatedBySessionRestore());
    EXPECT_TRUE(windows[i]->browser()->GetWindow()->IsFullscreen());
    ASSERT_TRUE(windows[i]->ActiveTab());
    EXPECT_EQ(windows[i]->ActiveTab()->GetContents()->GetVisibleURL().path(),
              paths[i]);
  }
  ExpectNoPageCrashed(windows);
  // W1 leaves full screen at its windowed bounds.
  ui_test_utils::ToggleFullscreenModeAndWait(windows[0]->browser());
  EXPECT_EQ(windows[0]->browser()->GetWindow()->GetBounds(), kWindowedBounds);
  space_actions::ResetLaunchFullScreenForTesting();
}

// Default W1 in a full screen of its own, and Default H in another, which a switch to a Work
// space hid under Work window G. A pair rejoined only when its host was its profile's single full-screen window, so H
// closed at launch as a hidden window. Now all three come back: W1 in its full screen, H in its own with G joined over
// it, H hidden under G as the switch left it, and no restored page crashed.
IN_PROC_BROWSER_TEST_F(
    CluSpacesRelaunchBrowserTest,
    PRE_CluSpacesAJoinedPairComesBackBesideAnotherFullScreenWindow) {
  Open(window(), "tabs/b.html");
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  const std::string work = NewProfile("Work");
  const std::string work_space =
      spaces()->CreateSpace("Work", std::nullopt, "violet", work).value();
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      second->GetWindow()->GetNativeWindow());
  space_actions::SwitchWindowToSpace(second_window, work_space, false);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return second_window->hidden_by_switch(); }));
  CluWindowState* other = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    other = WindowShowing(work_space);
    return other && !other->FadeRunning();
  }));
  ASSERT_EQ(FullScreenHostOf(views::Widget::GetWidgetForNativeWindow(
                other->browser()->GetWindow()->GetNativeWindow())),
            host);
  content::RunAllTasksUntilIdle();

  // Both Default windows come back in full screen, and the Work window rejoins the second.
  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  const std::string shown = other->profile()->GetBaseName().AsUTF8Unsafe();
  const std::string hidden =
      browser()->GetProfile()->GetBaseName().AsUTF8Unsafe();
  const base::ListValue& last_active =
      local_state->GetList(prefs::kProfilesLastActive);
  EXPECT_EQ(last_active.size(), 2u);
  EXPECT_TRUE(std::ranges::contains(last_active, base::Value(shown)));
  EXPECT_TRUE(std::ranges::contains(last_active, base::Value(hidden)));
  base::ListValue full_screen;
  full_screen.Append(base::DictValue().Set("profile", hidden).Set("window", 0));
  full_screen.Append(base::DictValue().Set("profile", hidden).Set("window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  EXPECT_TRUE(local_state->GetList(kCluRestoreHiddenPref).empty());
  base::ListValue joined;
  joined.Append(base::DictValue()
                    .Set("profile", shown)
                    .Set("window", 0)
                    .Set("host_profile", hidden)
                    .Set("host_window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreJoinedPref), joined);
  chrome::OnClosingAllBrowsers(false);
  // The test's teardown quits and writes them again.
}

IN_PROC_BROWSER_TEST_F(
    CluSpacesRelaunchBrowserTest,
    CluSpacesAJoinedPairComesBackBesideAnotherFullScreenWindow) {
  CluWindowState* own = nullptr;
  CluWindowState* host = nullptr;
  CluWindowState* guest = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    own = host = guest = nullptr;
    for (CluWindowState* each : LoadedWindows(3)) {
      if (each->profile()->GetBaseName().AsUTF8Unsafe() !=
          chrome::kInitialProfile) {
        guest = each;
      } else if (each->launch_ordinal() == 0) {
        own = each;
      } else {
        host = each;
      }
    }
    if (!own || !host || !guest) {
      return false;
    }
    views::Widget* own_widget = views::Widget::GetWidgetForNativeWindow(
        own->browser()->GetWindow()->GetNativeWindow());
    views::Widget* host_widget = views::Widget::GetWidgetForNativeWindow(
        host->browser()->GetWindow()->GetNativeWindow());
    views::Widget* guest_widget = views::Widget::GetWidgetForNativeWindow(
        guest->browser()->GetWindow()->GetNativeWindow());
    return FullScreenHostOf(own_widget) == own_widget &&
           FullScreenHostOf(host_widget) == host_widget &&
           FullScreenHostOf(guest_widget) == host_widget;
  }));
  content::RunAllTasksUntilIdle();
  for (CluWindowState* each : {own, host, guest}) {
    EXPECT_TRUE(each->browser()->CreatedBySessionRestore());
  }
  EXPECT_EQ(host->launch_ordinal(), 1);
  EXPECT_EQ(guest->launch_ordinal(), 0);
  EXPECT_TRUE(own->browser()->GetWindow()->IsFullscreen());
  EXPECT_TRUE(host->browser()->GetWindow()->IsFullscreen());
  EXPECT_FALSE(own->hidden_by_switch());
  EXPECT_TRUE(host->hidden_by_switch());
  EXPECT_FALSE(guest->hidden_by_switch());
  EXPECT_EQ(guest->group_id(), host->group_id());
  EXPECT_EQ(ScreenBounds(guest), ScreenBounds(host));
  EXPECT_NE(own->group_id(), host->group_id());
  ASSERT_TRUE(own->ActiveTab());
  EXPECT_EQ(own->ActiveTab()->GetContents()->GetVisibleURL().path(),
            "/tabs/b.html");
  ASSERT_TRUE(host->ActiveTab());
  EXPECT_EQ(host->ActiveTab()->GetContents()->GetVisibleURL().path(),
            "/tabs/a.html");
  EXPECT_FALSE(guest->ActiveTab());
  ExpectNoPageCrashed({own, host, guest});
  space_actions::ResetLaunchFullScreenForTesting();
}

// Session restore brings back every window of a profile it restores, the windows a cross-profile
// switch hid too. W1 (Default) switches to a Work space: W1 hides, W2 (Work) shows. W3, a second Work window, switches
// to a second Default space: W3 hides, W4 (Default) shows. Each profile still shows a window, so both come back, and
// the quit names W1 and W3 by their places so the relaunch closes them: the user gets back the two windows on screen,
// not four with the hidden ones showing stale spaces.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesAQuitLeavesWindowsHiddenByASwitchHidden) {
  const std::string second_home =
      spaces()
          ->CreateSpace("Second", std::nullopt, "blue", ProfileId())
          .value();
  Open(window(), "tabs/a.html");
  const std::string work = NewProfile("Work");
  const std::string work_space =
      spaces()->CreateSpace("Work", std::nullopt, "violet", work).value();
  space_actions::SwitchWindowToSpace(&window(), work_space, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* w2 = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    w2 = WindowShowing(work_space);
    return w2 && !w2->FadeRunning();
  }));
  Open(*w2, "tabs/b.html");
  BrowserWindowInterface* third = CreateBrowser(w2->profile());
  CluWindowState* w3 = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    w3 = CluWindowState::Get(third->GetUnownedUserDataHost());
    return w3 && w3->model();
  }));
  Open(*w3, "tabs/c.html");
  space_actions::SwitchWindowToSpace(w3, second_home, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return w3->hidden_by_switch(); }));
  CluWindowState* w4 = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    w4 = WindowShowing(second_home);
    return w4 && !w4->FadeRunning();
  }));
  ASSERT_NE(w4, &window());
  ASSERT_EQ(w4->profile(), browser()->GetProfile());
  Open(*w4, "tabs/icon.html");
  content::RunAllTasksUntilIdle();

  // The quit names W1 (Default's window 0) and W3 (Work's window 1); a cancelled quit forgets them.
  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  const base::ListValue& hidden = local_state->GetList(kCluRestoreHiddenPref);
  EXPECT_EQ(hidden.size(), 2u);
  EXPECT_TRUE(std::ranges::contains(
      hidden, base::Value(base::DictValue()
                              .Set("profile", browser()
                                                  ->GetProfile()
                                                  ->GetBaseName()
                                                  .AsUTF8Unsafe())
                              .Set("window", 0))));
  EXPECT_TRUE(std::ranges::contains(
      hidden,
      base::Value(base::DictValue()
                      .Set("profile",
                           w2->profile()->GetBaseName().AsUTF8Unsafe())
                      .Set("window", 1))));
  chrome::OnClosingAllBrowsers(false);
  EXPECT_TRUE(local_state->GetList(kCluRestoreHiddenPref).empty());
  // The test's teardown quits and writes them again.
}

// The profiles relaunch in kProfilesLastActive order, Default then Work. StartupBrowserCreator restores
// only the first synchronously (ProcessLastOpenedProfiles() sets kNo after it); Work goes through
// SessionService::RestoreIfNecessary() without SYNCHRONOUS. Closing hidden windows only while
// IsRestoringSynchronously() would bring W3 back as a third visible window showing c.html.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesAQuitLeavesWindowsHiddenByASwitchHidden) {
  // The open windows with a tab on `path`.
  auto showing = [](const char* path) {
    std::vector<BrowserWindowInterface*> windows;
    for (BrowserWindowInterface* each : GetAllBrowserWindowInterfaces()) {
      if (each->IsDeleteScheduled()) {
        continue;
      }
      TabStripModel* strip = each->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        content::NavigationController& controller =
            strip->GetWebContentsAt(i)->GetController();
        if (controller.GetEntryCount() > 0 &&
            controller.GetEntryAtIndex(controller.GetEntryCount() - 1)
                    ->GetURL()
                    .path() == path) {
          windows.push_back(each);
          break;
        }
      }
    }
    return windows;
  };
  ASSERT_TRUE(base::test::RunUntil([&] {
    return showing("/tabs/b.html").size() == 1u &&
           showing("/tabs/icon.html").size() == 1u &&
           showing("/tabs/a.html").empty() && showing("/tabs/c.html").empty();
  }));
  // Two windows, both from session restore and both on screen.
  int windows = 0;
  for (BrowserWindowInterface* each : GetAllBrowserWindowInterfaces()) {
    if (each->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        each->IsDeleteScheduled()) {
      continue;
    }
    ++windows;
    EXPECT_TRUE(each->CreatedBySessionRestore());
    EXPECT_TRUE(each->GetWindow()->IsVisible());
  }
  EXPECT_EQ(windows, 2);
  // The closed windows' rows stay in their spaces: a switch back makes their windows again.
  auto has_row = [](Profile* profile, const char* path) {
    CluModelService* rows = CluModelService::Get(profile);
    if (!rows || !rows->loaded()) {
      return false;
    }
    for (const TabNode* node : rows->tree().All()) {
      if (node->is_tab() && GURL(node->url).path() == path) {
        return true;
      }
    }
    return false;
  };
  Profile* default_profile = showing("/tabs/icon.html")[0]->GetProfile();
  Profile* work_profile = showing("/tabs/b.html")[0]->GetProfile();
  ASSERT_NE(default_profile, work_profile);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return has_row(default_profile, "/tabs/a.html"); }));
  EXPECT_TRUE(has_row(work_profile, "/tabs/c.html"));
  EXPECT_TRUE(
      g_browser_process->local_state()->GetList(kCluRestoreHiddenPref).empty());
  // The closed windows leave no Recently Closed entry, which would reopen a hidden space with every page
  // loading. The entries the PRE_ step's teardown made (it closes every window without a quit) load from its session
  // and are older than this process.
  const base::Time launched = base::Process::Current().CreationTime();
  ASSERT_FALSE(launched.is_null());
  for (Profile* profile : {default_profile, work_profile}) {
    sessions::TabRestoreService* closed =
        TabRestoreServiceFactory::GetForProfile(profile);
    ASSERT_TRUE(closed);
    for (const auto& entry : closed->entries()) {
      if (entry->timestamp >= launched) {
        EXPECT_NE(entry->type, sessions::tab_restore::WINDOW);
      }
    }
  }
  space_actions::ResetLaunchFullScreenForTesting();
}

// A page the launch opens (a link from another app, open -a Rio <url>) goes into the
// window session restore activates, else the profile's last restored window (SessionRestoreImpl::OpenStartupUrls()),
// and that can be a window the quit left hidden. Default has W1 (a.html) and W5 (c.html), and W5 switches to a Work
// space: W5 hides, W6 (Work) shows. W7, a third Default window, is the last one activated and closes, so Default is
// the last used profile and its session names no live active window. The relaunch puts the launch page in W5, the
// last Default window. W5 then stays, shown, with the page. Closing W5 a task later would take the page with it.
class CluSpacesLaunchPageBrowserTest : public CluSpacesBrowserTest {
 protected:
  static constexpr char kLaunchUrl[] = "http://probe.clu.test/tabs/launch.html";

  void SetUpCommandLine(base::CommandLine* command_line) override {
    CluSpacesBrowserTest::SetUpCommandLine(command_line);
    if (!content::IsPreTest()) {
      command_line->AppendArg(kLaunchUrl);
    }
  }
};

IN_PROC_BROWSER_TEST_F(CluSpacesLaunchPageBrowserTest,
                       PRE_CluSpacesALaunchPageKeepsTheHiddenWindowItOpensIn) {
  Open(window(), "tabs/a.html");
  BrowserWindowInterface* fifth = CreateBrowser(browser()->GetProfile());
  CluWindowState* w5 = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    w5 = CluWindowState::Get(fifth->GetUnownedUserDataHost());
    return w5 && w5->model();
  }));
  Open(*w5, "tabs/c.html");
  const std::string work = NewProfile("Work");
  const std::string work_space =
      spaces()->CreateSpace("Work", std::nullopt, "violet", work).value();
  space_actions::SwitchWindowToSpace(w5, work_space, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return w5->hidden_by_switch(); }));
  CluWindowState* w6 = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    w6 = WindowShowing(work_space);
    return w6 && !w6->FadeRunning();
  }));
  Open(*w6, "tabs/b.html");
  BrowserWindowInterface* seventh = CreateBrowser(browser()->GetProfile());
  seventh->GetWindow()->Activate();
  const std::string default_name =
      browser()->GetProfile()->GetBaseName().AsUTF8Unsafe();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return g_browser_process->local_state()->GetFilePath(
               prefs::kProfileLastUsed) ==
           browser()->GetProfile()->GetBaseName();
  }));
  CloseBrowserSynchronously(seventh);
  content::RunAllTasksUntilIdle();
  // The quit names W5 as Default's window 1.
  chrome::OnClosingAllBrowsers(true);
  EXPECT_TRUE(std::ranges::contains(
      g_browser_process->local_state()->GetList(kCluRestoreHiddenPref),
      base::Value(base::DictValue()
                      .Set("profile", default_name)
                      .Set("window", 1))));
  chrome::OnClosingAllBrowsers(false);
  EXPECT_EQ(
      g_browser_process->local_state()->GetFilePath(prefs::kProfileLastUsed),
      browser()->GetProfile()->GetBaseName());
}

IN_PROC_BROWSER_TEST_F(CluSpacesLaunchPageBrowserTest,
                       CluSpacesALaunchPageKeepsTheHiddenWindowItOpensIn) {
  // The open window with a page on `url`.
  auto holding = [](const GURL& url) -> BrowserWindowInterface* {
    for (BrowserWindowInterface* each : GetAllBrowserWindowInterfaces()) {
      TabStripModel* strip = each->GetTabStripModel();
      for (int i = 0; !each->IsDeleteScheduled() && i < strip->count(); ++i) {
        if (strip->GetWebContentsAt(i)->GetVisibleURL() == url) {
          return each;
        }
      }
    }
    return nullptr;
  };
  BrowserWindowInterface* launched = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    launched = holding(GURL(kLaunchUrl));
    return launched != nullptr;
  }));
  CluWindowState* state =
      CluWindowState::Get(launched->GetUnownedUserDataHost());
  ASSERT_TRUE(state);
  // The scenario: Chromium put the page in W5, Default's window 1, the window the quit left hidden.
  ASSERT_EQ(state->launch_ordinal(), 1);
  // Every restored page's task and the posted close have run.
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(holding(GURL(kLaunchUrl)), launched);
  EXPECT_FALSE(launched->IsDeleteScheduled());
  EXPECT_TRUE(launched->GetWindow()->IsVisible());
  int default_windows = 0;
  for (BrowserWindowInterface* each : GetAllBrowserWindowInterfaces()) {
    if (each->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
        !each->IsDeleteScheduled() &&
        each->GetProfile() == launched->GetProfile()) {
      ++default_windows;
    }
  }
  EXPECT_EQ(default_windows, 2);
  space_actions::ResetLaunchFullScreenForTesting();
}

// Session restore's fallback window for a profile with nothing to restore (its windows showed only
// empty spaces) is no session-restore window, and its rows can load before another profile's restored window asks for
// full screen. It ends only its own profile's entries, so the other profile's window still comes back in full screen.
IN_PROC_BROWSER_TEST_F(
    CluSpacesBrowserTest,
    CluSpacesAnotherProfilesFallbackWindowKeepsTheLaunchFullScreen) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere =
      spaces()->CreateSpace("Elsewhere", std::nullopt, "violet", client).value();
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    other = WindowShowing(elsewhere);
    return other && !other->FadeRunning();
  }));
  space_actions::SwitchWindowToSpace(other, home, false);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return other->hidden_by_switch() && !window().FadeRunning() &&
           browser()->GetWindow()->IsVisible();
  }));
  ASSERT_NE(other->profile(), browser()->GetProfile());

  PrefService* local_state = g_browser_process->local_state();
  base::ListValue full_screen;
  full_screen.Append(
      base::DictValue()
          .Set("profile", browser()->GetProfile()->GetBaseName().AsUTF8Unsafe())
          .Set("window", 0));
  space_actions::ResetLaunchFullScreenForTesting();
  local_state->SetList(kCluRestoreFullScreenPref, full_screen.Clone());
  // Client's fallback window loads its rows first, then Default's restored window.
  space_actions::RestoreFullScreenOnceForTesting(other, false);
  EXPECT_TRUE(local_state->GetList(kCluRestoreFullScreenPref).empty());
  space_actions::RestoreFullScreenOnceForTesting(&window(), true);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return browser()->GetWindow()->IsFullscreen(); }));
  ui_test_utils::ToggleFullscreenModeAndWait(browser());

  // A window of the same profile opened any other way (Cmd+N) still ends that profile's entries.
  space_actions::ResetLaunchFullScreenForTesting();
  local_state->SetList(kCluRestoreFullScreenPref, full_screen.Clone());
  space_actions::RestoreFullScreenOnceForTesting(&window(), false);
  space_actions::RestoreFullScreenOnceForTesting(&window(), true);
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(browser()->GetWindow()->IsFullscreen());
  space_actions::ResetLaunchFullScreenForTesting();
}

// Session restore drops a window whose tabs have no navigation (AddTabsToWindows()). The quit writes an empty
// space's placeholder a new-tab entry, so an older window showing one comes back and holds its place. Window A shows an
// empty space, window B shows a page in full screen: B is saved as the profile's window 1.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesQuitCountsAnOlderEmptySpaceWindowForFullScreen) {
  TabStripModel* strip = browser()->GetTabStripModel();
  std::unique_ptr<content::WebContents> placeholder =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  CluPlaceholder::Mark(placeholder.get());
  strip->InsertWebContentsAt(strip->count(), std::move(placeholder),
                             AddTabTypes::ADD_NONE);
  for (int i = strip->count() - 1; i >= 0; --i) {
    if (!CluPlaceholder::Is(strip->GetWebContentsAt(i))) {
      strip->DetachAndDeleteWebContentsAt(i);
    }
  }
  content::RunAllTasksUntilIdle();
  for (int i = 0; i < strip->count(); ++i) {
    content::WebContents* contents = strip->GetWebContentsAt(i);
    ASSERT_TRUE(CluPlaceholder::Is(contents) ||
                contents->GetController().GetEntryCount() == 0);
  }
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(second);

  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  base::ListValue full_screen;
  full_screen.Append(base::DictValue()
                         .Set("profile", browser()
                                             ->GetProfile()
                                             ->GetBaseName()
                                             .AsUTF8Unsafe())
                         .Set("window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  chrome::OnClosingAllBrowsers(false);
  EXPECT_TRUE(local_state->GetList(kCluRestoreFullScreenPref).empty());
  ui_test_utils::ToggleFullscreenModeAndWait(second);
}

// Window A, opened first, shows an empty space in its own full screen and window B shows a page in a normal window.
// The quit writes A's placeholder a new-tab entry, so session restore brings A back as the profile's window 0: the
// quit names it for full screen, and B comes back windowed.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesQuitWritesFullScreenForAnEmptySpaceWindow) {
  TabStripModel* strip = browser()->GetTabStripModel();
  std::unique_ptr<content::WebContents> placeholder =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  CluPlaceholder::Mark(placeholder.get());
  strip->InsertWebContentsAt(strip->count(), std::move(placeholder),
                             AddTabTypes::ADD_NONE);
  for (int i = strip->count() - 1; i >= 0; --i) {
    if (!CluPlaceholder::Is(strip->GetWebContentsAt(i))) {
      strip->DetachAndDeleteWebContentsAt(i);
    }
  }
  content::RunAllTasksUntilIdle();
  for (int i = 0; i < strip->count(); ++i) {
    content::WebContents* contents = strip->GetWebContentsAt(i);
    ASSERT_TRUE(CluPlaceholder::Is(contents) ||
                contents->GetController().GetEntryCount() == 0);
  }
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
  ASSERT_FALSE(second->GetWindow()->IsFullscreen());

  PrefService* local_state = g_browser_process->local_state();
  chrome::OnClosingAllBrowsers(true);
  base::ListValue full_screen;
  full_screen.Append(base::DictValue()
                         .Set("profile", browser()
                                             ->GetProfile()
                                             ->GetBaseName()
                                             .AsUTF8Unsafe())
                         .Set("window", 0));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  chrome::OnClosingAllBrowsers(false);
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
}

// A window's opening new-tab page becomes its placeholder and keeps its committed entry,
// which the session saves, so that window comes back after a relaunch and holds its place like any other.
void ShowOnlyANewTabPlaceholder(BrowserWindowInterface* browser) {
  TabStripModel* strip = browser->GetTabStripModel();
  // Marked before it joins the strip, as a window's opening page is (AdoptPage()): a page marked later has become a
  // row already, and closing the shown row would load that row as a second page.
  std::unique_ptr<content::WebContents> owned = content::WebContents::Create(
      content::WebContents::CreateParams(browser->GetProfile()));
  content::WebContents* ntp = owned.get();
  CluPlaceholder::Mark(ntp);
  strip->InsertWebContentsAt(strip->count(), std::move(owned),
                             AddTabTypes::ADD_NONE);
  std::ignore = content::NavigateToURL(ntp, GURL(chrome::kChromeUINewTabURL));
  for (int i = strip->count() - 1; i >= 0; --i) {
    if (strip->GetWebContentsAt(i) != ntp) {
      strip->DetachAndDeleteWebContentsAt(i);
    }
  }
  content::RunAllTasksUntilIdle();
}

// Window A shows an empty space on its new-tab placeholder and window B shows a page in full screen: B is the
// profile's window 1 after relaunch.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesQuitCountsANewTabPlaceholderWindowForFullScreen) {
  ShowOnlyANewTabPlaceholder(browser());
  TabStripModel* strip = browser()->GetTabStripModel();
  ASSERT_EQ(strip->count(), 1);
  ASSERT_TRUE(CluPlaceholder::Is(strip->GetWebContentsAt(0)));
  ASSERT_GT(strip->GetWebContentsAt(0)->GetController().GetEntryCount(), 0);
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  CluWindowState* second_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    second_window = CluWindowState::Get(second->GetUnownedUserDataHost());
    return second_window != nullptr;
  }));
  Open(*second_window, "tabs/a.html");
  ui_test_utils::ToggleFullscreenModeAndWait(second);

  PrefService* local_state = g_browser_process->local_state();
  const std::string profile =
      browser()->GetProfile()->GetBaseName().AsUTF8Unsafe();
  chrome::OnClosingAllBrowsers(true);
  base::ListValue full_screen;
  full_screen.Append(
      base::DictValue().Set("profile", profile).Set("window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), full_screen);
  chrome::OnClosingAllBrowsers(false);

  // The reverse: A in full screen on its placeholder, B windowed. A comes back first, so it is window 0.
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  chrome::OnClosingAllBrowsers(true);
  base::ListValue first;
  first.Append(base::DictValue().Set("profile", profile).Set("window", 0));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), first);
  chrome::OnClosingAllBrowsers(false);

  // Both in full screen: both come back in full screen (PlanQuitSessionRestoresTwoFullScreenWindowsOfOneProfile).
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  chrome::OnClosingAllBrowsers(true);
  base::ListValue both;
  both.Append(base::DictValue().Set("profile", profile).Set("window", 0));
  both.Append(base::DictValue().Set("profile", profile).Set("window", 1));
  EXPECT_EQ(local_state->GetList(kCluRestoreFullScreenPref), both);
  chrome::OnClosingAllBrowsers(false);
  ui_test_utils::ToggleFullscreenModeAndWait(second);
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
}

// A swipe on the sidebar to a space of another profile crashed. A window's titlebar watch took its accessory
// off the window as the window's views were torn down, and AppKit's relayout asked the half-destroyed frame for its
// titlebar height. Swipes across profiles in full screen (each window then watches the full-screen bar), a source
// window closed by a switch, and a joined window closed (the hidden full-screen window under it closes with it) all
// run with watches alive. CluSpacesAClosingFullScreenWindowLetsItsGuestGo closes a full-screen window under a joined
// one.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesSwipesAcrossProfilesAndClosingWindowsNeverCrash) {
  const auto swipe = [](CluWindowState* window, double dx) {
    window->Swipe(CluWindowState::SwipePhase::kBegin, dx / 3, false);
    window->Swipe(CluWindowState::SwipePhase::kUpdate, dx, false);
    window->Swipe(CluWindowState::SwipePhase::kUpdate, dx * 8, true);
    window->Swipe(CluWindowState::SwipePhase::kEnd, dx, false);
  };
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  const std::string third = NewProfile("Third");
  const std::string farther = spaces()
                                  ->CreateSpace("Farther", std::nullopt,
                                                "green", third)
                                  .value();
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser()->GetWindow()->IsFullscreen());
  views::Widget* host = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(host);

  // A swipe to the other profile's space: its window joins the full-screen space and follows the host's bar.
  swipe(&window(), 120);
  CluWindowState* other = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    other = WindowShowing(elsewhere);
    return other && !other->FadeRunning();
  }));
  views::Widget* guest = views::Widget::GetWidgetForNativeWindow(
      other->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(guest), host);

  // A swipe back home lets go of the bar, and one forward again joins it again.
  swipe(other, -120);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->hidden_by_switch(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return !window().FadeRunning(); }));
  swipe(&window(), 120);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !other->hidden_by_switch() && !other->FadeRunning(); }));
  ASSERT_EQ(FullScreenHostOf(guest), host);

  // A switch that closes its source while the source follows the bar (the old window of a cross-profile switch).
  {
    content::WebContentsDestroyedWatcher gone(other->shell().frame_contents());
    space_actions::SwitchWindowToSpace(other, farther, /*close_source=*/true);
    gone.Wait();
  }
  CluWindowState* third_window = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    third_window = WindowShowing(farther);
    return third_window && !third_window->FadeRunning();
  }));
  views::Widget* far_guest = views::Widget::GetWidgetForNativeWindow(
      third_window->browser()->GetWindow()->GetNativeWindow());
  ASSERT_EQ(FullScreenHostOf(far_guest), host);

  // The joined window closes while it follows the bar. No other window of its group is on screen, so the hidden
  // full-screen window under it closes with it (~CluWindowState) and nothing uses either window after.
  content::WebContentsDestroyedWatcher host_gone(
      window().shell().frame_contents());
  content::WebContentsDestroyedWatcher gone(
      third_window->shell().frame_contents());
  third_window->browser()->GetWindow()->Close();
  gone.Wait();
  host_gone.Wait();
  content::RunAllTasksUntilIdle();
}
#endif  // BUILDFLAG(IS_MAC)

// Fix pass (leftovers 7): a new profile's first window can take longer to paint than the old
// 1 s fallback on a busy Mac. The fade waits for that paint (up to CluWindowFade::kPaintCap): the new window stays at
// opacity 0 over the old one, then shows with its space already drawn.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesTheCrossProfileSwitchWaitsForALateFirstPaint) {
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  "violet", client)
                                    .value();
  struct Tick {
    float opacity;
    bool source_visible;
    bool frame_ready;
    int presentations;
  };
  std::vector<Tick> ticks;
  CluWindowFade::SetTickObserverForTesting(base::BindRepeating(
      [](std::vector<Tick>* ticks, float opacity, bool source_visible,
         bool frame_ready, int presentations) {
        ticks->push_back({opacity, source_visible, frame_ready, presentations});
      },
      &ticks));
  base::OnceClosure rise;
  CluWindowFade::SetPaintGateForTesting(base::BindRepeating(
      [](base::OnceClosure* rise, base::OnceClosure release) {
        *rise = std::move(release);
      },
      &rise));
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !rise.is_null(); }));

  // The frame painted; the rise holds 1.5 s, past the old fallback and under the cap.
  ASSERT_GT(CluWindowFade::kPaintCap, base::Milliseconds(1500));
  base::RunLoop late;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, late.QuitClosure(), base::Milliseconds(1500));
  late.Run();
  CluWindowState* other = WindowShowing(elsewhere);
  ASSERT_TRUE(other);
  EXPECT_TRUE(other->FadeRunning());
  EXPECT_TRUE(ticks.empty());
  EXPECT_TRUE(browser()->GetWindow()->IsVisible());
  EXPECT_FALSE(window().hidden_by_switch());

  std::move(rise).Run();
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  ASSERT_EQ(ticks.size(), 2u);
  for (const Tick& tick : ticks) {
    EXPECT_EQ(tick.opacity, 1.f);
    EXPECT_TRUE(tick.frame_ready);
  }
  EXPECT_TRUE(ticks.front().source_visible);
  EXPECT_EQ(ticks.front().presentations, 1);
  EXPECT_EQ(ticks.back().presentations, 2);
  EXPECT_TRUE(other->browser()->GetWindow()->IsVisible());
}

// A hidden sibling that last showed another space of its profile takes the target space before it shows.
// Its frame lands there without a slide, so the first frame on screen already shows the target space alone, never the
// old space sliding out.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAReusedSiblingShowsTheTargetSpaceWithoutASlide) {
  const std::string home = window().space_id();
  const std::string client = NewProfile("Client");
  const std::string work =
      spaces()->CreateSpace("Work", std::nullopt, "violet", client).value();
  const std::string work2 =
      spaces()->CreateSpace("Work 2", std::nullopt, "green", client).value();
  // Into Work 2 and back: the profile's window hides on Work 2.
  space_actions::SwitchWindowToSpace(&window(), work2, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  CluWindowState* other = WindowShowing(work2);
  ASSERT_TRUE(other);
  space_actions::SwitchWindowToSpace(other, home, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return other->hidden_by_switch(); }));
  ASSERT_EQ(other->space_id(), work2);

  // On to Work: the rise holds at the frame's paint, which is what shows first.
  base::OnceClosure rise;
  CluWindowFade::SetPaintGateForTesting(base::BindRepeating(
      [](base::OnceClosure* rise, base::OnceClosure release) {
        *rise = std::move(release);
      },
      &rise));
  space_actions::SwitchWindowToSpace(&window(), work, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return !rise.is_null(); }));
  EXPECT_EQ(other->space_id(), work);
  EXPECT_EQ(other->CurrentState()
                .FindDict("windows")
                ->FindDict(other->window_id())
                ->FindBool("spaceJump"),
            true);
  content::WebContents* frame = other->shell().frame_contents();
  EXPECT_EQ(content::EvalJs(frame,
                            "document.querySelector('.clu-space-slider')"
                            ".dataset.state"),
            "idle");
  EXPECT_EQ(content::EvalJs(
                frame,
                "[...document.querySelectorAll('.clu-space-slider "
                ".clu-space-panel')].map((p) => p.dataset.spacePanel)"
                ".join(',')"),
            work);
  CluWindowFade::SetPaintGateForTesting({});
  std::move(rise).Run();
  ASSERT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
  EXPECT_TRUE(other->browser()->GetWindow()->IsVisible());

  // On screen, a switch inside the profile slides again.
  ASSERT_TRUE(other->ShowSpace(work2));
  EXPECT_EQ(other->CurrentState()
                .FindDict("windows")
                ->FindDict(other->window_id())
                ->FindBool("spaceJump"),
            false);
}

// A Blank Window keeps its tabs to itself. It is on the window's profile, so its pages are signed
// in, but no space lists them, and no link, agent or space switch takes it for a main window.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesABlankWindowHasTabsOfItsOwn) {
  const size_t rows = model().tree().size();
  const size_t windows = space_actions::AllWindows().size();
  ASSERT_TRUE(window().RunCommand("window.newBlank"));
  CluWindowState* blank = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (CluWindowState* w : space_actions::AllWindows()) {
      if (w->is_blank()) {
        blank = w;
      }
    }
    return blank && blank->frame_ready_for_testing();
  }));
  EXPECT_EQ(space_actions::AllWindows().size(), windows + 1);
  EXPECT_EQ(blank->profile(), browser()->GetProfile());
  EXPECT_FALSE(blank->is_private());
  EXPECT_FALSE(blank->model());
  // It opens on the command bar with no switcher, no spaces and nothing in its list.
  EXPECT_TRUE(blank->command_session());
  base::DictValue state = blank->CurrentState();
  EXPECT_EQ(*state.FindDict("spaces")->FindDict(blank->space_id())->FindString(
                "name"),
            kBlankSpaceName);
  EXPECT_EQ(state.FindList("spaceOrder")->size(), 1u);
  EXPECT_FALSE(blank->RunCommand("spaces.goto1"));
  EXPECT_FALSE(blank->CanRunCommand("spaces.newSpace"));

  const base::expected<std::string, std::string> row = blank->CreateRow(
      Url("spaces/profile-probe.html"), std::nullopt, /*activate=*/true);
  ASSERT_TRUE(row.has_value());
  ASSERT_TRUE(content::WaitForLoadStop(Contents(*blank, row.value())));
  EXPECT_EQ(blank->ActiveRowId(), row.value());
  EXPECT_EQ(model().tree().size(), rows);
  EXPECT_FALSE(model().tree().Get(row.value()));
  state = blank->CurrentState();
  EXPECT_EQ(state.FindDict("spaces")
                ->FindDict(blank->space_id())
                ->FindList("today")
                ->size(),
            1u);
  // A page handed to a main window goes to one with spaces, though the Blank Window was used last.
  EXPECT_NE(mini_windows::LastMainWindow(), blank);

  // It has a place among the windows' spaces, so the other windows' spaces are kept while it is open.
  const std::vector<WindowSpace> saved = ReadWindowSpaces(
      g_browser_process->local_state()->GetList(kCluWindowSpacesPref));
  EXPECT_TRUE(std::ranges::contains(saved, std::string(kBlankWindowSpace),
                                    &WindowSpace::space_id));
  EXPECT_TRUE(std::ranges::contains(saved, window().space_id(),
                                    &WindowSpace::space_id));

  // Its tab moves to a space, the page as it is, and the window goes with its last tab.
  content::WebContents* page = Contents(*blank, row.value());
  space_actions::MoveBlankTabs(blank, {row.value()}, window().space_id());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return space_actions::AllWindows().size() == windows; }));
  EXPECT_EQ(model().tree().size(), rows + 1);
  ASSERT_TRUE(window().ActiveTab());
  EXPECT_EQ(window().ActiveTab()->GetContents(), page);
}

// After a relaunch a Blank Window is one again: no space lists its tabs.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesABlankWindowComesBackAsOne) {
  Open(window(), "tabs/a.html");
  space_actions::OpenBlankWindow(browser()->GetProfile());
  CluWindowState* blank = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (CluWindowState* each : space_actions::AllWindows()) {
      if (each->is_blank()) {
        blank = each;
      }
    }
    return blank && blank->frame_ready_for_testing();
  }));
  const base::expected<std::string, std::string> row = blank->CreateRow(
      Url("tabs/b.html"), std::nullopt, /*activate=*/true);
  ASSERT_TRUE(row.has_value());
  ASSERT_TRUE(
      content::WaitForLoadStop(blank->FindTab(row.value())->GetContents()));
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesABlankWindowComesBackAsOne) {
  CluWindowState* blank = nullptr;
  CluWindowState* main = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    blank = nullptr;
    main = nullptr;
    for (CluWindowState* each : space_actions::AllWindows()) {
      (each->is_blank() ? blank : main) = each;
    }
    return blank && main && main->model() && blank->ActiveTab();
  }));
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(blank->ActiveTab()->GetContents()->GetVisibleURL().path(),
            "/tabs/b.html");
  for (const std::string& id : main->model()->tree().Today(main->space_id())) {
    EXPECT_FALSE(main->model()->tree().Get(id)->url.ends_with("/tabs/b.html"));
  }
  space_actions::ResetLaunchFullScreenForTesting();
}

// A tab group comes back with its tabs. Chromium saves none of it: connecting the last session's copy to a saved group
// crashed the relaunch (a CHECK) once this window had made its own group of the rows.
IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       PRE_CluSpacesATabGroupComesBack) {
  const std::string a = Open(window(), "tabs/a.html");
  const std::string b = Open(window(), "tabs/b.html");
  ASSERT_TRUE(model()
                  .mutable_tree()
                  .CreateGroup({a, b}, "Trip", "blue", model().NowMs())
                  .has_value());
  model().Commit();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !browser()->GetTabStripModel()->group_model()->ListTabGroups()
                .empty();
  }));
}

IN_PROC_BROWSER_TEST_F(CluSpacesRelaunchBrowserTest,
                       CluSpacesATabGroupComesBack) {
  ASSERT_TRUE(
      base::test::RunUntil([] { return !LoadedWindows(1).empty(); }));
  CluWindowState* main = LoadedWindows(1).front();
  const CluTabTree& tree = main->model()->tree();
  TabStripModel* strip = main->browser()->GetTabStripModel();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return strip->group_model()->ListTabGroups().size() == 1u;
  }));
  content::RunAllTasksUntilIdle();
  std::set<std::string> groups;
  for (const std::string& id : tree.Today(main->space_id())) {
    if (const std::string& group = tree.Get(id)->group_id; !group.empty()) {
      groups.insert(tree.GetGroup(group)->name);
    }
  }
  EXPECT_EQ(groups, std::set<std::string>{"Trip"});
  EXPECT_TRUE(tab_groups::TabGroupSyncServiceFactory::GetForProfile(
                  main->browser()->GetProfile())
                  ->GetAllGroups()
                  .empty());
}

// 12.7 box 4: a private window keeps nothing ---------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesAPrivateWindowKeepsNothingAfterClose) {
  Profile* regular = browser()->GetProfile();
  const size_t rows = model().tree().size();
  CluWindowHandler handler(window().GetWeakPtr());
  CallFuture opened;
  handler.NewPrivate(opened.GetCallback());
  ASSERT_TRUE(IsOk(opened.Get()));
  CluWindowState* incognito = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (CluWindowState* w : space_actions::AllWindows()) {
      if (w->is_private()) {
        incognito = w;
      }
    }
    return incognito && incognito->frame_ready_for_testing();
  }));
  // A private window opens on the command bar, in one unsaved "Private" space, with no switcher or swipe.
  EXPECT_TRUE(incognito->command_session());
  const base::DictValue state = incognito->CurrentState();
  EXPECT_EQ(state.FindDict("windows")->FindDict(incognito->window_id())->FindBool(
                "private"),
            true);
  EXPECT_EQ(*state.FindDict("spaces")->FindDict(incognito->space_id())->FindString(
                "name"),
            kPrivateSpaceName);
  EXPECT_EQ(state.FindList("spaceOrder")->size(), 1u);
  EXPECT_FALSE(incognito->RunCommand("spaces.goto1"));

  const GURL secret = Url("spaces/profile-probe.html?set=secret");
  base::expected<std::string, std::string> row =
      incognito->CreateRow(secret, std::nullopt, true);
  ASSERT_TRUE(row.has_value());
  ASSERT_TRUE(content::WaitForLoadStop(Contents(*incognito, row.value())));
  EXPECT_EQ(Probe(*incognito, row.value()), "secret/secret");
  // A link from it opens in it.
  base::expected<std::string, std::string> links = incognito->CreateRow(
      Url("spaces/private-links.html"), std::nullopt, true);
  ASSERT_TRUE(links.has_value());
  ASSERT_TRUE(content::WaitForLoadStop(Contents(*incognito, links.value())));
  const int strip_before = incognito->browser()->GetTabStripModel()->count();
  ASSERT_TRUE(content::ExecJs(Contents(*incognito, links.value()),
                              "document.getElementById('blank').click()"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return incognito->browser()->GetTabStripModel()->count() > strip_before;
  }));

  // Closing it discards everything: the off-the-record profile goes with its cookies.
  Profile* otr = incognito->profile();
  ASSERT_TRUE(otr->IsOffTheRecord());
  incognito->browser()->GetWindow()->Close();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !regular->HasPrimaryOTRProfile(); }));

  // No tab rows, no archive rows, no history, no cookie in the persistent profile.
  EXPECT_EQ(model().tree().size(), rows);
  base::test::TestFuture<ArchivePage> archive;
  model().ListArchive(std::string(), std::string(), 100, archive.GetCallback());
  EXPECT_TRUE(archive.Get().rows.empty());
  ui_test_utils::HistoryEnumerator history(regular);
  for (const GURL& url : history.urls()) {
    EXPECT_NE(url.path(), secret.path()) << url;
  }
  const std::string probe = Open(window(), "spaces/profile-probe.html");
  EXPECT_EQ(Probe(window(), probe), "none/none");
}

// Moving a tab to a space of another profile ---------------------------------------------------------------------------

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesMovingATabToAnotherProfileAsksAndReloadsThere) {
  const std::string row = Open(window(), "spaces/profile-probe.html?set=here");
  const std::string client = NewProfile("Client");
  const std::string elsewhere = spaces()
                                    ->CreateSpace("Elsewhere", std::nullopt,
                                                  std::nullopt, client)
                                    .value();
  // Move To lists the other profile's space.
  CluTabsHandler tabs(window().GetWeakPtr());
  CallFuture first;
  tabs.Move(mojom::TabsMoveInput::New(row, TodayOf(elsewhere, 0), std::nullopt,
                                      std::nullopt, std::nullopt),
            first.GetCallback());
  ASSERT_TRUE(IsOk(first.Get()));
  EXPECT_EQ(*ValueOf(first.Get()).FindString("status"), "needs-confirmation");
  EXPECT_EQ(*ValueOf(first.Get()).FindString("reason"), "cross-profile");
  EXPECT_TRUE(model().tree().Get(row));

  CallFuture confirmed;
  tabs.Move(mojom::TabsMoveInput::New(row, TodayOf(elsewhere, 0), true,
                                      std::nullopt, std::nullopt),
            confirmed.GetCallback());
  ASSERT_TRUE(IsOk(confirmed.Get()));
  EXPECT_EQ(*ValueOf(confirmed.Get()).FindString("status"), "moved");
  EXPECT_FALSE(model().tree().Get(row));
  CluModelService* target = spaces()->LoadedModel(client);
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->tree().Get(row));
  EXPECT_EQ(target->tree().Today(elsewhere), std::vector<std::string>{row});

  // Shown there, the page loads in the other profile, which has no cookie of its own.
  space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowShowing(elsewhere); }));
  CluWindowState& other = *WindowShowing(elsewhere);
  ASSERT_TRUE(base::test::RunUntil([&] { return other.ActiveRowId() == row; }));
  ASSERT_TRUE(content::WaitForLoadStop(Contents(other, row)));
  // The row's URL still carries ?set=here, so the probe sets it in this profile: the history did not come along.
  EXPECT_FALSE(Contents(other, row)->GetController().CanGoBack());
}

// The editor opens in the overlay; the overflow lists every space ------------------------------------------------------

// New Space opens the editor with no space: the overlay draws it as the panel over the sidebar, and the frame reads
// the same surface to show the bare sidebar and the bottom bar without the Library button and "+".
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest, CluSpacesNewSpaceOpensEditorWithoutSpace) {
  ASSERT_TRUE(window().RunCommand("spaces.newSpace"));
  EXPECT_TRUE(shell().IsOverlayVisible());
  const base::DictValue state = window().CurrentState();
  const base::ListValue* surfaces =
      state.FindDict("windows")
          ->FindDict(window().window_id())
          ->FindListByDottedPath("overlay.surfaces");
  ASSERT_EQ(surfaces->size(), 1u);
  const base::DictValue& editor = (*surfaces)[0].GetDict();
  EXPECT_EQ(*editor.FindString("surface"), "space-editor");
  EXPECT_EQ(*editor.FindString("modality"), "modal");
  const base::Value* space_id = editor.FindByDottedPath("props.spaceId");
  ASSERT_TRUE(space_id);
  EXPECT_TRUE(space_id->is_none());
  EXPECT_EQ(*editor.FindStringByDottedPath("props.view"), "space");
  // Cancel closes it and the space list is unchanged.
  const size_t count = spaces()->list().Order().size();
  ASSERT_TRUE(window().CloseOverlayInstance(*editor.FindString("instanceId")));
  EXPECT_FALSE(shell().IsOverlayVisible());
  EXPECT_EQ(spaces()->list().Order().size(), count);
}

// The Delete Space dialog in the real overlay WebUI wears "esc" on Cancel and "return" on the red Delete, and
// Return deletes the space while focus sits on Cancel.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest, CluSpacesDeleteDialogReturnDeletes) {
  const std::string home = window().space_id();
  const std::string work = Create(window(), "Work");
  content::WebContents* overlay = shell().overlay_contents();
  ASSERT_TRUE(content::WaitForLoadStop(overlay));
  window().space_menu().RunIconItem(work, CluSpaceMenu::kDelete);
  EXPECT_EQ("Delete your “Work” Space?|Cancel:esc|Delete:return|danger|Cancel",
            content::EvalJs(overlay, R"(
    new Promise(resolve => {
      const check = () => {
        const dialog = document.querySelector('[data-surface="confirm"] [role="dialog"]');
        const buttons = dialog ? [...dialog.querySelectorAll('button')] : [];
        if (buttons.length !== 2 || !dialog.contains(document.activeElement)) {
          return setTimeout(check, 20);
        }
        const name = b => b.firstChild.textContent + ':' + (b.querySelector('kbd')?.textContent ?? '');
        resolve([dialog.querySelector('h2').textContent, name(buttons[0]), name(buttons[1]),
                 buttons[1].dataset.variant, document.activeElement.textContent.replace('esc', '')].join('|'));
      };
      check();
    }))"));
  content::SimulateKeyPress(overlay, ui::DomKey::ENTER, ui::DomCode::ENTER,
                            ui::VKEY_RETURN, false, false, false, false);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !spaces()->list().FindSpace(work); }));
  EXPECT_EQ(window().space_id(), home);
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest, CluSpacesEditorAndOverflowMenu) {
  const std::string home = window().space_id();
  const std::string two = Create(window(), "Two");
  CluSpacesHandler handler(window().GetWeakPtr());
  CallFuture opened;
  handler.OpenEditor(
      mojom::SpacesOpenEditorInput::New(home, std::nullopt),
      opened.GetCallback());
  ASSERT_TRUE(IsOk(opened.Get()));
  EXPECT_TRUE(shell().IsOverlayVisible());
  const base::DictValue editing = window().CurrentState();
  const base::ListValue* surfaces =
      editing.FindDict("windows")
          ->FindDict(window().window_id())
          ->FindListByDottedPath("overlay.surfaces");
  ASSERT_EQ(surfaces->size(), 1u);
  EXPECT_EQ(*(*surfaces)[0].GetDict().FindString("surface"), "space-editor");
  EXPECT_EQ(*(*surfaces)[0].GetDict().FindStringByDottedPath("props.spaceId"),
            home);
  // The editor closes through overlay.close, and the overlay hides.
  ASSERT_TRUE(window().CloseOverlayInstance(
      *(*surfaces)[0].GetDict().FindString("instanceId")));
  EXPECT_FALSE(shell().IsOverlayVisible());
  CallFuture unknown;
  handler.OpenEditor(mojom::SpacesOpenEditorInput::New(
                         "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa", std::nullopt),
                     unknown.GetCallback());
  EXPECT_EQ(unknown.Get()->get_error()->code, mojom::ErrorCode::kNotFound);

  const std::vector<MenuItem> overflow = window().space_menu().BuildOverflow();
  ASSERT_EQ(overflow.size(), 2u);
  EXPECT_EQ(overflow[1].label, "✓  Two");
  window().space_menu().RunOverflowItem(home);
  EXPECT_EQ(window().space_id(), home);
  std::ignore = two;
}

#if BUILDFLAG(IS_MAC)
// The sidebar's native menus wear the calling WebUI's chrome set, so on a light space they are light even
// when macOS is dark. The window wears it only while the menu runs and gets its own appearance back.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest, CluSpacesMenuWearsTheCallersChromeSet) {
  views::Widget* widget = window().shell().frame_view()->GetWidget();
  ASSERT_TRUE(widget);
  const std::string before = ScopedMenuAppearance::WindowAppearanceForTesting(widget);
  {
    const ScopedMenuAppearance light(widget, true);
    EXPECT_STREQ(ScopedMenuAppearance::WindowAppearanceForTesting(widget), "light");
  }
  EXPECT_EQ(ScopedMenuAppearance::WindowAppearanceForTesting(widget), before);
  {
    const ScopedMenuAppearance dark(widget, false);
    EXPECT_STREQ(ScopedMenuAppearance::WindowAppearanceForTesting(widget), "dark");
  }
  {
    const ScopedMenuAppearance none(widget, std::nullopt);
    EXPECT_EQ(ScopedMenuAppearance::WindowAppearanceForTesting(widget), before);
  }
  EXPECT_EQ(ScopedMenuAppearance::WindowAppearanceForTesting(widget), before);
  // The frame's `light` reaches the window state the menus read.
  window().set_menu_light(true);
  EXPECT_EQ(window().menu_light(), std::optional<bool>(true));
  window().set_menu_light(std::nullopt);
}
#endif

#if BUILDFLAG(IS_MAC)
// The window buttons must not flicker on a space change. A switch between spaces of different
// colors (each changes the accent, so Chromium's colors re-derive and the widget re-themes) never hands AppKit an
// appearance for the window or hides, shows or fades a window button; a cross-profile swap leaves the window on screen
// with its key look until it hides.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASpaceChangeLeavesTheWindowButtonsAlone) {
  const std::string one = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string dark =
      spaces()->CreateSpace("Dark", std::nullopt, "violet", ProfileId()).value();
  const std::string green =
      spaces()->CreateSpace("Green", std::nullopt, "green", ProfileId()).value();
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(widget);
  ASSERT_TRUE(WindowButtonsShownForTesting(widget));
  std::unique_ptr<WindowChromeProbe> probe = ProbeWindowChromeForTesting(widget);
  ASSERT_TRUE(probe);
  for (const std::string& space : {dark, green, one, dark, one}) {
    space_actions::SwitchWindow(&window(), SwitchTarget{.space_id = space});
    ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == space; }));
    // The accent's theme change is posted; let it and the frame's patch run.
    content::RunAllTasksUntilIdle();
  }
  // A swipe's end the same way.
  window().Swipe(CluWindowState::SwipePhase::kBegin, 0, false);
  window().Swipe(CluWindowState::SwipePhase::kEnd, 120, false);
  window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(window().space_id(), dark);
  EXPECT_EQ(probe->appearance_sets(), 0);
  EXPECT_EQ(probe->button_changes(), 0);
  EXPECT_TRUE(WindowButtonsShownForTesting(widget));
}

// All on one slow trackpad swipe (real phases, so the fingers may rest between moves) from a light space with a page
// to a dark space whose page is still loading, then a spring back. Each move is read after the frame drew it.
constexpr char kSwipeStep[] = R"(
  window.__cluStepRead = () => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(() => {
    const slider = document.querySelector('.clu-space-slider');
    const box = slider.getBoundingClientRect();
    const own = document.querySelector('.clu-sidebar .clu-space-panel:not([data-peer]):not([data-outgoing])');
    const peer = document.querySelector('.clu-sidebar .clu-space-panel[data-peer]');
    const o = own?.getBoundingClientRect();
    const p = peer?.getBoundingClientRect();
    const card = document.querySelector('.clu-card');
    resolve({
      state: slider.dataset.state || '',
      moved: o ? Math.abs(o.left - box.left) : 0,
      width: box.width,
      // Between the two spaces' panes, and from the slider's edge to the neighbour's near edge.
      gap: o && p ? Math.round(Math.max(p.left - o.right, o.left - p.right)) : -1,
      peerOut: p ? Math.round(Math.max(p.left - box.right, box.left - p.right)) : -1,
      peerChrome: peer?.dataset.chrome ?? '',
      covered: card?.dataset.covered ?? '',
      card: card ? getComputedStyle(card).backgroundColor : '',
      ink: getComputedStyle(document.querySelector('.clu-frame')).getPropertyValue('--ink').trim(),
      theme: document.documentElement.dataset.theme ?? '',
    });
  })));
  true;
)";

// A page whose response the test sends when it chooses: a space still loading when a swipe lands on it, however long
// the swipe took (a slow VM took longer than any fixed delay).
class CluSpacesHeldPageBrowserTest : public CluSpacesBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    // Before the server starts (CluSpacesBrowserTest::SetUpOnMainThread starts it).
    held_ = std::make_unique<net::test_server::ControllableHttpResponse>(embedded_test_server(), "/held");
    CluSpacesBrowserTest::SetUpOnMainThread();
  }

  std::unique_ptr<net::test_server::ControllableHttpResponse> held_;
};

IN_PROC_BROWSER_TEST_F(CluSpacesHeldPageBrowserTest,
                       CluSpacesASlowSwipeIntoADarkLoadingSpaceIsOneChange) {
  content::WebContents* frame = shell().frame_contents();
  CluThemeHandler themes(window().GetWeakPtr());
  {
    CallFuture done;
    themes.SetMode(mojom::ThemeSetModeInput::New(mojom::ThemeSetModeInputMode::kLight), done.GetCallback());
    ASSERT_TRUE(IsOk(done.Get()));
  }
  const std::string one = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string night = Create(window(), "Night");
  {
    // The color wheel's center: a near-black tint, which wears the dark set in light mode.
    std::vector<mojom::ThemeColorPtr> colors;
    colors.push_back(mojom::ThemeColor::New(0, 0));
    CallFuture done;
    themes.SetSpaceTheme(mojom::ThemeSetSpaceThemeInput::New(
                             night, mojom::SpaceTheme::New(std::move(colors), 0.5, 0.25, std::nullopt)),
                         done.GetCallback());
    ASSERT_TRUE(IsOk(done.Get()));
  }
  auto theme = [&] {
    return content::EvalJs(frame, "document.documentElement.dataset.theme ?? ''").ExtractString();
  };
  ASSERT_TRUE(window().ShowSpace(night));
  ASSERT_TRUE(base::test::RunUntil([&] { return theme() == "dark"; }));
  // Night's page answers once the swipe has landed: still loading then, painted well inside the hold's cap.
  base::expected<std::string, std::string> slow =
      window().CreateRow(embedded_test_server()->GetURL("/held"), std::nullopt, /*activate=*/true);
  ASSERT_TRUE(slow.has_value());
  content::WebContents* loading = Contents(window(), slow.value());
  ASSERT_TRUE(loading);
  ASSERT_TRUE(window().ShowSpace(one));
  ASSERT_TRUE(base::test::RunUntil([&] { return theme() == "light" && shell().page_shown(); }));
  ASSERT_TRUE(content::ExecJs(frame, kSwipeStep));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, "document.querySelector('.clu-space-slider')?.dataset.state ?? ''") == "idle";
  }));
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(widget);
  std::unique_ptr<WindowChromeProbe> probe = ProbeWindowChromeForTesting(widget);
  ASSERT_TRUE(probe);
  Shot(frame, "swipe-polish-0-before");

  const gfx::Rect sidebar = shell().layout().sidebar_rect;
  const gfx::Point over(sidebar.x() + sidebar.width() / 2, sidebar.y() + sidebar.height() / 2);
  auto rest = [](base::TimeDelta wait) {
    base::RunLoop loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(FROM_HERE, loop.QuitClosure(), wait);
    loop.Run();
  };
  struct Step {
    double fraction;
    float opacity;
    base::DictValue read;
  };
  // One move: `dx` px toward the next space (fingers left), then the frame's read once it drew.
  auto move = [&](int dx, blink::WebMouseWheelEvent::Phase phase) {
    content::SimulateMouseWheelEvent(frame, over, gfx::Vector2d(-dx, 0), phase);
    base::DictValue read = content::EvalJs(frame, "window.__cluStepRead()").ExtractDict().Clone();
    const double width = read.FindDouble("width").value_or(1);
    // The strip's pitch: the panel plus the gap (STRIP_GAP, two 8 px sidebar insets).
    const double fraction = read.FindDouble("moved").value_or(0) / (width + 16);
    return Step{fraction, shell().PageLayerOpacityForTesting(), std::move(read)};
  };
  // The touch down: four quick 8 px moves past the axis lock (12 px, so by the second even if the frame stalls; a
  // gesture still deciding its axis idles out after 120 ms, and the VM's reads take longer than that), then wait until
  // the browser reports real phases, so the slow moves after it are fingers resting, not lifts.
  auto open = [&] {
    for (int i = 0; i < 4; ++i) {
      content::SimulateMouseWheelEvent(frame, over, gfx::Vector2d(-8, 0),
                                       i == 0 ? blink::WebMouseWheelEvent::kPhaseBegan
                                              : blink::WebMouseWheelEvent::kPhaseChanged);
    }
    ASSERT_TRUE(base::test::RunUntil([&] {
      base::DictValue state = window().CurrentState();
      return state.FindDict("windows")->FindDict(window().window_id())->FindDict("wheel")->FindBool("phased") ==
             true;
    }));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return content::EvalJs(frame, "document.querySelector('.clu-space-slider')?.dataset.state ?? ''") ==
             "dragging";
    }));
  };

  // Point 1, 4 and 5: the touch down, then 36 slow moves to about 60% of the way (the commit share is 30%), 90 ms
  // apart.
  const double pitch =
      content::EvalJs(frame, "document.querySelector('.clu-space-slider').getBoundingClientRect().width")
          .ExtractDouble() +
      16;
  const int dx = std::max(3, static_cast<int>(std::lround((0.6 * pitch - 32) / 36)));
  open();
  ASSERT_FALSE(HasFatalFailure());
  std::vector<Step> steps;
  for (int i = 0; i < 36; ++i) {
    steps.push_back(move(dx, blink::WebMouseWheelEvent::kPhaseChanged));
    if (i == 4 || i == 14 || i == 30) {
      Shot(frame, base::StrCat({"swipe-polish-mid-", base::NumberToString(i)}));
    }
    rest(base::Milliseconds(90));
  }
  float last_opacity = 1.f;
  bool blended = false;
  for (size_t i = 0; i < steps.size(); ++i) {
    const Step& step = steps[i];
    SCOPED_TRACE(testing::Message() << "move " << i << " at " << step.fraction);
    EXPECT_EQ(*step.read.FindString("state"), "dragging");
    if (*step.read.FindString("state") != "dragging") {
      continue;
    }
    // 1: the page fades with the fingers, never in one jump; gone by a third of the way (a quarter of the
    // way shows only the blended color), and the page view itself never hides.
    EXPECT_TRUE(shell().page_shown());
    EXPECT_LE(step.opacity, last_opacity + 0.001f);
    last_opacity = step.opacity;
    if (step.fraction < 0.05) {
      EXPECT_GT(step.opacity, 0.6f);
    }
    if (step.fraction > 0.34) {
      EXPECT_LT(step.opacity, 0.05f);
    }
    // 2: the card under the fading page shows the blended color, never white.
    EXPECT_EQ(*step.read.FindString("covered"), "true");
    EXPECT_NE(*step.read.FindString("card"), "rgb(255, 255, 255)");
    // 4: the neighbour's pane wears its own dark set, and the still parts blend toward it; the window's own set only
    // changes once the switch lands.
    EXPECT_EQ(*step.read.FindString("peerChrome"), "dark");
    EXPECT_EQ(*step.read.FindString("theme"), "light");
    if (step.fraction > 0.1 && step.fraction < 0.6 &&
        step.read.FindString("ink")->find("color-mix") != std::string::npos) {
      blended = true;
    }
    // 5: a gap between the panes; the neighbour rests a gap past the slider's edge and comes in with the fingers,
    // never ahead of them.
    EXPECT_GE(step.read.FindInt("gap").value_or(-1), 15);
    EXPECT_GE(step.read.FindInt("peerOut").value_or(-100),
              15 - std::lround(step.read.FindDouble("moved").value_or(0)));
  }
  EXPECT_TRUE(blended);
  EXPECT_GT(steps.back().fraction, 0.55);
  EXPECT_EQ(window().space_id(), one);

  // The lift: the strip settles onto Night and the switch runs; Night's page has not painted, so it waits at 0 over
  // the card's color (point 2) until its first paint, then fades in.
  auto held = [&] {
    return *window().CurrentState().FindDict("windows")->FindDict(window().window_id())->FindBool("pageHeld");
  };
  content::SimulateMouseWheelEvent(frame, over, gfx::Vector2d(), blink::WebMouseWheelEvent::kPhaseEnded);
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == night; }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(frame, "document.querySelector('.clu-space-slider')?.dataset.state ?? ''") == "idle";
  }));
  EXPECT_FALSE(loading->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_TRUE(held());
  EXPECT_EQ(shell().page_opacity(), CluShell::kHiddenPageOpacity);
  EXPECT_EQ(theme(), "dark");
  EXPECT_EQ(content::EvalJs(frame, "document.querySelector('.clu-card').dataset.covered ?? ''"), "true");
  EXPECT_NE(content::EvalJs(frame, "getComputedStyle(document.querySelector('.clu-card')).backgroundColor"),
            "rgb(255, 255, 255)");
  Shot(frame, "swipe-polish-1-landed-loading");
  // The page answers now; the hold waits for its first paint, then fades it in.
  held_->WaitForRequest();
  held_->Send(net::HTTP_OK, "text/html", "<!doctype html><body>Night's page</body>");
  held_->Done();
  ASSERT_TRUE(base::test::RunUntil([&] { return !held(); }));
  EXPECT_TRUE(loading->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_EQ(shell().page_opacity(), 1.f);

  // A spring back from Night toward One, to about a seventh of the way, driven in the page like the older cancel tests
  // (a second synthetic touch down was flaky under the VM's load): the same page fades a little and comes back.
  rest(base::Milliseconds(500));
  ASSERT_TRUE(content::ExecJs(frame, kSidebarSwipe));
  const base::DictValue back = content::EvalJs(frame, "window.__cluSwipe(-36, 6)").ExtractDict().Clone();
  EXPECT_EQ(*back.FindString("state"), "dragging");
  const float back_opacity = shell().PageLayerOpacityForTesting();
  const base::DictValue back_read = content::EvalJs(frame, "window.__cluStepRead()").ExtractDict().Clone();
  EXPECT_LT(back_opacity, 1.f);
  EXPECT_GT(back_opacity, 0.f);
  EXPECT_EQ(*back_read.FindString("peerChrome"), "light");
  EXPECT_GE(back_read.FindInt("gap").value_or(-1), 15);
  EXPECT_EQ(content::EvalJs(frame, "window.__cluRests()"), true);
  ASSERT_TRUE(base::test::RunUntil([&] { return shell().page_opacity() == 1.f; }));
  // The layers themselves, not only the value asked for.
  EXPECT_EQ(shell().PageLayerOpacityForTesting(), 1.f);
  // The window draws its last step before the shot (the VM's screen lags the layers).
  rest(base::Milliseconds(1500));
  EXPECT_EQ(shell().PageLayerOpacityForTesting(), 1.f);
  EXPECT_TRUE(shell().page_shown());
  EXPECT_EQ(window().space_id(), night);
  EXPECT_EQ(theme(), "dark");
  Shot(frame, "swipe-polish-2-sprung-back");

  // 3: none of it handed the window an appearance or touched its buttons.
  EXPECT_EQ(probe->appearance_sets(), 0);
  EXPECT_EQ(probe->button_changes(), 0);
}
#endif

// A space left alone long enough has its pages discarded by Memory Saver, and switching back must not wait for a
// click to show the page. The space's page loads as the space lands, by a swipe, a click on the space or its key, in
// a key window or one behind another; the space's other sleeping rows stay asleep.

// An external discard, which Chromium's policy always allows (Memory Saver's own timer waits for hours).
bool Discard(content::WebContents* page) {
  auto* unit =
      page ? resource_coordinator::TabLifecycleUnitExternal::FromWebContents(page)
           : nullptr;
  return unit &&
         unit->DiscardTab(::mojom::LifecycleUnitDiscardReason::EXTERNAL);
}

bool Asleep(content::WebContents* page) {
  auto* unit =
      page ? resource_coordinator::TabLifecycleUnitExternal::FromWebContents(page)
           : nullptr;
  return unit &&
         unit->GetTabState() == ::mojom::LifecycleUnitState::DISCARDED;
}

// A swipe's begin, drag and lift as the frame sends them; the frame's own "settled" follows once the strip rests.
void SwipeBy(CluWindowState* window, double dx) {
  window->Swipe(CluWindowState::SwipePhase::kBegin, dx / 3, false);
  window->Swipe(CluWindowState::SwipePhase::kUpdate, dx, false);
  window->Swipe(CluWindowState::SwipePhase::kEnd, dx, false);
}

std::string WindowFocus(BrowserWindowInterface* browser) {
  return base::StrCat(
      {"key ", browser->GetWindow()->IsActive() ? "yes" : "no", ", active browser ",
       GlobalBrowserCollection::GetInstance()->GetActiveBrowser() == browser
           ? "this one"
           : "another or none"});
}

IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluSpacesASleepingSpaceWakesItsPageAsItLands) {
  const std::string one = window().space_id();
  const std::string page = Open(window(), "tabs/a.html");
  const std::string sleeper = Open(window(), "tabs/b.html");
  ASSERT_TRUE(window().ActivateRow(page));
  const std::string two = Create(window(), "Two");
  const std::string two_row = Open(window(), "tabs/c.html");
  ASSERT_EQ(window().space_id(), two);
  ASSERT_TRUE(Discard(Contents(window(), sleeper)));

  enum class Way { kSwipe, kClick, kKey };
  auto land = [&](Way way, const char* label) {
    SCOPED_TRACE(label);
    // The space was left alone: its page sleeps.
    if (window().space_id() != two) {
      ASSERT_TRUE(window().ShowSpace(two));
    }
    ASSERT_TRUE(
        base::test::RunUntil([&] { return window().ActiveRowId() == two_row; }));
    if (!Asleep(Contents(window(), page))) {
      ASSERT_TRUE(Discard(Contents(window(), page)));
    }
    ASSERT_TRUE(Asleep(Contents(window(), page)));
    LOG(INFO) << "focus " << label << " before: " << WindowFocus(browser());
    switch (way) {
      case Way::kSwipe:
        SwipeBy(&window(), -120);
        break;
      case Way::kClick: {
        CluSpacesHandler handler(window().GetWeakPtr());
        CallFuture switched;
        handler.Switch(mojom::SpacesSwitchInput::NewSpaceId(
                           mojom::SpacesSwitchInputSpaceId::New(one)),
                       switched.GetCallback());
        ASSERT_TRUE(IsOk(switched.Take()));
        break;
      }
      case Way::kKey: {
        content::WebContents* from = Contents(window(), two_row);
        from->Focus();
        PressKey(from, ui::DomKey::FromCharacter('1'), ui::DomCode::DIGIT1,
                 ui::VKEY_1, blink::WebInputEvent::kControlKey);
        break;
      }
    }
    ASSERT_TRUE(
        base::test::RunUntil([&] { return window().ActiveRowId() == page; }));
    LOG(INFO) << "focus " << label << " landed: " << WindowFocus(browser());
    // No input after the switch: the page loads by itself, as after a discard (document.wasDiscarded).
    content::WebContents* woke = Contents(window(), page);
    const bool loading = base::test::RunUntil([&] { return !Asleep(woke); });
    LOG(INFO) << "focus " << label << " page "
              << (loading ? "loads" : "still asleep") << ", renderer "
              << (woke->GetPrimaryMainFrame()->IsRenderFrameLive() ? "live"
                                                                   : "none");
    ASSERT_TRUE(loading);
    ASSERT_TRUE(content::WaitForLoadStop(woke));
    EXPECT_EQ(woke->GetLastCommittedURL(), Url("tabs/a.html"));
    EXPECT_EQ(content::EvalJs(woke, "document.wasDiscarded"), true);
    // Only the page the space shows wakes.
    EXPECT_TRUE(Asleep(Contents(window(), sleeper)));
    if (way == Way::kSwipe) {
      // The page waits under the space color until it painted, then fades in once the strip rests.
      window().Swipe(CluWindowState::SwipePhase::kSettled, 0, false);
    }
    ASSERT_TRUE(
        base::test::RunUntil([&] { return shell().page_opacity() == 1.f; }));
    EXPECT_TRUE(shell().page_shown());
    Shot(woke, base::StrCat({"sleep-wake-", label}));
  };
  land(Way::kSwipe, "swipe");
  land(Way::kClick, "click");
  land(Way::kKey, "key");

  // A window behind another one (a swipe reaches a window that is not key): the page still wakes, with no click.
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(browser()->GetWindow()->GetBounds().origin() +
                                gfx::Vector2d(40, 40),
                            gfx::Size(240, 160));
  auto in_front = std::make_unique<views::Widget>();
  in_front->Init(std::move(params));
  in_front->Show();
  in_front->Activate();
  std::ignore = base::test::RunUntil(
      [&] { return !browser()->GetWindow()->IsActive(); });
  land(Way::kSwipe, "swipe-behind");
  in_front.reset();
}

IN_PROC_BROWSER_TEST_F(
    CluSpacesBrowserTest,
    CluSpacesASleepingSpaceInAnotherProfileWakesItsPageAsItsWindowShows) {
  const std::string home = window().space_id();
  const std::string page = Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  const std::string elsewhere =
      spaces()->CreateSpace("Elsewhere", std::nullopt, "violet", client).value();
  ASSERT_EQ(Order(), std::vector<std::string>({home, elsewhere}));
  CluWindowState* other = nullptr;
  std::string other_row;

  enum class Way { kSwipe, kClick, kKey };
  auto land = [&](Way way, const char* label) {
    SCOPED_TRACE(label);
    // The home window hides behind the other profile's, and its page sleeps there.
    space_actions::SwitchWindowToSpace(&window(), elsewhere, false);
    ASSERT_TRUE(base::test::RunUntil([&] {
      other = WindowShowing(elsewhere);
      return window().hidden_by_switch() && other && !other->FadeRunning();
    }));
    if (other_row.empty()) {
      other_row = Open(*other, "tabs/b.html");
    }
    ASSERT_TRUE(Discard(Contents(window(), page)));
    ASSERT_TRUE(Asleep(Contents(window(), page)));
    LOG(INFO) << "focus cross " << label << " before: "
              << WindowFocus(other->browser());
    switch (way) {
      case Way::kSwipe:
        SwipeBy(other, -120);
        break;
      case Way::kClick: {
        CluSpacesHandler handler(other->GetWeakPtr());
        CallFuture switched;
        handler.Switch(mojom::SpacesSwitchInput::NewSpaceId(
                           mojom::SpacesSwitchInputSpaceId::New(home)),
                       switched.GetCallback());
        ASSERT_TRUE(IsOk(switched.Take()));
        break;
      }
      case Way::kKey: {
        content::WebContents* from = Contents(*other, other_row);
        from->Focus();
        PressKey(from, ui::DomKey::FromCharacter('1'), ui::DomCode::DIGIT1,
                 ui::VKEY_1, blink::WebInputEvent::kControlKey);
        break;
      }
    }
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !window().hidden_by_switch() && other->hidden_by_switch() &&
             !window().FadeRunning();
    }));
    LOG(INFO) << "focus cross " << label
              << " landed: " << WindowFocus(browser());
    content::WebContents* woke = Contents(window(), page);
    const bool loading = base::test::RunUntil([&] { return !Asleep(woke); });
    LOG(INFO) << "focus cross " << label << " page "
              << (loading ? "loads" : "still asleep");
    ASSERT_TRUE(loading);
    ASSERT_TRUE(content::WaitForLoadStop(woke));
    EXPECT_EQ(woke->GetLastCommittedURL(), Url("tabs/a.html"));
    EXPECT_EQ(content::EvalJs(woke, "document.wasDiscarded"), true);
    EXPECT_EQ(window().space_id(), home);
    ASSERT_TRUE(
        base::test::RunUntil([&] { return shell().page_opacity() == 1.f; }));
    Shot(woke, base::StrCat({"sleep-wake-cross-", label}));
  };
  land(Way::kSwipe, "swipe");
  land(Way::kClick, "click");
  land(Way::kKey, "key");
}

// Open Link in Space sits right under Open Link in New Tab, lists every other space in
// switcher order, and a pick opens the link as a new Today tab there and lands on it.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluLinkMenuOpensTheLinkInTheChosenSpace) {
  const std::string home = window().space_id();
  const std::string two = Create(window(), "Two");
  Create(window(), "R&D");
  ASSERT_TRUE(window().ShowSpace(home));
  const std::string source = Open(window(), "tabs/a.html");

  const GURL link = Url("tabs/b.html");
  std::unique_ptr<TestRenderViewContextMenu> menu = LinkMenu(window(), link);
  const auto new_tab =
      menu->GetMenuModelAndItemIndex(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB);
  const auto in_space = menu->GetMenuModelAndItemIndex(kOpenLinkInSpaceCommandId);
  ASSERT_TRUE(new_tab.has_value());
  ASSERT_TRUE(in_space.has_value());
  EXPECT_EQ(in_space->first, new_tab->first);
  EXPECT_EQ(in_space->second, new_tab->second + 1);
  EXPECT_EQ(in_space->first->GetLabelAt(in_space->second),
            u"Open Link in Space");
  EXPECT_TRUE(menu->IsItemEnabled(kOpenLinkInSpaceCommandId));

  ui::MenuModel* rows = LinkSpaceRows(*menu);
  ASSERT_TRUE(rows);
  ASSERT_EQ(rows->GetItemCount(), 2u);
  EXPECT_EQ(rows->GetLabelAt(0), u"Two");
  EXPECT_EQ(rows->GetLabelAt(1), u"R&&D");
#if BUILDFLAG(IS_MAC)
  EXPECT_FALSE(rows->GetIconAt(0).IsEmpty());
#endif

  rows->ActivatedAt(0, 0);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().space_id() == two && window().ActiveTab() &&
           window().ActiveTab()->GetContents()->GetVisibleURL() == link;
  }));
  const TabNode* row = model().tree().Get(window().ActiveRowId());
  ASSERT_TRUE(row);
  EXPECT_EQ(row->space_id, two);
  EXPECT_EQ(row->section, Section::kToday);
  // The page the link was on stays in its space.
  EXPECT_TRUE(model().tree().Get(source));
  EXPECT_EQ(model().tree().Get(source)->space_id, home);
}

// A space of another profile opens the link in that profile's window of the group, which takes
// over as any switch to that space does.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluLinkMenuOpensAnotherProfilesSpaceInItsWindow) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  ASSERT_FALSE(client.empty());
  const std::string c = Create(window(), "Client Space", client);
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowShowing(c); }));
  CluWindowState& other = *WindowShowing(c);
  ASSERT_NE(other.profile(), browser()->GetProfile());
  space_actions::SwitchWindowToSpace(&other, home, /*close_source=*/false);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return WindowShowing(home) == &window(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveTab(); }));
  const size_t windows = space_actions::AllWindows().size();

  const GURL link = Url("tabs/b.html");
  std::unique_ptr<TestRenderViewContextMenu> menu = LinkMenu(window(), link);
  ui::MenuModel* rows = LinkSpaceRows(*menu);
  ASSERT_TRUE(rows);
  ASSERT_EQ(rows->GetItemCount(), 1u);
  EXPECT_EQ(rows->GetLabelAt(0), u"Client Space");

  rows->ActivatedAt(0, 0);
  ASSERT_TRUE(base::test::RunUntil([&] {
    CluWindowState* w = WindowShowing(c);
    return w && w->ActiveTab() &&
           w->ActiveTab()->GetContents()->GetVisibleURL() == link;
  }));
  EXPECT_EQ(WindowShowing(c), &other);
  EXPECT_EQ(space_actions::AllWindows().size(), windows);
  const TabNode* row = other.model()->tree().Get(other.ActiveRowId());
  ASSERT_TRUE(row);
  EXPECT_EQ(row->space_id, c);
  EXPECT_TRUE(base::test::RunUntil([&] { return window().hidden_by_switch(); }));
}

// From a Mini window, a space of another profile whose group window a switch hid opens the link in that
// hidden window, brought back as the switcher brings it, not in a second window of that profile.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluLinkMenuFromAMiniWindowReusesTheHiddenProfileWindow) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const std::string client = NewProfile("Client");
  ASSERT_FALSE(client.empty());
  const std::string c = Create(window(), "Client Space", client);
  ASSERT_TRUE(base::test::RunUntil([&] { return WindowShowing(c); }));
  CluWindowState& other = *WindowShowing(c);
  ASSERT_NE(other.profile(), browser()->GetProfile());
  space_actions::SwitchWindowToSpace(&other, home, /*close_source=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return WindowShowing(home) == &window() && other.hidden_by_switch(); }));

  mini_windows::SetShowInactiveForTesting(true);
  ASSERT_TRUE(mini_windows::Open(browser()->GetProfile(), Url("tabs/a.html"),
                                 /*command_bar=*/false));
  ASSERT_TRUE(
      base::test::RunUntil([] { return mini_windows::All().size() == 1u; }));
  CluWindowState& mini = *mini_windows::All()[0];
  ASSERT_TRUE(base::test::RunUntil([&] {
    return mini.ActiveTab() &&
           !mini.ActiveTab()->GetContents()->GetLastCommittedURL().is_empty();
  }));
  const size_t windows = space_actions::AllWindows().size();

  const GURL link = Url("tabs/b.html");
  std::unique_ptr<TestRenderViewContextMenu> menu = LinkMenu(mini, link);
  ui::MenuModel* rows = LinkSpaceRows(*menu);
  ASSERT_TRUE(rows);
  std::optional<size_t> client_row;
  for (size_t i = 0; i < rows->GetItemCount(); ++i) {
    if (rows->GetLabelAt(i) == u"Client Space") {
      client_row = i;
    }
  }
  ASSERT_TRUE(client_row);
  rows->ActivatedAt(*client_row, 0);
  ASSERT_TRUE(base::test::RunUntil([&] {
    CluWindowState* w = WindowShowing(c);
    return w && !w->hidden_by_switch() && w->ActiveTab() &&
           w->ActiveTab()->GetContents()->GetVisibleURL() == link;
  }));
  EXPECT_EQ(WindowShowing(c), &other);
  EXPECT_EQ(space_actions::AllWindows().size(), windows);
  mini_windows::SetShowInactiveForTesting(false);
}

// The link menu's Rio items: Peek and Mini window under Open Link in New Tab, Chromium's own split item beside them, and
// each opens the link where it says; the page menu adds a split and a Mini window of the page.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluPageMenuOpensLinksInPeekSplitAndMiniWindow) {
  const std::string source = Open(window(), "tabs/a.html");
  const GURL link = Url("tabs/b.html");
  std::unique_ptr<TestRenderViewContextMenu> menu = LinkMenu(window(), link);
  EXPECT_TRUE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW));
  ASSERT_TRUE(menu->IsItemPresent(kOpenLinkInPeekCommandId));
  ASSERT_TRUE(menu->IsItemPresent(kOpenLinkInMiniWindowCommandId));
  EXPECT_TRUE(menu->IsItemEnabled(kOpenLinkInPeekCommandId));
  EXPECT_TRUE(menu->IsItemPresent(kCopyLinkAsMarkdownCommandId));
  // A link's menu has no page items.
  EXPECT_FALSE(menu->IsItemPresent(kAddSplitViewCommandId));

  menu->ExecuteCommand(kOpenLinkInPeekCommandId, 0);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window().multitask().has_peek() &&
           window().multitask().peek().page() &&
           window().multitask().peek().page()->GetVisibleURL() == link;
  }));
  EXPECT_EQ(window().ActiveRowId(), source);
  window().multitask().peek().CloseNow();

  mini_windows::SetShowInactiveForTesting(true);
  LinkMenu(window(), link)->ExecuteCommand(kOpenLinkInMiniWindowCommandId, 0);
  ASSERT_TRUE(
      base::test::RunUntil([] { return mini_windows::All().size() == 1u; }));
  CluWindowState& mini = *mini_windows::All()[0];
  ASSERT_TRUE(base::test::RunUntil([&] {
    return mini.ActiveTab() &&
           mini.ActiveTab()->GetContents()->GetVisibleURL() == link;
  }));
  // A Mini window has no Peek; its links open in another Mini window.
  std::unique_ptr<TestRenderViewContextMenu> in_mini = LinkMenu(mini, link);
  EXPECT_FALSE(in_mini->IsItemPresent(kOpenLinkInPeekCommandId));
  EXPECT_TRUE(in_mini->IsItemPresent(kOpenLinkInMiniWindowCommandId));
  mini_windows::SetShowInactiveForTesting(false);

  LinkMenu(window(), link)
      ->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKSPLITVIEW, 0);
  EXPECT_TRUE(base::test::RunUntil([&] {
    const SplitRow* split = model().SplitOf(source);
    return split && split->tab_ids.size() == 2u;
  }));

  for (const char* junk : {"javascript:alert(1)", "chrome://settings/",
                           "file:///etc/hosts", "data:text/html,hi"}) {
    std::unique_ptr<TestRenderViewContextMenu> none =
        LinkMenu(window(), GURL(junk));
    EXPECT_FALSE(none->IsItemPresent(kOpenLinkInPeekCommandId)) << junk;
    EXPECT_FALSE(none->IsItemPresent(kOpenLinkInMiniWindowCommandId)) << junk;
    EXPECT_FALSE(none->IsItemPresent(kCopyLinkAsMarkdownCommandId)) << junk;
  }

  content::ContextMenuParams params;
  content::WebContents* page = window().ActiveTab()->GetContents();
  // The new pane is the active tab; its menu has page items once its page is there.
  ASSERT_TRUE(content::WaitForLoadStop(page));
  params.page_url = params.frame_url = page->GetLastCommittedURL();
  TestRenderViewContextMenu page_menu(*page->GetPrimaryMainFrame(), params);
  page_menu.Init();
  EXPECT_TRUE(page_menu.IsItemPresent(kAddSplitViewCommandId));
  EXPECT_TRUE(page_menu.IsItemPresent(kOpenPageInMiniWindowCommandId));
  EXPECT_FALSE(page_menu.IsItemPresent(kOpenLinkInPeekCommandId));
}

// No item without another space, for a link that is not a web page, or in a private window.
IN_PROC_BROWSER_TEST_F(CluSpacesBrowserTest,
                       CluLinkMenuLeavesOutWhatCannotOpenInASpace) {
  const std::string home = window().space_id();
  Open(window(), "tabs/a.html");
  const GURL link = Url("tabs/b.html");
  EXPECT_EQ(LinkSpaceRows(*LinkMenu(window(), link)), nullptr);

  Create(window(), "Two");
  ASSERT_TRUE(window().ShowSpace(home));
  ASSERT_TRUE(base::test::RunUntil([&] { return window().ActiveTab(); }));
  EXPECT_NE(LinkSpaceRows(*LinkMenu(window(), link)), nullptr);
  for (const char* junk : {"javascript:alert(1)", "chrome://settings/",
                           "file:///etc/hosts", "data:text/html,hi"}) {
    EXPECT_EQ(LinkSpaceRows(*LinkMenu(window(), GURL(junk))), nullptr) << junk;
  }

  BrowserWindowInterface* private_window =
      CreateIncognitoBrowser(browser()->GetProfile());
  CluWindowState& incognito = *CluWindowState::GetOrCreate(private_window);
  ASSERT_TRUE(base::test::RunUntil([&] { return incognito.ActiveTab(); }));
  EXPECT_EQ(LinkSpaceRows(*LinkMenu(incognito, link)), nullptr);
}

}  // namespace
}  // namespace clu
