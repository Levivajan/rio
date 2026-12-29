# dmgbuild settings for Rio.dmg: a fixed 640 x 400 pt window with no toolbar, sidebar, path or status bar, icon
# view at 128 pt, Rio on the left and the Applications link on the right, and the background from dmg-background.js
# in a hidden .background folder. dmgbuild writes .DS_Store itself; Finder is never driven. No hide_extensions: it puts
# com.apple.FinderInfo on the signed Rio.app, which codesign --verify --strict rejects.
# package.sh passes -D app=<Rio.app> -D background=<background.tiff>.
import os.path

app = defines['app']  # noqa: F821 (dmgbuild provides defines)
background = defines['background']  # noqa: F821

format = 'UDZO'
compression_level = 9
filesystem = 'HFS+'
files = [app]
symlinks = {'Applications': '/Applications'}

window_rect = ((200, 120), (640, 400))
default_view = 'icon-view'
show_toolbar = False
show_sidebar = False
show_pathbar = False
show_status_bar = False
show_tab_view = False
show_icon_preview = False
include_icon_view_settings = True
include_list_view_settings = False

arrange_by = None
grid_spacing = 100
label_pos = 'bottom'
text_size = 13
icon_size = 128
icon_locations = {
    os.path.basename(app): (160, 210),
    'Applications': (480, 210),
}
