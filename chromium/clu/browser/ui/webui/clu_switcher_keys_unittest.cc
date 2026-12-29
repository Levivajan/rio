// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_switcher_keys.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace clu {
namespace {

constexpr int kCtrl = ui::EF_CONTROL_DOWN;

SwitcherKey KeyOf(ui::KeyboardCode key, ui::DomCode code, int flags = kCtrl) {
  return SwitcherKeyFor(
      ui::KeyEvent(ui::EventType::kKeyPressed, key, code, flags));
}

TEST(CluSwitcherKeysTest, ArrowsReturnAndEsc) {
  EXPECT_EQ(KeyOf(ui::VKEY_RIGHT, ui::DomCode::ARROW_RIGHT),
            SwitcherKey::kForward);
  EXPECT_EQ(KeyOf(ui::VKEY_LEFT, ui::DomCode::ARROW_LEFT), SwitcherKey::kBack);
  EXPECT_EQ(KeyOf(ui::VKEY_RETURN, ui::DomCode::ENTER), SwitcherKey::kCommit);
  EXPECT_EQ(KeyOf(ui::VKEY_RETURN, ui::DomCode::NUMPAD_ENTER),
            SwitcherKey::kCommit);
  EXPECT_EQ(KeyOf(ui::VKEY_ESCAPE, ui::DomCode::ESCAPE), SwitcherKey::kCancel);
}

TEST(CluSwitcherKeysTest, TheKeyAboveTabGoesBackAndWithShiftForward) {
  for (const ui::DomCode code :
       {ui::DomCode::BACKQUOTE, ui::DomCode::INTL_BACKSLASH}) {
    EXPECT_EQ(KeyOf(ui::VKEY_OEM_3, code), SwitcherKey::kBack);
    EXPECT_EQ(KeyOf(ui::VKEY_OEM_3, code, kCtrl | ui::EF_SHIFT_DOWN),
              SwitcherKey::kForward);
  }
}

TEST(CluSwitcherKeysTest, WClosesWithOrWithoutCmdAndNotOnARepeat) {
  EXPECT_EQ(KeyOf(ui::VKEY_W, ui::DomCode::US_W), SwitcherKey::kClose);
  EXPECT_EQ(KeyOf(ui::VKEY_W, ui::DomCode::US_W, kCtrl | ui::EF_COMMAND_DOWN),
            SwitcherKey::kClose);
  EXPECT_EQ(KeyOf(ui::VKEY_W, ui::DomCode::US_W,
                  kCtrl | ui::EF_COMMAND_DOWN | ui::EF_SHIFT_DOWN),
            SwitcherKey::kNone);
  const ui::KeyEvent repeat(ui::EventType::kKeyPressed, ui::VKEY_W,
                            ui::DomCode::US_W, kCtrl | ui::EF_IS_REPEAT);
  EXPECT_EQ(SwitcherKeyFor(repeat), SwitcherKey::kNone);
  EXPECT_TRUE(IsSwitcherCloseRepeat(repeat));
}

TEST(CluSwitcherKeysTest, OtherKeysAndKeysWithoutControlAreNotTheSwitchers) {
  EXPECT_EQ(KeyOf(ui::VKEY_TAB, ui::DomCode::TAB), SwitcherKey::kNone);
  EXPECT_EQ(KeyOf(ui::VKEY_C, ui::DomCode::US_C), SwitcherKey::kNone);
  EXPECT_EQ(KeyOf(ui::VKEY_RIGHT, ui::DomCode::ARROW_RIGHT, ui::EF_NONE),
            SwitcherKey::kNone);
  EXPECT_EQ(SwitcherKeyFor(ui::KeyEvent(ui::EventType::kKeyReleased,
                                        ui::VKEY_RIGHT,
                                        ui::DomCode::ARROW_RIGHT, kCtrl)),
            SwitcherKey::kNone);
}

}  // namespace
}  // namespace clu
