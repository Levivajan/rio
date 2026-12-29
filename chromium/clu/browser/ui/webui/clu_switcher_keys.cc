// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_switcher_keys.h"

#include "ui/events/event.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace clu {

namespace {

bool IsCloseChord(const ui::KeyEvent& event) {
  return event.type() == ui::EventType::kKeyPressed &&
         event.IsControlDown() && !event.IsShiftDown() && !event.IsAltDown() &&
         event.key_code() == ui::VKEY_W;
}

}  // namespace

SwitcherKey SwitcherKeyFor(const ui::KeyEvent& event) {
  if (event.type() != ui::EventType::kKeyPressed || !event.IsControlDown()) {
    return SwitcherKey::kNone;
  }
  if (event.code() == ui::DomCode::BACKQUOTE ||
      event.code() == ui::DomCode::INTL_BACKSLASH) {
    return event.IsShiftDown() ? SwitcherKey::kForward : SwitcherKey::kBack;
  }
  switch (event.key_code()) {
    case ui::VKEY_RIGHT:
      return SwitcherKey::kForward;
    case ui::VKEY_LEFT:
      return SwitcherKey::kBack;
    case ui::VKEY_RETURN:
      return SwitcherKey::kCommit;
    case ui::VKEY_ESCAPE:
      return SwitcherKey::kCancel;
    default:
      break;
  }
  if (IsCloseChord(event) && !event.is_repeat()) {
    return SwitcherKey::kClose;
  }
  return SwitcherKey::kNone;
}

bool IsSwitcherCloseRepeat(const ui::KeyEvent& event) {
  return IsCloseChord(event) && event.is_repeat();
}

}  // namespace clu
