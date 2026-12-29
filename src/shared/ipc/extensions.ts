// Contract for the extensions module.
import { empty, id, int, rect, str, z } from '../schema'
import type { FilterListStatus } from '../filterLists'
import { defineCommand, out } from './define'

// `pinned`: the action shows in the URL field; every extension is listed in the extensions menu.
export interface ExtensionInfo { id: string; name: string; version: string; enabled: boolean; icon: string | null; hasAction: boolean; hasOptions: boolean; permissions: string[]; pinned: boolean }
const extensionId = () => str(64).regex(/^[a-p]{32}$/)

export const extensionsIpc = {
  'blocking.setSiteEnabled': defineCommand({ input: z.object({ tabId: id(), enabled: z.boolean() }).strict() }),
  // The filter lists the user added (the setting blocking.lists): how each does, and reading them all again now.
  'blocking.listStatus': defineCommand({ input: empty(), output: out<FilterListStatus[]>(), allow: ['internal:settings'] }),
  'blocking.updateLists': defineCommand({ input: empty(), allow: ['internal:settings'] }),
  // The Mini window toolbar has the button too.
  'siteControls.open': defineCommand({ input: z.object({ anchor: rect() }).strict(), allow: ['ui', 'mini-ui'] }),
  // The panel's Share tile and the copy toast's share button: macOS's share picker for the
  // page's URL, at `anchor` (the tile, frame coordinates); no anchor points it at the toast.
  'siteControls.share': defineCommand({ input: z.object({ anchor: rect().optional() }).strict(), allow: ['overlay'] }),
  // The panel's Screenshot tile: Chromium's own region capture on the page, which copies the shot and offers
  // to save it.
  // The Developer Mode strip's capture button runs it too.
  'siteControls.screenshot': defineCommand({ input: empty(), allow: ['overlay', 'ui', 'mini-ui'] }),
  // Developer Mode for the site of row `tabId`: the Developer Mode row in Site controls. Stored per site, on
  // by default for localhost and 127.0.0.1.
  'siteControls.setDevMode': defineCommand({ input: z.object({ tabId: id(), on: z.boolean() }).strict(), allow: ['overlay'] }),
  // The row under it, Refresh without cache (shown while Developer Mode or itself is on; the reload button's menu has it
  // for every site): every reload of the site skips the cache.
  'siteControls.setIgnoreCache': defineCommand({ input: z.object({ tabId: id(), on: z.boolean() }).strict(), allow: ['overlay'] }),
  // The Developer Mode strip's tools on the page the window shows: DevTools on its console or its last panel, the
  // element picker, and capture window (the visible page at once).
  'siteControls.devTool': defineCommand({ input: z.object({ tool: z.enum(['capture', 'console', 'network', 'inspect']) }).strict(), allow: ['ui', 'mini-ui'] }),
  // The URL field's blocked pop-up sign: the list of the pop-ups page `tabId` asked for and did not get, at `anchor`. With a Peek open
  // these three act on its page, and `tabId` is the tab under it.
  'siteControls.openPopups': defineCommand({ input: z.object({ tabId: id(), anchor: rect() }).strict(), allow: ['ui', 'overlay'] }),
  // Opens one of them (`popupId`, from tabs[id].blockedPopups) as the page asked for it, or all of them.
  'siteControls.showPopups': defineCommand({ input: z.object({ tabId: id(), popupId: int(0, 2147483647).optional() }).strict(), allow: ['overlay'] }),
  // Always allow: Chromium's pop-up setting for the page's site, then the ones it blocked.
  'siteControls.allowPopups': defineCommand({ input: z.object({ tabId: id() }).strict(), allow: ['overlay'] }),
  // The panel's Secure lock: Chromium's certificate viewer for the page the window shows. `rejected` with reason
  // `no-certificate` when the page has none.
  'siteControls.showCertificate': defineCommand({ input: z.object({ tabId: id() }).strict(), allow: ['overlay'] }),
  // The panel's Capture text tile: Chromium's region selection on the page; macOS reads the text in the
  // region and it goes to the clipboard with a toast.
  'siteControls.captureText': defineCommand({ input: empty(), allow: ['overlay'] }),
  'extensions.list': defineCommand({ input: z.object({ profileId: id() }).strict(), output: out<ExtensionInfo[]>(), allow: ['ui', 'overlay', 'internal:extensions'] }),
  'extensions.remove': defineCommand({ input: z.object({ profileId: id(), id: extensionId() }).strict(), allow: ['ui', 'overlay', 'internal:extensions'] }),
  'extensions.openOptions': defineCommand({ input: z.object({ profileId: id(), id: extensionId() }).strict(), allow: ['ui', 'overlay', 'internal:extensions'] }),
  'extensions.setEnabled': defineCommand({ input: z.object({ profileId: id(), id: extensionId(), enabled: z.boolean() }).strict(), allow: ['ui', 'overlay', 'internal:extensions'] }),
  'extensions.pageProfile': defineCommand({ input: empty(), output: out<{ profileId: string | null }>(), allow: ['internal:extensions'] }),
  'extensions.openStore': defineCommand({ input: empty(), allow: ['internal:extensions'] }),
  // The import summary's Reinstall button: Chromium's own Web Store install prompt for `id` over the
  // window (the dialog "Add to Chrome" shows). Resolves once it is installed (or already was); `rejected` with reason
  // `cancelled` when the user says no, `failed` when the store or the install fails.
  'extensions.installFromStore': defineCommand({ input: z.object({ id: extensionId() }).strict(), allow: ['ui', 'internal:settings'] }),
  'extensions.respondInstall': defineCommand({ input: z.object({ requestId: id(), allow: z.boolean() }).strict(), allow: ['overlay'] }),
  // The action row and the extensions menu: the window's own profile, the action runs on the page
  // the window shows, and its popup hangs from `anchor` (the clicked button, frame or overlay coordinates).
  'extensions.runAction': defineCommand({ input: z.object({ id: extensionId(), anchor: rect() }).strict(), allow: ['ui', 'overlay', 'mini-ui'] }),
  // The menu of extension `id`'s action, as a right-click on its toolbar button in Chromium: Options, its site access,
  // Unpin or Pin, Remove, Manage Extension. `light`: the calling chrome is light, so the native menu is too.
  'extensions.openActionMenu': defineCommand({ input: z.object({ id: extensionId(), anchor: rect(), light: z.boolean() }).strict(), allow: ['ui', 'overlay'] }),
  'extensions.setPinned': defineCommand({ input: z.object({ id: extensionId(), pinned: z.boolean() }).strict(), allow: ['ui', 'overlay'] }),
  'extensions.openMenu': defineCommand({ input: z.object({ anchor: rect() }).strict(), allow: ['ui', 'overlay', 'mini-ui'] })
} as const
