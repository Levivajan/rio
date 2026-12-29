// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_MINI_WINDOWS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_MINI_WINDOWS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"

class BrowserWindowInterface;
class GURL;
class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace clu {

class CluWindowState;

// Mini windows across the app: a Chromium popup window Clu makes
// with the Clu layout in Mini mode, holding one page, its toolbar the frame
// WebUI's MiniApp. Each window's own state (target space, confirm strip, idle
// close, archive on close) lives in its CluWindowMultitask.
namespace mini_windows {

// Opens `url` (http, https or about:blank; anything else is dropped) in a new
// Mini window of `profile`, 880 by 620 centered on the display under the cursor
// and cascaded 22 DIP per open one. With 6 open, the URL opens as a Today tab
// at the top of the last focused main window's space with the cap toast.
// `command_bar` opens the command bar in mini mode (Cmd+Option+N). Returns the
// page that shows the URL (the Mini window's, or the Today tab's at the cap),
// or null when nothing opened.
// A link of the page `source` opens in the container it would have there as a tab. Without a page, `container` is the one
// it opens in (empty: the profile's own); without either, only a site rule picks one.
content::WebContents* Open(Profile* profile,
                           const GURL& url,
                           bool command_bar,
                           content::WebContents* source = nullptr,
                           std::optional<std::string> container = std::nullopt);

// The open Mini windows, in creation order.
std::vector<CluWindowState*> All();

// The most recently focused main window (normal, not private, not hidden by a
// profile switch), or null.
CluWindowState* LastMainWindow();
// The same of `profile` when it has one, else LastMainWindow().
CluWindowState* LastMainWindowFor(Profile* profile);

// A Mini window's page moves into `space_id` of the same profile as the top
// Today tab, without a reload: the window showing that space, else the last
// main window switched to it, else a new main window on it. The window comes to
// the front.
void AdoptIntoSpace(Profile* profile,
                    const std::string& space_id,
                    std::unique_ptr<content::WebContents> contents);
// The same for several pages, in their order.
void AdoptAllIntoSpace(
    Profile* profile,
    const std::string& space_id,
    std::vector<std::unique_ptr<content::WebContents>> pages);

// True when the window on screen used last is a Blank Window.
bool BlankWindowLastUsed();

// `url` opens fresh in a space, in a window of the space's profile.
// `done(true)` once its row was created; `done(false)` when it was not or no
// window of the space's profile could open (a locked profile opens Chromium's
// Profile Picker instead).
void OpenUrlInSpace(const std::string& space_id,
                    const GURL& url,
                    base::OnceCallback<void(bool)> done = base::DoNothing());
// The confirmed move of a Mini window's page into a space of another profile:
// as OpenUrlInSpace, but `url` is asked once the target window is ready, so the
// page opens as it is then; an empty URL (the move was cancelled) opens nothing
// and answers `done(false)`.
void MovePageToSpace(const std::string& space_id,
                     base::OnceCallback<GURL()> url,
                     base::OnceCallback<void(bool)> done);
// `url` opens fresh as the top Today tab of `space_id` in `window`, once its rows
// are read: the window shows the space and comes to the front.
void OpenUrlInWindow(CluWindowState* window,
                     const std::string& space_id,
                     const GURL& url);

// Settings > Profiles (settings.openBrowser with a profile): Chromium's own
// page `url` as a row of `profile`'s last focused main window, in the space it
// shows (an open row of the page moves there), and the window comes to the
// front. With no main window of the profile on screen, the one a
// cross-profile switch hid comes back on `space_id`, else a new one opens on
// it first. `done(false)` when no window could open.
void OpenInternalPageForProfile(Profile* profile,
                                const std::string& space_id,
                                const GURL& url,
                                base::OnceCallback<void(bool)> done);

// mini.pickSpace: the native menu of spaces at the pointer; a pick moves the
// page there.
void ShowSpacePicker(CluWindowState& mini);

// Tests: Mini windows show without taking focus (showInactive()).
void SetShowInactiveForTesting(bool inactive);

}  // namespace mini_windows

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_MINI_WINDOWS_H_
