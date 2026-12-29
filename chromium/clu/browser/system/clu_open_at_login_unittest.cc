// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/system/clu_open_at_login.h"

#include <atomic>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// macOS's side: what it says now, and whether it takes a change.
struct FakeMac {
  std::atomic<OpenAtLoginState> state = OpenAtLoginState::kOff;
  std::atomic<bool> accepts = true;
  std::atomic<OpenAtLoginState> when_on = OpenAtLoginState::kOn;
};

class CluOpenAtLoginTest : public testing::Test {
 protected:
  void SetUp() override {
    login().ResetForTesting();
    login().SetBackendForTesting(
        {base::BindLambdaForTesting([this] { return mac_.state.load(); }),
         base::BindLambdaForTesting([this](bool on) {
           if (mac_.accepts) {
             mac_.state =
                 on ? mac_.when_on.load() : OpenAtLoginState::kOff;
           }
           return mac_.accepts.load();
         })});
  }
  void TearDown() override {
    tasks_.RunUntilIdle();
    login().ResetForTesting();
  }

  CluOpenAtLogin& login() { return CluOpenAtLogin::Get(); }
  std::string Set(bool on) {
    base::test::TestFuture<std::string_view> status;
    login().Set(on, status.GetCallback());
    return std::string(status.Get());
  }

  base::test::TaskEnvironment tasks_;
  FakeMac mac_;
};

TEST_F(CluOpenAtLoginTest, TheSwitchFollowsMacOS) {
  int changes = 0;
  auto watch =
      login().AddObserver(base::BindLambdaForTesting([&] { ++changes; }));
  EXPECT_EQ(login().state_name(), "unavailable");
  login().Refresh();
  tasks_.RunUntilIdle();
  EXPECT_EQ(login().state_name(), "off");
  EXPECT_EQ(changes, 1);
  EXPECT_EQ(Set(true), "on");
  EXPECT_EQ(login().state_name(), "on");
  EXPECT_EQ(changes, 2);
  // Turned off in System Settings while Rio ran.
  mac_.state = OpenAtLoginState::kOff;
  login().Refresh();
  tasks_.RunUntilIdle();
  EXPECT_EQ(login().state_name(), "off");
  EXPECT_EQ(changes, 3);
  login().Refresh();
  tasks_.RunUntilIdle();
  EXPECT_EQ(changes, 3);
}

TEST_F(CluOpenAtLoginTest, ARefusalSaysWhy) {
  mac_.accepts = false;
  EXPECT_EQ(Set(true), "failed");
  EXPECT_EQ(login().state_name(), "off");
  // macOS refuses while the user has Rio turned off in Login Items: only they can allow it.
  mac_.state = OpenAtLoginState::kNeedsApproval;
  EXPECT_EQ(Set(true), "needs-approval");
  EXPECT_EQ(Set(false), "failed");
}

}  // namespace
}  // namespace clu
