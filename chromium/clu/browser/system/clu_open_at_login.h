// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SYSTEM_CLU_OPEN_AT_LOGIN_H_
#define CLU_BROWSER_SYSTEM_CLU_OPEN_AT_LOGIN_H_

#include <string_view>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"

namespace clu {

// Whether Rio is a login item of this Mac's user.
enum class OpenAtLoginState {
  // Rio does not run from an app bundle, so macOS has nothing to open.
  kUnavailable,
  kOff,
  kOn,
  // Registered, but the user turned it off in System Settings ▸ General ▸ Login Items, and only they can turn it on.
  kNeedsApproval,
};

// app.openAtLogin: "unavailable", "off", "on" or "needs-approval".
std::string_view OpenAtLoginStateName(OpenAtLoginState state);

// platform.setOpenAtLogin's status after asking macOS for `on`: the state's name, or "failed" when macOS refused and
// nothing changed. A refusal that only waits for the user reads "needs-approval".
std::string_view OpenAtLoginStatus(bool on,
                                   bool accepted,
                                   OpenAtLoginState state);

// General ▸ Open Rio at login. macOS keeps the choice (SMAppService), so Rio
// stores none: the switch shows what macOS says, also after a change in System Settings. The calls talk to a system
// service, so they run off the UI thread. UI thread only.
class CluOpenAtLogin {
 public:
  // The calls into macOS, run on the thread pool. `write` returns whether macOS accepted the change.
  struct Backend {
    base::RepeatingCallback<OpenAtLoginState()> read;
    base::RepeatingCallback<bool(bool on)> write;
  };

  static CluOpenAtLogin& Get();

  CluOpenAtLogin(const CluOpenAtLogin&) = delete;
  CluOpenAtLogin& operator=(const CluOpenAtLogin&) = delete;

  std::string_view state_name() const { return OpenAtLoginStateName(state_); }

  // Reads again; observers run when the answer changed. Windows call it when they open and when they become active.
  void Refresh();
  // Adds or removes the login item. `callback` gets the status.
  void Set(bool on, base::OnceCallback<void(std::string_view)> callback);

  // Runs `callback` after every change of state_name().
  base::CallbackListSubscription AddObserver(base::RepeatingClosure callback);

  // Tests never touch the Mac's login items. ResetForTesting() also forgets the state and drops answers in flight.
  void SetBackendForTesting(Backend backend);
  void ResetForTesting();

 private:
  friend class base::NoDestructor<CluOpenAtLogin>;

  CluOpenAtLogin();
  ~CluOpenAtLogin();

  void OnRead(int generation, OpenAtLoginState state);

  SEQUENCE_CHECKER(sequence_checker_);
  OpenAtLoginState state_ = OpenAtLoginState::kUnavailable;
  int generation_ = 0;
  Backend backend_;
  base::RepeatingClosureList observers_;
};

// The real calls, SMAppService's login item for Rio itself (clu_open_at_login_mac.mm).
CluOpenAtLogin::Backend SystemOpenAtLogin();

}  // namespace clu

#endif  // CLU_BROWSER_SYSTEM_CLU_OPEN_AT_LOGIN_H_
