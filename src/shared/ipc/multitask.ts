// Contract for the multitask module.
import { empty, id, int, url, z } from '../schema'
import { PEEK_NAV_ACTIONS } from '../multitask'
import { defineCommand } from './define'

export const multitaskIpc = {
  // The rail's Close Peek: always closes, ending a Capture on the Peek page.
  'peek.close': defineCommand({ input: empty() }),
  // A press on the under-peek scrim: closes, except while a Capture selects on the Peek page (a drag begun beside
  // the card lands here).
  'peek.scrimClose': defineCommand({ input: empty(), allow: ['overlay'] }),
  // A swipe over the scrim moves the card to the right: `x` px from its place, 0 to put it back.
  'peek.swipe': defineCommand({ input: z.object({ x: int(0, 4000) }).strict(), allow: ['overlay'] }),
  /** Open as tab. `inSource` (Cmd+click): the tab under the Peek loads the page instead, so a link from a pinned app
   *  stays in that app's tab; a new tab when that tab has no page. */
  'peek.expand': defineCommand({ input: z.object({ inSource: z.boolean().optional() }).strict() }),
  'peek.toSplit': defineCommand({ input: empty() }),
  'peek.nav': defineCommand({ input: z.object({ action: z.enum(PEEK_NAV_ACTIONS) }).strict() }),
  // The bar's Copy link: the Peek page's URL (edit.copyUrl would copy the tab under the Peek once the bar has focus).
  'peek.copyUrl': defineCommand({ input: empty(), allow: ['overlay'] }),
  // Reader in Peek (beta.peekReader): on reads the Peek page's article into windows[id].peek.reader and hides the page,
  // off shows the page again. Refused while the switch is off.
  'peek.reader': defineCommand({ input: z.object({ on: z.boolean() }).strict(), allow: ['overlay'] }),
  'peek.animationDone': defineCommand({ input: z.object({ seq: int(0, Number.MAX_SAFE_INTEGER) }).strict(), allow: ['overlay'] }),
  'mini.open': defineCommand({ input: z.object({ url: url().optional() }).strict(), allow: ['mini-ui'] }),
  'mini.moveToSpace': defineCommand({ input: z.object({ spaceId: id().optional(), confirmProfileChange: z.boolean().optional() }).strict(), allow: ['mini-ui'] }),
  'mini.pickSpace': defineCommand({ input: empty(), allow: ['mini-ui'] }),
  // The confirm strip's Cancel.
  'mini.cancelMove': defineCommand({ input: empty(), allow: ['mini-ui'] }),
  // The toolbar's Back (the Mini window has no Forward).
  'mini.back': defineCommand({ input: empty(), allow: ['mini-ui'] })
} as const
