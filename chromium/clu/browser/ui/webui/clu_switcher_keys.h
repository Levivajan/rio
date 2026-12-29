// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_SWITCHER_KEYS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_SWITCHER_KEYS_H_

namespace ui {
class KeyEvent;
}  // namespace ui

namespace clu {

// What a key pressed with Control held does while the Ctrl+Tab switcher runs. Ctrl+Tab itself is a command
// (archive.mruNext), so it is kNone here.
enum class SwitcherKey { kNone, kForward, kBack, kCommit, kCancel, kClose };

// Right and Left move, ` moves back and Shift+` forward (the key above Tab, on ANSI and ISO keyboards), Return and
// Enter switch, Esc cancels, and W, with Cmd or without, closes the selected card's tab. A held W closes one tab, not a
// row of them: its repeats do nothing.
SwitcherKey SwitcherKeyFor(const ui::KeyEvent& event);

// True for a repeat of the closing key, which the page must not get either.
bool IsSwitcherCloseRepeat(const ui::KeyEvent& event);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_SWITCHER_KEYS_H_
