// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SPACES_CLU_SPACES_PREFS_H_
#define CLU_BROWSER_SPACES_CLU_SPACES_PREFS_H_

class PrefRegistrySimple;

// Clu's Local State prefs: what spans profiles. Its own target with no Clu dependencies, so
// //chrome/browser/prefs:impl can call the registration without a cycle.
namespace clu {

// CluSpaceList::ProfilesValue(): [{id, dir, name, default}].
inline constexpr char kCluProfilesPref[] = "clu.profiles";
// CluSpaceList::SpacesValue(), in switcher order: [{id, name, icon_kind, icon_value, color, profile_id}].
inline constexpr char kCluSpacesPref[] = "clu.spaces";
// CluSpaceList::DeletedValue(): the spaces deleted last, oldest first: [id].
inline constexpr char kCluDeletedSpacesPref[] = "clu.deleted_spaces";
// CluSpaceList::RestorableValue(): the last deleted spaces as they were, for Cmd+Shift+T: [{..., at}].
inline constexpr char kCluRestorableSpacesPref[] = "clu.restorable_spaces";
// The space a window showed last.
inline constexpr char kCluLastSpacePref[] = "clu.last_space";
// Profiles a finished import Replace removes: [id]. One a window kept is removed at the next launch.
inline constexpr char kCluProfilesToRemovePref[] = "clu.profiles_to_remove";
// Not Now on the first-launch "Move Rio to your Applications folder?" offer; it never asks again.
inline constexpr char kCluMoveToApplicationsDeclinedPref[] = "clu.move_to_applications_declined";
// Profiles (directory base names) whose restored window comes back in full screen, set as a quit begins
// (PlanQuitSession()) and taken by that profile's first window: [base name].
inline constexpr char kCluRestoreFullScreenPref[] = "clu.restore_full_screen";
// The hidden windows (a cross-profile switch hid them) that close as the launch's session restore brings them back,
// set as a quit begins (QuitSession::hidden_windows): [{profile, window}].
inline constexpr char kCluRestoreHiddenPref[] = "clu.restore_hidden";
// Each window that had joined a hidden window's full screen and that host, set as a quit begins
// (QuitSession::joined_windows); the launch puts the guest back into the host's full screen:
// [{profile, window, host_profile, host_window}].
inline constexpr char kCluRestoreJoinedPref[] = "clu.restore_joined";

// The space each window shows, kept while Rio runs, so a crash has it too (WindowSpacesValue()): the windows the next
// launch restores open on their own space again. [{profile, window, space}].
inline constexpr char kCluWindowSpacesPref[] = "clu.window_spaces";

// The hook RegisterLocalState() calls (patch chrome-browser-prefs-browser_prefs.cc.patch).
void RegisterCluLocalStatePrefs(PrefRegistrySimple* registry);

}  // namespace clu

#endif  // CLU_BROWSER_SPACES_CLU_SPACES_PREFS_H_
