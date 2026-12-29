// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_SPACE_MENU_ICON_H_
#define CLU_BROWSER_UI_WEBUI_CLU_SPACE_MENU_ICON_H_

#include "ui/base/models/image_model.h"

namespace clu {

struct SpaceEntry;

// A space's icon for a row of a native menu, as the sidebar draws it: its emoji in color, or its symbol or letter as a
// template image, which the menu tints for its appearance and highlight.
ui::ImageModel SpaceMenuIcon(const SpaceEntry& space);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_SPACE_MENU_ICON_H_
