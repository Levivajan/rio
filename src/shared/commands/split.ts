// The split module's commands.
import { entry, range } from './define'

const FOCUS_TITLES = { Left: 'Focus Pane on the Left', Right: 'Focus Pane on the Right', Up: 'Focus Pane Above', Down: 'Focus Pane Below' } as const

export const splitCommands = [
  entry({ id: 'split.add', title: 'Add Split View', accelerator: 'Ctrl+Shift+=', menu: 'View', route: 'menu', palette: true }),
  // The page the bar picks lands on that side; with a split on screen, the side its panes already line up on.
  entry({ id: 'split.addRight', title: 'Add Right Split', menu: 'View', route: 'menu', palette: true }),
  entry({ id: 'split.addBottom', title: 'Add Bottom Split', menu: 'View', route: 'menu', palette: true }),
  // Closes the focused pane's tab, as the pane's ✕; Separate Pane keeps it as a normal tab.
  entry({ id: 'split.closePane', title: 'Close this Split Pane', accelerator: 'Ctrl+Shift+-', menu: 'View', route: 'menu', palette: true }),
  entry({ id: 'split.separate', title: 'Separate Pane', menu: 'View', route: 'menu', palette: true }),
  // Panes side by side become stacked, and back.
  entry({ id: 'split.rotate', title: 'Rotate Split', aliases: ['Flip split orientation', 'Stack panes', 'Panes side by side'], menu: 'View', route: 'menu', palette: true }),
  // View ▸ Expand Current Split: the focused pane takes the room the other panes' minimum leaves; again evens them out.
  entry({ id: 'split.expand', title: 'Expand Current Split', menu: 'View', route: 'menu' }),
  // The command bar finds them by other names too (Switch to Split View 1, Switch to next Split View).
  ...range(4).map((n) => entry({ id: `split.focus${n}`, title: `Focus Pane ${n}`, aliases: [`Switch to Split View ${n}`], accelerator: `Ctrl+Shift+${n}`, menu: 'View', route: 'menu' })),
  entry({ id: 'split.next', title: 'Next Pane', aliases: ['Switch to next Split View'], accelerator: 'Ctrl+Shift+]', menu: 'View', route: 'menu' }),
  entry({ id: 'split.prev', title: 'Previous Pane', aliases: ['Switch to previous Split View'], accelerator: 'Ctrl+Shift+[', menu: 'View', route: 'menu' }),
  // The pane on that side of the focused one, with no wrap; off when there is none.
  ...(['Left', 'Right', 'Up', 'Down'] as const).map((d) => entry({ id: `split.focus${d}`, title: FOCUS_TITLES[d], accelerator: `Ctrl+Cmd+${d}`, menu: 'View', route: 'menu' })),
  // Sidebar row menu items; from the app menu they act on the focused tab.
  entry({ id: 'split.addToSplit', title: 'Add to Split View', menu: 'Tabs', route: 'menu' }),
  entry({ id: 'split.openInSplit', title: 'Open in Split', menu: 'Tabs', route: 'menu' })
]
