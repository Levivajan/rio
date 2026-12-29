// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_KEY_TAP_H_
#define CLU_BROWSER_UI_WEBUI_CLU_KEY_TAP_H_

#include <memory>

#include "base/functional/callback.h"

namespace ui {
class KeyEvent;
}  // namespace ui

namespace clu {

// Every key press and release of the app before any window gets it, while one lives. The callback returns true to
// keep a key from the windows, which views::EventMonitor cannot do. It may destroy the tap.
class CluKeyTap {
 public:
  using Callback = base::RepeatingCallback<bool(const ui::KeyEvent&)>;

  explicit CluKeyTap(Callback callback);
  CluKeyTap(const CluKeyTap&) = delete;
  CluKeyTap& operator=(const CluKeyTap&) = delete;
  ~CluKeyTap();

 private:
  struct ObjCStorage;
  std::unique_ptr<ObjCStorage> objc_storage_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_KEY_TAP_H_
