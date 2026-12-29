// The spaces module's commands.
import { entry, range } from './define'

export const spacesCommands = [
  entry({ id: 'window.newPrivate', title: 'New Private Window', accelerator: 'Cmd+Shift+N', menu: 'File', route: 'router', palette: true }),
  // A window whose tabs are its own: no favorites, pins or spaces, on the profile of the window it came from.
  entry({ id: 'window.newBlank', title: 'New Blank Window', accelerator: 'Ctrl+Cmd+N', menu: 'File', route: 'menu', palette: true }),
  ...range(9).map((n) => entry({ id: `spaces.goto${n}`, title: `Space ${n}`, accelerator: `Ctrl+${n}`, menu: 'Spaces', route: 'router' })),
  entry({ id: 'spaces.next', title: 'Next Space', accelerator: 'Cmd+Option+Right', menu: 'Spaces', route: 'menu', palette: true }),
  entry({ id: 'spaces.prev', title: 'Previous Space', accelerator: 'Cmd+Option+Left', menu: 'Spaces', route: 'menu', palette: true }),
  // The space editor; also the ids of the items spaces adds to the sidebar's empty-area and + menus.
  entry({ id: 'spaces.newSpace', title: 'New Space…', menu: 'Spaces', route: 'menu', palette: true }),
  entry({ id: 'spaces.editSpace', title: 'Edit Space…', menu: 'Spaces', route: 'menu', palette: true }),
  // The Spaces menu: Rename Space starts the space name's inline rename, Change Profile ▸ lists the profiles
  // (the space menu's Set Profile ▸), Manage Spaces… opens the profile manager. The menu bar hides Edit Space….
  entry({ id: 'spaces.renameSpace', title: 'Rename Space', menu: 'Spaces', route: 'menu', palette: true }),
  entry({ id: 'spaces.changeProfile', title: 'Change Profile', menu: 'Spaces', route: 'menu' }),
  entry({ id: 'spaces.manageSpaces', title: 'Manage Spaces…', menu: 'Spaces', route: 'menu', palette: true }),
  entry({ id: 'profiles.newProfile', title: 'New Profile…', menu: 'Spaces', route: 'menu', palette: true })
]
