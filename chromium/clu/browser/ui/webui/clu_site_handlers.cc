// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_site_handlers.h"

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/strings/string_util.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/certificate_viewer.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/extensions/webstore_install_with_prompt.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/extensions/extension_enable_flow.h"
#include "chrome/browser/ui/extensions/extension_enable_flow_delegate.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "clu/browser/importer/clu_import_service.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/site/clu_filter_lists.h"
#include "clu/browser/site/clu_page_watch_rules.h"
#include "clu/browser/site/clu_site_extension.h"
#include "clu/browser/site/clu_site_key.h"
#include "clu/browser/site/clu_site_page.h"
#include "clu/browser/site/clu_site_profile.h"
#include "clu/browser/site/clu_site_service.h"
#include "clu/browser/site/clu_tweak_rules.h"
#include "clu/browser/ui/webui/bridge/call_result.h"
#include "clu/browser/ui/webui/clu_extension_actions.h"
#include "clu/browser/ui/webui/clu_framed_capture.h"
#include "clu/browser/ui/webui/clu_page_watch.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/clu_site_state.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "content/public/browser/devtools_manager_delegate.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/management_policy.h"
#include "extensions/browser/ui_util.h"
#include "extensions/browser/webstore_install_result.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handlers/options_page_info.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/cert/x509_certificate.h"
#include "ui/base/base_window.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"

namespace clu {

namespace {

// DevTools's Network panel, by its frontend id.
constexpr char kNetworkPanel[] = "network";

// An options page opens in a window of its own, never a tab.
constexpr int kOptionsWidth = 680;
constexpr int kOptionsHeight = 560;

mojom::CallResultPtr WindowGone() {
  return ErrorResult(mojom::ErrorCode::kRejected, "the window is closing");
}

mojom::CallResultPtr TabNotFound() {
  return ErrorResult(mojom::ErrorCode::kNotFound, "no such tab here");
}

mojom::CallResultPtr ExtensionNotFound() {
  return ErrorResult(mojom::ErrorCode::kNotFound, "no such extension");
}

mojom::CallResultPtr NotReady() {
  return RejectedResult("not-ready");
}

mojom::CallResultPtr PrivateWindow() {
  return RejectedResult("private-window");
}

mojom::CallResultPtr NoSite() {
  return RejectedResult("no-site");
}

gfx::Rect RectOf(const mojom::Rect& rect) {
  return gfx::ToEnclosingRect(
      gfx::RectF(static_cast<float>(rect.x), static_cast<float>(rect.y),
                 static_cast<float>(std::max(0.0, rect.width)),
                 static_cast<float>(std::max(0.0, rect.height))));
}

// The controls of a payload, repaired like a stored row (the guard checked the ranges, not the font list).
TweakControls ControlsOf(const mojom::TweakControls& c) {
  return ClampControls(base::Value(
      base::DictValue()
          .Set("hue", c.hue)
          .Set("invert", c.invert)
          .Set("contrast", c.contrast)
          .Set("brightness", c.brightness)
          .Set("saturation", c.saturation)
          .Set("fontFamily", c.font_family ? base::Value(*c.font_family)
                                           : base::Value())
          .Set("fontScale", c.font_scale)));
}

bool HasJs(const std::string& js) {
  return !base::TrimWhitespaceASCII(js, base::TRIM_ALL).empty();
}

// The site of row `tab_id` with the window's site data, or the answer that says why there is none.
struct SiteTarget {
  raw_ptr<CluWindowSite> window_site = nullptr;
  raw_ptr<CluSiteService> service = nullptr;
  std::string site;
};

base::expected<SiteTarget, mojom::CallResultPtr> Target(
    CluWindowState& window,
    const std::string& tab_id,
    bool write) {
  CluWindowSite& w = window.site();
  if (!w.HasRow(tab_id)) {
    return base::unexpected(TabNotFound());
  }
  if (write && !w.can_write()) {
    return base::unexpected(PrivateWindow());
  }
  CluSiteService* service = w.service();
  if (!service || !service->loaded()) {
    return base::unexpected(NotReady());
  }
  std::optional<std::string> site = w.SiteOf(tab_id);
  if (!site) {
    return base::unexpected(NoSite());
  }
  return SiteTarget{.window_site = &w, .service = service, .site = *site};
}

// An extension chrome://extensions would list for the window's profile, enabled or not.
const extensions::Extension* InstalledExtension(Profile* profile,
                                                const std::string& id) {
  if (id == kCluExtensionId) {
    return nullptr;
  }
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->GetInstalledExtension(id);
  return extension &&
                 extensions::ui_util::ShouldDisplayInExtensionSettings(*extension)
             ? extension
             : nullptr;
}

}  // namespace

// blocking.* ---------------------------------------------------------------------------------------------------------

CluBlockingHandler::CluBlockingHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluBlockingHandler::~CluBlockingHandler() = default;

void CluBlockingHandler::SetSiteEnabled(
    mojom::BlockingSetSiteEnabledInputPtr input,
    SetSiteEnabledCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/true);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  // The site's open pages reload once the exception is in place (CluBlocker).
  target->service->SetBlockingEnabled(target->site, input->enabled);
  std::move(callback).Run(NullResult());
}

