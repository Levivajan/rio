// State fields of the tabs module.
import type { ContainerSite, ContainerState } from '../containers'
import type { GroupColor } from '../groups'
import type { FolderId, ProfileId, SpaceId, SplitId, TabId } from '../types'

export type NodeRef = { kind: 'tab'; id: TabId } | { kind: 'folder'; id: FolderId }
export type TabSection = 'favorite' | 'pinned' | 'today'

export interface TabInit { id: TabId; profileId: ProfileId; spaceId: SpaceId | null; section: TabSection; url: string; title?: string; lastActiveAt?: number }

export interface TabsTabFields {
  id: TabId
  profileId: ProfileId
  spaceId: SpaceId | null
  section: TabSection
  parentId: FolderId | null
  url: string
  pinnedUrl: string | null
  offPinned: boolean
  title: string
  titleOverride: string | null
  /** A loaded Google Calendar pinned row's event line, "Event began 73m ago" or "Event at 4:30 PM", read from its
   *  page; null otherwise. */
  subtitle: string | null
  favicon: string | null
  /** The live page's icon color, #rrggbb (the selected favorite's ring); null without a live icon. */
  iconColor: string | null
  /** A favorite's Show Unread Badge (its menu): false hides the unread dot. */
  unreadBadge: boolean
  /** A Gmail row's unread count from its account's fresh feed answer; null without one. */
  mailUnread: number | null
  /** When that answer arrived, in milliseconds on the browser's clock (comparable only to titleAt); null without one. */
  mailAt: number | null
  /** A live Gmail row's last inbox count in its page's own title (gmailTitleUnread); null asleep or before one. */
  titleUnread: number | null
  /** When that title count last changed, on mailAt's clock; null without one. */
  titleAt: number | null
  customIcon: string | null
  muted: boolean
  lastActiveAt: number
  splitId: SplitId | null
  /** Its tab group: the group's rows sit next to each other in one list. Null for none; favorites have none. */
  groupId: string | null
  /** The container its pages load in; null for the profile's own cookies and site data. */
  containerId: string | null
  internal: boolean
}
export function defaultTabsTab(init: TabInit): TabsTabFields {
  return {
    id: init.id, profileId: init.profileId, spaceId: init.spaceId, section: init.section, parentId: null, url: init.url,
    pinnedUrl: null, offPinned: false, title: init.title ?? '', titleOverride: null, subtitle: null, favicon: null, iconColor: null, unreadBadge: true, mailUnread: null, mailAt: null, titleUnread: null, titleAt: null, customIcon: null, muted: false,
    lastActiveAt: init.lastActiveAt ?? 0, splitId: null, groupId: null, containerId: null, internal: init.url.startsWith('rio:')
  }
}

/** `containerId`: what the space's new tabs open in; null for the profile's own data. */
export interface TabsSpaceFields { pinned: NodeRef[]; today: TabId[]; pinnedCollapsed: boolean; containerId: string | null }
export const defaultTabsSpace = (): TabsSpaceFields => ({ pinned: [], today: [], pinnedCollapsed: false, containerId: null })

/** A main menu command's ask of the sidebar (Tabs ▸ New Folder…, Reveal Tab in Sidebar): `seq` grows with each ask, so the
 * same ask twice acts twice. `rename` puts the row in inline rename, `reveal` scrolls it into view. */
/** `floating`: the floating sidebar was open when the ask came, so its list answers it rather than the docked one's. */
export interface SidebarRequest { seq: number; kind: 'rename' | 'reveal' | 'renameSpace'; nodeId: string; floating?: boolean }
export interface TabsWindowFields { activeTabId: TabId | null; sidebarRequest: SidebarRequest | null }
export const defaultTabsWindow = (): TabsWindowFields => ({ activeTabId: null, sidebarRequest: null })

export interface FolderState { id: FolderId; spaceId: SpaceId; name: string; icon: string | null; collapsed: boolean; children: NodeRef[] }
export interface TabGroupState { id: string; spaceId: SpaceId; name: string; color: GroupColor; collapsed: boolean }
/** `containers` and `containerSites` are the lists of each profile, in the order the menus show. */
export interface TabsTopFields {
  favorites: Record<ProfileId, TabId[]>
  folders: Record<FolderId, FolderState>
  groups: Record<string, TabGroupState>
  containers: Record<ProfileId, ContainerState[]>
  containerSites: Record<ProfileId, ContainerSite[]>
}
export const defaultTabsTop = (): TabsTopFields => ({ favorites: {}, folders: {}, groups: {}, containers: {}, containerSites: {} })
