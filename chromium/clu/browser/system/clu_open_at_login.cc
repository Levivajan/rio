// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/system/clu_open_at_login.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/task/thread_pool.h"

namespace clu {

namespace {

struct Answer {
  bool accepted = false;
  OpenAtLoginState state = OpenAtLoginState::kUnavailable;
};

Answer WriteThenRead(CluOpenAtLogin::Backend backend, bool on) {
  Answer answer;
  answer.accepted = backend.write.Run(on);
  answer.state = backend.read.Run();
  return answer;
}

}  // namespace

std::string_view OpenAtLoginStateName(OpenAtLoginState state) {
  switch (state) {
    case OpenAtLoginState::kUnavailable:
      return "unavailable";
    case OpenAtLoginState::kOff:
      return "off";
    case OpenAtLoginState::kOn:
      return "on";
    case OpenAtLoginState::kNeedsApproval:
      return "needs-approval";
  }
}

std::string_view OpenAtLoginStatus(bool on,
                                   bool accepted,
                                   OpenAtLoginState state) {
  const bool there =
      state == (on ? OpenAtLoginState::kOn : OpenAtLoginState::kOff);
  const bool waits = on && state == OpenAtLoginState::kNeedsApproval;
  if (accepted || there || waits || state == OpenAtLoginState::kUnavailable) {
    return OpenAtLoginStateName(state);
  }
  return "failed";
}

// static
CluOpenAtLogin& CluOpenAtLogin::Get() {
  static base::NoDestructor<CluOpenAtLogin> instance;
  return *instance;
}

CluOpenAtLogin::CluOpenAtLogin() : backend_(SystemOpenAtLogin()) {}

CluOpenAtLogin::~CluOpenAtLogin() = default;

void CluOpenAtLogin::Refresh() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Get() is never destroyed, so Unretained is safe.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce([](Backend backend) { return backend.read.Run(); },
                     backend_),
      base::BindOnce(&CluOpenAtLogin::OnRead, base::Unretained(this),
                     generation_));
}

void CluOpenAtLogin::Set(bool on,
                         base::OnceCallback<void(std::string_view)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&WriteThenRead, backend_, on),
      base::BindOnce(
          [](CluOpenAtLogin* self, int generation, bool on,
             base::OnceCallback<void(std::string_view)> callback,
             Answer answer) {
            self->OnRead(generation, answer.state);
            std::move(callback).Run(
                OpenAtLoginStatus(on, answer.accepted, answer.state));
          },
          base::Unretained(this), generation_, on, std::move(callback)));
}

base::CallbackListSubscription CluOpenAtLogin::AddObserver(
    base::RepeatingClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return observers_.Add(std::move(callback));
}

void CluOpenAtLogin::SetBackendForTesting(Backend backend) {
  backend_ = std::move(backend);
}

void CluOpenAtLogin::ResetForTesting() {
  backend_ = SystemOpenAtLogin();
  state_ = OpenAtLoginState::kUnavailable;
  ++generation_;
}

void CluOpenAtLogin::OnRead(int generation, OpenAtLoginState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation != generation_ || state == state_) {
    return;
  }
  state_ = state;
  observers_.Notify();
}

}  // namespace clu
