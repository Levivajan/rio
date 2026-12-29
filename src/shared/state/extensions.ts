// State fields of the extensions module.
import type { ExtensionInfo } from '../ipc/extensions'
import type { CluState } from '../state'
import type { ReadingTabFields } from './reading'

/** `devMode`: the site is in Developer Mode, so the page card shows the developer strip above it. `ignoreCache`: the
 *  site's Refresh Without Cache is on, so every reload of it asks the network. */
export interface ExtensionsTabFields { site: string | null; blockedCount: number; blockingEnabled: boolean; devMode: boolean; ignoreCache: boolean }
export const defaultExtensionsTab = (): ExtensionsTabFields => ({ site: null, blockedCount: 0, blockingEnabled: true, devMode: false, ignoreCache: false })

/** A pop-up Chromium's pop-up blocker held back on the tab's page. */
export interface BlockedPopup { id: number; url: string }
/** On tab rows and on a Mini window's page (`miniPage`). */
export interface PopupsTabFields { blockedPopups: BlockedPopup[] }
export const defaultPopupsTab = (): PopupsTabFields => ({ blockedPopups: [] })

export interface ExtensionsProfileFields { extensions: ExtensionInfo[] }
export const defaultExtensionsProfile = (): ExtensionsProfileFields => ({ extensions: [] })

/** One extension's action for the page the window shows (Chromium's toolbar action): `icon` is a PNG data URL with the
 * badge drawn in, `badge` its text for screen readers, `enabled` false where the action does nothing on this page. */
export interface ActionButton { id: string; name: string; title: string; icon: string | null; badge: string; enabled: boolean; pinned: boolean }
/** What a window's URL field (the pinned ones), Site controls and extensions menu show, in the profile's pin order then
 * by name; null when the profile has no extension. */
export interface ActionRowState { profileId: string; actions: ActionButton[] }

export interface ExtensionsWindowFields {
  installPrompt: { requestId: string; name: string; iconUrl: string | null; permissions: string[]; warnUnsupported: boolean } | null
  actionRow: ActionRowState | null
  /** A Mini window's page fields (its page is not a tab); null in a main window. */
  miniPage: (ExtensionsTabFields & PopupsTabFields & Partial<ReadingTabFields>) | null
}
export const defaultExtensionsWindow = (): ExtensionsWindowFields => ({ installPrompt: null, actionRow: null, miniPage: null })

const pageFields = ({ site, blockedCount, blockingEnabled, devMode, ignoreCache }: ExtensionsTabFields): ExtensionsTabFields => ({ site, blockedCount, blockingEnabled, devMode, ignoreCache })

export type SiteControlsPage = { id: string; url: string } & ExtensionsTabFields

/** The profile the extensions menu names in its pill: the action row's, or with no extension (no row) the profile of
 * the window's space, so the menu still opens with its pill, Add Extension... and Manage Extensions.... */
export function extensionsMenuProfileId(s: CluState, windowId: string): string | null {
  const w = s.windows[windowId]
  if (!w) return null
  return w.actionRow?.profileId ?? s.spaces[w.activeSpaceId]?.profileId ?? null
}

const NO_POPUPS: BlockedPopup[] = []

/** The blocked pop-ups of page `tabId` while the window shows it: its active tab (the Peek's own while one covers it),
 *  or a Mini window's page. */
export function blockedPopupsOf(s: CluState, windowId: string, tabId: string | null): BlockedPopup[] {
  const w = s.windows[windowId]
  if (!w || !tabId) return NO_POPUPS
  if (w.mini) return (w.mini.tabId === tabId && w.miniPage?.blockedPopups) || NO_POPUPS
  if (w.activeTabId !== tabId) return NO_POPUPS
  return (w.peek ? w.peek.blockedPopups : s.tabs[tabId]?.blockedPopups) || NO_POPUPS
}

/** The page Site controls act on: a main window's active tab, or a Mini window's page. */
export function siteControlsPage(s: CluState, windowId: string): SiteControlsPage | null {
  const w = s.windows[windowId]
  if (!w) return null
  if (w.mini) return { id: w.mini.tabId, url: w.mini.url, ...pageFields(w.miniPage ?? defaultExtensionsTab()) }
  const tab = w.activeTabId ? s.tabs[w.activeTabId] : undefined
  return tab ? { id: tab.id, url: tab.url, ...pageFields(tab) } : null
}