void CluBlockingHandler::ListStatus(ListStatusCallback callback) {
  base::ListValue rows;
  for (const CluFilterLists::Status& list : CluFilterLists::Get()->List()) {
    rows.Append(
        base::DictValue()
            .Set("url", list.url)
            .Set("state", list.loading  ? "loading"
                          : list.failed ? "failed"
                                        : "ok")
            .Set("filters", list.filters)
            .Set("updatedAt",
                 list.updated.is_null()
                     ? base::Value()
                     : base::Value(static_cast<double>(
                           list.updated.InMillisecondsSinceUnixEpoch()))));
  }
  std::move(callback).Run(ValueResult(base::Value(std::move(rows))));
}

void CluBlockingHandler::UpdateLists(UpdateListsCallback callback) {
  CluFilterLists::Get()->Refresh();
  std::move(callback).Run(NullResult());
}

// siteControls.* -----------------------------------------------------------------------------------------------------

CluSiteControlsHandler::CluSiteControlsHandler(
    base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluSiteControlsHandler::~CluSiteControlsHandler() = default;

void CluSiteControlsHandler::Open(mojom::SiteControlsOpenInputPtr input,
                                  OpenCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->site().OpenSiteControls(RectOf(*input->anchor));
  std::move(callback).Run(NullResult());
}

void CluSiteControlsHandler::Share(mojom::SiteControlsShareInputPtr input,
                                   ShareCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->ShareUrl(input->anchor ? std::optional<gfx::Rect>(
                                        RectOf(*input->anchor))
                                  : std::nullopt);
  std::move(callback).Run(NullResult());
}

void CluSiteControlsHandler::Screenshot(ScreenshotCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // A page with nothing to capture says so in a toast.
  std::ignore = window_->TakeScreenshot();
  std::move(callback).Run(NullResult());
}

void CluSiteControlsHandler::SetDevMode(
    mojom::SiteControlsSetDevModeInputPtr input,
    SetDevModeCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // Not Target(): the choice is in Local State, or in memory for a private window, so it needs neither the profile's site
  // rows nor a regular window.
  CluWindowSite& site = window_->site();
  if (!site.HasRow(input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  const std::optional<std::string> key = site.SiteOf(input->tab_id);
  if (!key) {
    std::move(callback).Run(NoSite());
    return;
  }
  // Every window republishes, and the strip follows its front page.
  site.SetDevModeHere(*key, input->on);
  std::move(callback).Run(NullResult());
}

void CluSiteControlsHandler::SetIgnoreCache(
    mojom::SiteControlsSetIgnoreCacheInputPtr input,
    SetIgnoreCacheCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluWindowSite& site = window_->site();
  if (!site.HasRow(input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  const std::optional<std::string> key = site.SiteOf(input->tab_id);
  if (!key) {
    std::move(callback).Run(NoSite());
    return;
  }
  site.SetReloadsWithoutCacheHere(*key, input->on);
  std::move(callback).Run(NullResult());
}

void CluSiteControlsHandler::OpenPopups(
    mojom::SiteControlsOpenPopupsInputPtr input,
    OpenPopupsCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::move(callback).Run(
      window_->site().OpenBlockedPopups(input->tab_id, RectOf(*input->anchor))
          ? NullResult()
          : TabNotFound());
}

void CluSiteControlsHandler::ShowPopups(
    mojom::SiteControlsShowPopupsInputPtr input,
    ShowPopupsCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const bool shown =
      window_->site().ShowBlockedPopups(input->tab_id, input->popup_id);
  std::move(callback).Run(
      shown ? NullResult()
            : ErrorResult(mojom::ErrorCode::kNotFound, "no such pop-up"));
}

void CluSiteControlsHandler::AllowPopups(
    mojom::SiteControlsAllowPopupsInputPtr input,
    AllowPopupsCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const base::expected<void, std::string> allowed =
      window_->site().AllowPopups(input->tab_id);
  std::move(callback).Run(allowed.has_value()
                              ? NullResult()
                              : RejectedResult(allowed.error()));
}

void CluSiteControlsHandler::ShowCertificate(
    mojom::SiteControlsShowCertificateInputPtr input,
    ShowCertificateCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  tabs::TabInterface* tab = window_->FindTab(input->tab_id);
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  if (!contents) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  // The certificate of the page on screen, never one still loading.
  content::NavigationEntry* entry =
      contents->GetController().GetLastCommittedEntry();
  net::X509Certificate* certificate =
      entry ? entry->GetSSL().certificate.get() : nullptr;
  if (!certificate) {
    std::move(callback).Run(RejectedResult("no-certificate"));
    return;
  }
  ShowCertificateViewer(contents, contents->GetTopLevelNativeWindow(),
                        certificate, CertificateViewerEntrypoint::kPageInfo);
  std::move(callback).Run(NullResult());
}

void CluSiteControlsHandler::DevTool(mojom::SiteControlsDevToolInputPtr input,
                                     DevToolCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // Capture window: the visible page at once, copied with Chromium's Screenshot bubble (a toast when there is none).
  if (input->tool == mojom::SiteControlsDevToolInputTool::kCapture) {
    std::ignore = window_->TakeScreenshot(/*whole_page=*/true);
    std::move(callback).Run(NullResult());
    return;
  }
  BrowserWindowInterface* browser = window_->browser();
  // The globe opens DevTools on its Network panel, or switches an open DevTools to it.
  // Chromium has no command for that panel: a closed DevTools opens with it as the first panel, an open one is told
  // through its frontend's showPanel, and both come to the front. IDC_DEV_TOOLS's state holds the policy check.
  if (input->tool == mojom::SiteControlsDevToolInputTool::kNetwork) {
    content::WebContents* page =
        browser ? browser->GetTabStripModel()->GetActiveWebContents() : nullptr;
    if (!page || !chrome::IsCommandEnabled(browser, IDC_DEV_TOOLS)) {
      std::move(callback).Run(RejectedResult("unavailable"));
      return;
    }
    if (DevToolsWindow* open =
            DevToolsWindow::GetInstanceForInspectedWebContents(page)) {
      // Only a frontend that has loaded takes the call: one still loading (just opened from the
      // menu or a shortcut) switches once it has, a loaded one now (SetLoadCompletedCallback() runs it at once).
      if (content::WebContents* front = open->GetDevToolsWebContents()) {
        open->SetLoadCompletedCallback(base::BindOnce(
            [](base::WeakPtr<content::WebContents> front) {
              content::RenderFrameHost* frame =
                  front ? front->GetPrimaryMainFrame() : nullptr;
              if (!frame || !frame->IsRenderFrameLive() ||
                  !frame->GetLastCommittedURL().SchemeIs(
                      content::kChromeDevToolsScheme)) {
                return;
              }
              base::ListValue args;
              args.Append(kNetworkPanel);
              frame->ExecuteJavaScriptMethod(u"DevToolsAPI", u"showPanel",
                                             std::move(args),
                                             base::NullCallback());
            },
            front->GetWeakPtr()));
      }
    }
    DevToolsWindow::OpenDevToolsWindow(
        page, /*profile=*/nullptr, DevToolsOpenedByAction::kUnknown,
        content::DevToolsManagerDelegate::DevToolsOptions(kNetworkPanel));
    std::move(callback).Run(NullResult());
    return;
  }
  // Chromium's own commands on the window's active page: DevTools docks or undocks as the user last left it.
  const int command =
      input->tool == mojom::SiteControlsDevToolInputTool::kConsole
          ? IDC_DEV_TOOLS_CONSOLE
          : IDC_DEV_TOOLS_INSPECT;
  if (!browser || !chrome::IsCommandEnabled(browser, command)) {
    std::move(callback).Run(RejectedResult("unavailable"));
    return;
  }
  chrome::ExecuteCommand(browser, command);
  std::move(callback).Run(NullResult());
}

void CluSiteControlsHandler::CaptureText(CaptureTextCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // A page with nothing to read says so in a toast.
  std::ignore = window_->CaptureText();
  std::move(callback).Run(NullResult());
}

// extensions.* -------------------------------------------------------------------------------------------------------

// Chromium's enable flow for one extension, answering the call when it finishes or is aborted (prompt declined, a
// disable reason the user can't clear, policy).
class CluExtensionsHandler::EnableRequest : public ExtensionEnableFlowDelegate {
 public:
  EnableRequest(Profile* profile,
                const std::string& id,
                base::OnceCallback<void(bool)> done)
      : flow_(profile, id, this), done_(std::move(done)) {}

  void Start(content::WebContents* parent) {
    if (parent) {
      flow_.StartForWebContents(parent);
    } else {
      flow_.Start();
    }
  }

  // ExtensionEnableFlowDelegate (each may delete this):
  void ExtensionEnableFlowFinished() override { std::move(done_).Run(true); }
  void ExtensionEnableFlowAborted(bool user_initiated) override {
    std::move(done_).Run(false);
  }

 private:
  ExtensionEnableFlow flow_;
  base::OnceCallback<void(bool)> done_;
};

CluExtensionsHandler::CluExtensionsHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluExtensionsHandler::~CluExtensionsHandler() = default;

void CluExtensionsHandler::List(mojom::ExtensionsListInputPtr input,
                                ListCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (input->profile_id != window_->site().profile_id()) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "not this window's profile"));
    return;
  }
  std::move(callback).Run(ValueResult(
      base::Value(ExtensionsValue(BuildExtensionInfos(window_->profile())))));
}

void CluExtensionsHandler::Remove(mojom::ExtensionsRemoveInputPtr input,
                                  RemoveCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (input->profile_id != window_->site().profile_id() ||
      !InstalledExtension(window_->profile(), input->id)) {
    std::move(callback).Run(ExtensionNotFound());
    return;
  }
  std::u16string error;
  if (!extensions::ExtensionRegistrar::Get(window_->profile())
           ->UninstallExtension(input->id,
                                extensions::UNINSTALL_REASON_USER_INITIATED,
                                &error)) {
    std::move(callback).Run(RejectedResult("policy"));
    return;
  }
  std::move(callback).Run(NullResult());
}

void CluExtensionsHandler::OpenOptions(
    mojom::ExtensionsOpenOptionsInputPtr input,
    OpenOptionsCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const extensions::Extension* extension =
      input->profile_id == window_->site().profile_id()
          ? extensions::ExtensionRegistry::Get(window_->profile())
                ->enabled_extensions()
                .GetByID(input->id)
          : nullptr;
  if (!extension || input->id == kCluExtensionId) {
    std::move(callback).Run(ExtensionNotFound());
    return;
  }
  if (!extensions::OptionsPageInfo::HasOptionsPage(extension)) {
    std::move(callback).Run(RejectedResult("no-options"));
    return;
  }
  NavigateParams params(window_->browser(),
                        extensions::OptionsPageInfo::GetOptionsPage(extension),
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = WindowOpenDisposition::kNewPopup;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.window_features.bounds =
      gfx::Rect(0, 0, kOptionsWidth, kOptionsHeight);
  params.window_features.has_width = true;
  params.window_features.has_height = true;
  Navigate(&params);
  std::move(callback).Run(NullResult());
}

void CluExtensionsHandler::SetEnabled(mojom::ExtensionsSetEnabledInputPtr input,
                                      SetEnabledCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  Profile* profile = window_->profile();
  const extensions::Extension* extension =
      input->profile_id == window_->site().profile_id()
          ? InstalledExtension(profile, input->id)
          : nullptr;
  if (!extension) {
    std::move(callback).Run(ExtensionNotFound());
    return;
  }
  extensions::ManagementPolicy* policy =
      extensions::ExtensionSystem::Get(profile)->management_policy();
  if (policy && !policy->UserMayModifySettings(extension, nullptr)) {
    std::move(callback).Run(RejectedResult("policy"));
    return;
  }
  extensions::ExtensionRegistrar* registrar =
      extensions::ExtensionRegistrar::Get(profile);
  const bool enabled = extensions::ExtensionRegistry::Get(profile)
                           ->enabled_extensions()
                           .Contains(input->id);
  if (input->enabled && !enabled) {
    if (enabling_.contains(input->id)) {
      std::move(callback).Run(RejectedResult("busy"));
      return;
    }
    // The flow handles disabled and terminated extensions; a blocklisted one stays off.
    const extensions::ExtensionRegistry* registry =
        extensions::ExtensionRegistry::Get(profile);
    if (!registry->disabled_extensions().Contains(input->id) &&
        !registry->terminated_extensions().Contains(input->id)) {
      std::move(callback).Run(RejectedResult("not-enabled"));
      return;
    }
    const std::string id = input->id;
    auto request = std::make_unique<EnableRequest>(
        profile, id,
        base::BindOnce(
            [](base::WeakPtr<CluExtensionsHandler> handler, std::string id,
               SetEnabledCallback callback, bool done) {
              std::move(callback).Run(done ? NullResult()
                                           : RejectedResult("not-enabled"));
              if (handler) {
                handler->EnableDone(id);
              }
            },
            weak_factory_.GetWeakPtr(), id, std::move(callback)));
    EnableRequest* raw = request.get();
    enabling_[id] = std::move(request);
    raw->Start(
        window_->browser()->tab_strip_model()->GetActiveWebContents());
    return;
  }
  if (!input->enabled && enabled) {
    registrar->DisableExtension(
        input->id, {extensions::disable_reason::DISABLE_USER_ACTION});
  }
  std::move(callback).Run(NullResult());
}

void CluExtensionsHandler::EnableDone(const std::string& id) {
  // The flow may still be on the stack: free it once it has returned.
  auto it = enabling_.find(id);
  if (it != enabling_.end()) {
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(it->second));
    enabling_.erase(it);
  }
}

void CluExtensionsHandler::RunAction(mojom::ExtensionsRunActionInputPtr input,
                                     RunActionCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::move(callback).Run(
      window_->site().RunAction(input->id, RectOf(*input->anchor))
          ? NullResult()
          : ExtensionNotFound());
}

void CluExtensionsHandler::OpenActionMenu(
    mojom::ExtensionsOpenActionMenuInputPtr input,
    OpenActionMenuCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (!IsListedExtension(window_->profile(), input->id)) {
    std::move(callback).Run(ExtensionNotFound());
    return;
  }
  // Answered before the menu, which runs until the pick (and Remove or Close Window may end this handler).
  std::move(callback).Run(NullResult());
  window_->site().OpenActionMenu(input->id, RectOf(*input->anchor),
                                 input->light);
}

void CluExtensionsHandler::SetPinned(mojom::ExtensionsSetPinnedInputPtr input,
                                     SetPinnedCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // Pins belong to the profile; a private window changes none (Chromium's own toolbar refuses it too).
  if (window_->profile()->IsOffTheRecord()) {
    std::move(callback).Run(PrivateWindow());
    return;
  }
  if (!IsListedExtension(window_->profile(), input->id)) {
    std::move(callback).Run(ExtensionNotFound());
    return;
  }
  // No change (or a pin policy holds) is no error: the row already shows what it should.
  SetExtensionPinned(window_->profile(), input->id, input->pinned);
  std::move(callback).Run(NullResult());
}

void CluExtensionsHandler::OpenMenu(mojom::ExtensionsOpenMenuInputPtr input,
                                    OpenMenuCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->site().OpenExtensionsMenu(RectOf(*input->anchor));
  std::move(callback).Run(NullResult());
}

namespace {

// The import summary's Reinstall into `profile`: an extension already on answers at once, else Chromium's Web Store
// prompt shows over a window of that profile on screen, or the calling window (onboarding's, the settings one's).
void InstallImported(base::WeakPtr<CluWindowState> window,
                     const std::string& id,
                     CluExtensionsHandler::InstallFromStoreCallback callback,
                     Profile* profile) {
  if (!window) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // The import's profile is gone (a later Replace took it): the calling window's regular profile.
  if (!profile) {
    profile = window->profile()->GetOriginalProfile();
  }
  // Already on: the row turns to Installed without a prompt. A disabled or terminated one goes through the prompt,
  // which turns it back on (Chromium's install_chrome_app does the same).
  if (extensions::ExtensionRegistry::Get(profile)->GetExtensionById(
          id, extensions::ExtensionRegistry::ENABLED)) {
    std::move(callback).Run(NullResult());
    return;
  }
  CluWindowState* parent = window.get();
  for (CluWindowState* w : space_actions::AllWindows()) {
    if (w->profile() == profile && !w->hidden_by_switch() &&
        !w->browser()->IsDeleteScheduled()) {
      parent = w;
      break;
    }
  }
  // Bring the prompt's window in front of the settings window or onboarding's caller first.
  parent->browser()->GetWindow()->Activate();
  // The installer keeps itself alive from BeginInstall until it calls back.
  scoped_refptr<extensions::WebstoreInstallWithPrompt> installer =
      base::MakeRefCounted<extensions::WebstoreInstallWithPrompt>(
          id, profile, parent->browser()->GetWindow()->GetNativeWindow(),
          base::BindOnce(
              [](CluExtensionsHandler::InstallFromStoreCallback callback,
                 bool success, const std::string& error,
                 extensions::webstore_install::Result result) {
                if (success) {
                  std::move(callback).Run(NullResult());
                } else if (result == extensions::webstore_install::
                                         USER_CANCELLED ||
                           result == extensions::webstore_install::ABORTED) {
                  std::move(callback).Run(RejectedResult("cancelled"));
                } else {
                  std::move(callback).Run(RejectedResult("failed"));
                }
              },
              std::move(callback)));
  installer->BeginInstall();
}

}  // namespace

void CluExtensionsHandler::InstallFromStore(
    mojom::ExtensionsInstallFromStoreInputPtr input,
    InstallFromStoreCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // Only an extension the last sidebar import listed: the bridge is no prompt-on-demand install channel.
  CluImportService* imports = CluImportService::Get();
  const SidebarExtension* listed =
      imports ? imports->FindImportedExtension(input->id) : nullptr;
  if (!listed || input->id == kCluExtensionId) {
    std::move(callback).Run(ExtensionNotFound());
    return;
  }
  // Into the Rio profile the extension's source profile became, the one the user lands in, never the calling
  // window's: onboarding's Default window closes once setup moves to the import, and a private window (the settings
  // window can be bound to one) installs nothing.
  CluSpacesService* spaces = CluSpacesService::Get();
  if (listed->profile_id.empty() || !spaces) {
    InstallImported(window_, input->id, std::move(callback), nullptr);
    return;
  }
  spaces->LoadProfile(listed->profile_id,
                      base::BindOnce(&InstallImported, window_, input->id,
                                     std::move(callback)));
}

// tweaks.* -----------------------------------------------------------------------------------------------------------

CluTweaksHandler::CluTweaksHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluTweaksHandler::~CluTweaksHandler() = default;

void CluTweaksHandler::Get(mojom::TweaksGetInputPtr input,
                           GetCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/false);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  const SiteTweak* tweak = target->service->Tweak(target->site);
  std::move(callback).Run(ValueResult(
      tweak ? base::Value(SiteTweakToValue(*tweak)) : base::Value()));
}

void CluTweaksHandler::Save(mojom::TweaksSaveInputPtr input,
                            SaveCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/true);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  if (!IsTweakCodeSizeOk(input->css, input->js)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kBadPayload, "too-large"));
    return;
  }
  // The page shows what was saved, not the draft.
  if (CluSitePage* page = CluSitePage::Get(
          target->window_site->ContentsFor(input->tab_id))) {
    page->ClearDrafts();
  }
  std::optional<TweakControls> controls;
  if (input->controls) {
    controls = ControlsOf(*input->controls);
  }
  const CluSiteService::SaveResult result = target->service->SaveTweak(
      target->site, input->css, input->js, controls);
  if (!result.ok) {
    std::move(callback).Run(NotReady());
    return;
  }
  // A script that already ran cannot be taken back, so a JS change reloads the site's pages.
  if (result.enabled && result.old_js != input->js) {
    CluSitePage::ReloadSite(window_->profile(), target->site);
  }
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::PreviewCss(mojom::TweaksPreviewCssInputPtr input,
                                  PreviewCssCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/false);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  if (!IsTweakCodeSizeOk(input->css, "")) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kBadPayload, "too-large"));
    return;
  }
  if (CluSitePage* page = CluSitePage::Get(
          target->window_site->ContentsFor(input->tab_id))) {
    page->PreviewCss(input->css);
  }
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::PreviewControls(
    mojom::TweaksPreviewControlsInputPtr input,
    PreviewControlsCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/false);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  if (CluSitePage* page = CluSitePage::Get(
          target->window_site->ContentsFor(input->tab_id))) {
    page->PreviewControls(ControlsOf(*input->controls));
  }
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::SetEnabled(mojom::TweaksSetEnabledInputPtr input,
                                  SetEnabledCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/true);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  // CSS and controls change live (CluSitePage::OnTweakChanged); JS needs a reload.
  const std::optional<bool> had_js =
      target->service->SetTweakEnabled(target->site, input->enabled);
  if (had_js.value_or(false)) {
    CluSitePage::ReloadSite(window_->profile(), target->site);
  }
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::OpenEditor(mojom::TweaksOpenEditorInputPtr input,
                                  OpenEditorCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const std::string tab_id =
      input->tab_id ? *input->tab_id : window_->ActiveRowId();
  if (tab_id.empty()) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  base::expected<void, std::string> opened =
      window_->site().OpenTweakEditor(tab_id);
  if (!opened.has_value()) {
    std::move(callback).Run(opened.error() == "not-found"
                                ? TabNotFound()
                                : RejectedResult(opened.error()));
    return;
  }
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::StartZap(mojom::TweaksStartZapInputPtr input,
                                StartZapCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/true);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  CluSitePage* page =
      CluSitePage::Get(target->window_site->ContentsFor(input->tab_id));
  if (!page) {
    std::move(callback).Run(RejectedResult("not-live"));
    return;
  }
  // Zap mode needs the page clickable: the Site controls popover (or any prompt) closes.
  target->window_site->ClosePrompts();
  std::move(callback).Run(page->StartZap() ? NullResult() : NoSite());
}

