// Contract for the shell module.
import { empty, finite, id, rect, str, z } from '../schema'
import { defineCommand, out } from './define'

export const shellIpc = {
  'shell.toggleSidebar': defineCommand({ input: empty() }),
  'shell.toggleFocusMode': defineCommand({ input: empty() }),
  'shell.resetSidebarWidth': defineCommand({ input: empty() }),
  // `commit` marks the pointer-up call of a resize drag, which persists the width.
  'shell.setSidebarWidth': defineCommand({ input: z.object({ width: finite(), commit: z.boolean().optional() }).strict() }),
  // A close names the peek it is for (its overlay instance) and whether Escape asked: a close for another peek, or a
  // slide-out's close that lands after the pointer came back onto the panel, changes nothing. A close answers `kept`:
  // true when the browser keeps the peek open under the pointer, so the overlay slides it back in.
  'shell.setSidebarPeek': defineCommand({
    input: z.object({ open: z.boolean(), instanceId: id().optional(), escape: z.boolean().optional() }).strict(),
    output: out<{ kept: boolean } | null>()
  }),
  'shell.pointerAlive': defineCommand({ input: empty(), allow: ['overlay'] }),
  // The floating sidebar holds itself open and takes the keyboard while the Library, or the bottom-left pop-up's row
  // menu or Rename, is open in it; false releases it.
  'shell.holdSidebarPeek': defineCommand({ input: z.object({ held: z.boolean() }).strict(), allow: ['overlay'] }),
  // Long press or right-click on back or forward: the nav-history menu under `anchor` (the button's rect).
  'shell.openNavHistory': defineCommand({ input: z.object({ direction: z.enum(['back', 'forward']), anchor: rect() }).strict() }),
  // The frame's tooltip pill, drawn in the overlay's passive layer so it sits above the page card: `rect`
  // is the pill plus its shadow margin in window coordinates as the frame laid it out, `chip` and the shortcut's keycaps follow
  // the label, `detail` is a second line, `above` turns its tight corner, `closing` plays the fade-out; no label hides it.
  'shell.tooltip': defineCommand({
    input: z
      .object({ label: str(200).optional(), chip: str(200).optional(), detail: str(200).optional(), keys: z.array(str(16)).max(8).optional(), rect: rect().optional(), above: z.boolean().optional(), closing: z.boolean().optional() })
      .strict(),
    allow: ['ui']
  }),
  // The chrome set the frame wears for the active space's tint (useTintChrome), so the two-pane split's native gap
  // draws the same 2 x 24 pill the frame draws between 3 and 4 panes.
  'shell.setChrome': defineCommand({ input: z.object({ mode: z.enum(['light', 'dark']) }).strict(), allow: ['ui'] })
} as const
