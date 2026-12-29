// Contract for the tabs module. create, activate, close and openMenu are seeded.
import { MAX_BULK } from '../tabs'
import { empty, id, rect, str, url, z } from '../schema'
import { anchor, dropTarget, optionalTab } from './common'
import { defineCommand, out } from './define'

const bulkAction = z.enum(['archive', 'close', 'copyUrls', 'copyUrlsMarkdown', 'addToSplit'])

export const tabsIpc = {
  'tabs.create': defineCommand({ input: z.object({ spaceId: id().optional(), url: url(), activate: z.boolean().optional() }).strict(), output: out<{ tabId: string }>() }),
  'tabs.activate': defineCommand({ input: z.object({ tabId: id() }).strict() }),
  'tabs.close': defineCommand({ input: optionalTab() }),
  /** `background` leaves the tab on screen where it is: the copy is a row below it, which loads when it is picked. */
  'tabs.duplicate': defineCommand({ input: z.object({ tabId: id().optional(), background: z.boolean().optional() }).strict() }),
  'tabs.setMuted': defineCommand({ input: z.object({ tabId: id(), muted: z.boolean() }).strict() }),
  'tabs.rename': defineCommand({ input: z.object({ nodeId: id(), title: str(200) }).strict() }),
  'tabs.setIcon': defineCommand({ input: z.object({ nodeId: id(), icon: str(32).nullable() }).strict() }),
  /** `ask` shows the cross-profile confirm in the overlay instead of answering needs-confirmation. `drop` marks a
   * sidebar drag's drop that lands where the drag did not already tick (tabs.dragHaptic): it ticks the trackpad
   * (Advanced's tabs.reorderHaptic). */
  'tabs.move': defineCommand({
    input: z.object({ nodeId: id(), target: dropTarget(), confirmed: z.boolean().optional(), ask: z.boolean().optional(), drop: z.boolean().optional() }).strict(),
    output: out<{ status: 'moved' } | { status: 'needs-confirmation'; reason: 'cross-profile' }>()
  }),
  /** Multi-select actions on 1..200 tabs, in the given order. A move lands them together (TabStore.moveMany); `ask`
   * and `drop` work as in tabs.move. `tidy`: the tabs are Today of one space in a new order, and a toast's Undo puts the
   * old one back. */
  'tabs.bulk': defineCommand({
    input: z.union([
      z.object({ tabIds: z.array(id()).min(1).max(MAX_BULK), action: bulkAction }).strict(),
      z.object({ tabIds: z.array(id()).min(1).max(MAX_BULK), action: z.literal('move'), target: dropTarget(), confirmed: z.boolean().optional(), ask: z.boolean().optional(), drop: z.boolean().optional(), tidy: z.boolean().optional() }).strict()
    ]),
    output: out<{ status: 'done' | 'moved' } | { status: 'needs-confirmation'; reason: 'cross-profile' }>()
  }),
  /** A sidebar drag's drop target moved into a new slot: the trackpad's alignment tick, unless Advanced's
   * tabs.reorderHaptic is off, and at most one a frame. */
  'tabs.dragHaptic': defineCommand({ input: empty(), allow: ['ui'] }),
  /** Tidy Today with the on-device model (ai.tidyTabs): the browser asks rio-ai to group the space's Today tabs by
   * topic and moves them into that order. `no-model` when the Mac has no model; the sidebar then uses its rules. With
   * `preview` nothing moves: `preview` lists the topics with their tabs in tidy order for the sidebar's Cancel / Tidy
   * card, which applies them with one tabs.bulk move. */
  'tabs.tidyToday': defineCommand({
    input: z.object({ spaceId: id(), preview: z.boolean().optional() }).strict(),
    output: out<{ status: 'tidied' | 'unchanged' | 'no-model' } | { status: 'preview'; groups: { topic: string; tabIds: string[] }[] }>()
  }),
  'tabs.togglePin': defineCommand({ input: optionalTab() }),
  'tabs.resetToPinned': defineCommand({ input: z.object({ tabId: id() }).strict() }),
  'tabs.setPinnedUrl': defineCommand({ input: z.object({ tabId: id(), url: url() }).strict() }),
  'tabs.delete': defineCommand({ input: z.object({ nodeId: id() }).strict() }),
  'tabs.toNewWindow': defineCommand({ input: z.object({ tabId: id() }).strict() }),
  'tabs.openMenu': defineCommand({
    input: z
      .object({
        /** `reload`: the reload button's right-click menu; `address`: the URL pill's and the toolbar field's. */
        menu: z.enum(['row', 'empty', 'new', 'more', 'space', 'split', 'group', 'reload', 'address']),
        nodeId: id().optional(),
        tabIds: z.array(id()).max(MAX_BULK).optional(),
        anchor: anchor(),
        openedFrom: id().optional(),
        /** The caller's chrome set is light: the native menu draws light on a light space. */
        light: z.boolean().optional()
      })
      .strict(),
    output: out<{ rename: string | null }>()
  }),
  /** Hover card: a row rect shows the card for that tab beside the sidebar; a null tabId hides it. */
  /** The row hover card; `held`: the overlay holds Gmail's card open while the pointer is on it, and false
   *  closes it. `growing`: the open preview card's grow animation started, so its live page lands once the
   *  card has grown in. */
  'tabs.hover': defineCommand({ input: z.object({ tabId: id().nullable(), anchor: rect().optional(), held: z.boolean().optional(), growing: z.boolean().optional() }).strict() }),
  /** A message row of Gmail's card opens the message (a mail.google.com URL) in that row's own tab. */
  'tabs.openMail': defineCommand({ input: z.object({ tabId: id(), url: url() }).strict() }),
  /** The collapsed-folder popover: the frame opens it at `rect` beside the sidebar; the overlay holds it while the
   *  pointer is over it (`held`); a null folderId closes it unless it is held. */
  'folders.peek': defineCommand({ input: z.object({ folderId: id().nullable(), rect: rect().optional(), held: z.boolean().optional() }).strict() }),
  'folders.create': defineCommand({ input: z.object({ spaceId: id(), parentId: id().nullable().optional() }).strict(), output: out<{ folderId: string }>() }),
  /** Live Folders (the space menu's Live Folders ▸): a pinned folder that follows a public feed, `source` being a feed
   *  URL or a GitHub "owner/repo". A source that names no feed answers bad-payload. */
  'folders.createLive': defineCommand({
    input: z.object({ spaceId: id(), kind: z.enum(['feed', 'githubReleases', 'githubCommits']), source: str(2048) }).strict(),
    output: out<{ folderId: string }>()
  }),
  'folders.setCollapsed': defineCommand({ input: z.object({ folderId: id(), collapsed: z.boolean() }).strict() }),
  'folders.delete': defineCommand({ input: z.object({ folderId: id() }).strict() }),
  'sections.setPinnedCollapsed': defineCommand({ input: z.object({ spaceId: id(), collapsed: z.boolean() }).strict() })
} as const