void CluTweaksHandler::StopZap(mojom::TweaksStopZapInputPtr input,
                               StopZapCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluWindowSite& w = window_->site();
  if (!w.HasRow(input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  if (CluSitePage* page = CluSitePage::Get(w.ContentsFor(input->tab_id))) {
    page->StopZap();
  }
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::UndoZap(mojom::TweaksUndoZapInputPtr input,
                               UndoZapCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/true);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  if (CluSitePage* page = CluSitePage::Get(
          target->window_site->ContentsFor(input->tab_id));
      page && page->zap_active()) {
    page->UndoZap();
  } else {
    target->service->UndoZap(target->site);
  }
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::RemoveZap(mojom::TweaksRemoveZapInputPtr input,
                                 RemoveZapCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/true);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  // An index past the end does nothing.
  target->service->RemoveZap(target->site,
                             static_cast<size_t>(std::max(0, input->index)));
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::ClearZaps(mojom::TweaksClearZapsInputPtr input,
                                 ClearZapsCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  auto target = Target(*window_, input->tab_id, /*write=*/true);
  if (!target.has_value()) {
    std::move(callback).Run(std::move(target).error());
    return;
  }
  target->service->ClearZaps(target->site);
  std::move(callback).Run(NullResult());
}

void CluTweaksHandler::WithProfileSite(const std::string& profile_id,
                                       ProfileSiteCallback done) {
  // The window's own profile, or another saved one picked in Settings (loaded when it isn't in use). A profile Rio
  // does not know, or one going away, answers null.
  auto ready = base::BindOnce(
      [](ProfileSiteCallback done, Profile* profile) {
        CluSiteService* service = profile ? GetCluSiteService(profile) : nullptr;
        if (!service) {
          std::move(done).Run(nullptr);
          return;
        }
        service->WhenLoaded(base::BindOnce(
            [](ProfileSiteCallback done, base::WeakPtr<Profile> profile) {
              std::move(done).Run(profile.get());
            },
            std::move(done), profile->GetWeakPtr()));
      },
      std::move(done));
  if (profile_id == window_->site().profile_id()) {
    std::move(ready).Run(window_->profile()->GetOriginalProfile());
    return;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces || !spaces->list().FindProfile(profile_id)) {
    std::move(ready).Run(nullptr);
    return;
  }
  spaces->LoadProfile(profile_id, std::move(ready));
}

void CluTweaksHandler::List(mojom::TweaksListInputPtr input,
                            ListCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  WithProfileSite(
      input->profile_id,
      base::BindOnce(
          [](ListCallback callback, Profile* profile) {
            CluSiteService* service =
                profile ? GetCluSiteService(profile) : nullptr;
            if (!service) {
              std::move(callback).Run(ErrorResult(
                  mojom::ErrorCode::kNotFound, "no such profile"));
              return;
            }
            base::ListValue rows;
            for (const SiteTweak& tweak : service->ListTweaks()) {
              rows.Append(SiteTweakRowValue(tweak));
            }
            std::move(callback).Run(ValueResult(base::Value(std::move(rows))));
          },
          std::move(callback)));
}

void CluTweaksHandler::SetEnabledForSite(
    mojom::TweaksSetEnabledForSiteInputPtr input,
    SetEnabledForSiteCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // A private window's settings may do this too: the row is a saved site's, so nothing about a private visit is stored.
  WithProfileSite(
      input->profile_id,
      base::BindOnce(
          [](std::string site, bool enabled,
             SetEnabledForSiteCallback callback, Profile* profile) {
            CluSiteService* service =
                profile ? GetCluSiteService(profile) : nullptr;
            if (!service || !service->Tweak(site)) {
              std::move(callback).Run(ErrorResult(
                  mojom::ErrorCode::kNotFound, "no tweak for that site"));
              return;
            }
            if (service->SetTweakEnabled(site, enabled).value_or(false)) {
              CluSitePage::ReloadSite(profile, site);
            }
            std::move(callback).Run(NullResult());
          },
          input->site, input->enabled, std::move(callback)));
}

void CluTweaksHandler::DeleteForSite(mojom::TweaksDeleteForSiteInputPtr input,
                                     DeleteForSiteCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  WithProfileSite(
      input->profile_id,
      base::BindOnce(
          [](std::string site, DeleteForSiteCallback callback,
             Profile* profile) {
            CluSiteService* service =
                profile ? GetCluSiteService(profile) : nullptr;
            if (!service) {
              std::move(callback).Run(ErrorResult(
                  mojom::ErrorCode::kNotFound, "no such profile"));
              return;
            }
            // Its CSS leaves open pages at once; its JS with their reload.
            const std::optional<SiteTweak> old = service->DeleteTweak(site);
            if (old && old->enabled && HasJs(old->js)) {
              CluSitePage::ReloadSite(profile, site);
            }
            std::move(callback).Run(NullResult());
          },
          input->site, std::move(callback)));
}

namespace {

// The input of capture.preview and capture.copy.
template <typename Input>
PictureLook LookOf(const Input& input) {
  using Given = std::remove_cvref_t<decltype(input.background)>;
  using Background = PictureLook::Background;
  return {.background = input.background == Given::kColor ? Background::kColor
                        : input.background == Given::kWallpaper
                            ? Background::kWallpaper
                            : Background::kSite,
          .hue = static_cast<int>(input.hue)};
}

}  // namespace

CluCaptureHandler::CluCaptureHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluCaptureHandler::~CluCaptureHandler() = default;

void CluCaptureHandler::Preview(mojom::CapturePreviewInputPtr input,
                                PreviewCallback callback) {
  CluFramedCapture* capture = window_ ? window_->framed_capture() : nullptr;
  if (!capture) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no capture"));
    return;
  }
  // The dialog may close before the picture is drawn; its answer goes with it.
  capture->Preview(
      LookOf(*input), input->mark,
      base::BindOnce(
          [](PreviewCallback callback, std::string image, bool readable) {
            std::move(callback).Run(ValueResult(
                base::Value(base::DictValue()
                                .Set("image", std::move(image))
                                .Set("wallpaper", readable))));
          },
          mojo::WrapCallbackWithDefaultInvokeIfNotRun(
              std::move(callback),
              ErrorResult(mojom::ErrorCode::kNotFound, "no capture"))));
}

void CluCaptureHandler::Copy(mojom::CaptureCopyInputPtr input,
                             CopyCallback callback) {
  std::move(callback).Run(
      window_ && window_->CopyFramed(LookOf(*input), input->mark)
          ? NullResult()
          : ErrorResult(mojom::ErrorCode::kNotFound, "no capture"));
}

CluWatchesHandler::CluWatchesHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluWatchesHandler::~CluWatchesHandler() = default;

void CluWatchesHandler::WithWatches(
    const std::string& profile_id,
    base::OnceCallback<mojom::CallResultPtr(Profile*, CluPageWatch*)> run,
    base::OnceCallback<void(mojom::CallResultPtr)> callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces || !spaces->list().FindProfile(profile_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
    return;
  }
  spaces->LoadProfile(
      profile_id,
      base::BindOnce(
          [](base::OnceCallback<mojom::CallResultPtr(Profile*, CluPageWatch*)>
                 run,
             base::OnceCallback<void(mojom::CallResultPtr)> callback,
             Profile* profile) {
            CluPageWatch* watch =
                profile ? CluPageWatch::Get(profile) : nullptr;
            std::move(callback).Run(
                watch ? std::move(run).Run(profile, watch)
                      : ErrorResult(mojom::ErrorCode::kNotFound,
                                    "no such profile"));
          },
          std::move(run), std::move(callback)));
}

void CluWatchesHandler::List(mojom::WatchesListInputPtr input,
                             ListCallback callback) {
  WithWatches(
      input->profile_id,
      base::BindOnce([](Profile* profile, CluPageWatch* watch) {
        CluModelService* model = CluModelService::Get(profile);
        base::ListValue rows;
        for (const PageWatch& page : watch->List()) {
          const Container* container =
              model && !page.container.empty()
                  ? model->containers().Find(page.container)
                  : nullptr;
          rows.Append(
              base::DictValue()
                  .Set("url", page.url)
                  .Set("title", page.title)
                  .Set("container", page.container)
                  .Set("containerName",
                       container ? container->name : std::string())
                  .Set("lookFor", page.look_for)
                  .Set("every", page.every.InMinutes())
                  .Set("checkedAt",
                       page.checked.is_null()
                           ? base::Value()
                           : base::Value(static_cast<double>(
                                 page.checked
                                     .InMillisecondsSinceUnixEpoch()))));
        }
        return ValueResult(base::Value(std::move(rows)));
      }),
      std::move(callback));
}

void CluWatchesHandler::Update(mojom::WatchesUpdateInputPtr input,
                               UpdateCallback callback) {
  const std::string profile_id = input->profile_id;
  WithWatches(
      profile_id,
      base::BindOnce(
          [](mojom::WatchesUpdateInputPtr input, Profile*,
             CluPageWatch* watch) {
            return watch->Update(
                       GURL(input->url), input->container,
                       std::string(base::TrimWhitespaceASCII(
                           input->look_for, base::TRIM_ALL)),
                       base::Minutes(input->every))
                       ? NullResult()
                       : ErrorResult(mojom::ErrorCode::kNotFound,
                                     "no such page");
          },
          std::move(input)),
      std::move(callback));
}

void CluWatchesHandler::Remove(mojom::WatchesRemoveInputPtr input,
                               RemoveCallback callback) {
  const std::string profile_id = input->profile_id;
  WithWatches(profile_id,
              base::BindOnce(
                  [](mojom::WatchesRemoveInputPtr input, Profile*,
                     CluPageWatch* watch) {
                    watch->Remove(GURL(input->url), input->container);
                    return NullResult();
                  },
                  std::move(input)),
              std::move(callback));
}

}  // namespace clu
