// State fields of the spaces module.
import type { ProfileId, SpaceColor, SpaceIcon, SpaceId, TabId } from '../types'
import type { TabState } from '../state'
import type { FolderState, NodeRef, TabGroupState } from './tabs'

export interface SpaceInit { id: SpaceId; name: string; icon: SpaceIcon; color: SpaceColor; profileId: ProfileId; ephemeral: boolean }
/** Privacy per space (beta.spacePrivacy), set in the space editor and stored with the space. `archiveAfterHours` 0
 *  follows the profile's tabs.archiveAfterHours, -1 is never. */
export interface SpacePrivacy { blockThirdPartyCookies: boolean; keepNoHistory: boolean; archiveAfterHours: 0 | 12 | 24 | 168 | 720 | -1; allowAgents: boolean }
export const DEFAULT_SPACE_PRIVACY: SpacePrivacy = { blockThirdPartyCookies: false, keepNoHistory: false, archiveAfterHours: 0, allowAgents: true }
/** `privacy`: null or absent while the space keeps the defaults. */
export interface SpacesSpaceFields { id: SpaceId; name: string; icon: SpaceIcon; color: SpaceColor; profileId: ProfileId; ephemeral: boolean; privacy?: SpacePrivacy | null }
export const defaultSpacesSpace = (init: SpaceInit): SpacesSpaceFields => ({ ...init })

export interface ProfileInit { id: ProfileId; name: string; isDefault: boolean; ephemeral: boolean }
export interface SpacesProfileFields { id: ProfileId; name: string; isDefault: boolean; ephemeral: boolean }
export const defaultSpacesProfile = (init: ProfileInit): SpacesProfileFields => ({ ...init })

export interface SpacesWindowFields {
  activeSpaceId: SpaceId
  /** The last activeSpaceId change came while the window was hidden (a cross-profile switch shows it next): the
   *  sidebar lands on the space without a slide. */
  spaceJump: boolean
  /** Counts each time a switch hid or showed the window: a swipe parked for a cross-profile hand-off rests again
   *  once it changes. */
  switchTurns: number
  /** The page area holds the space color: a swipe switched spaces under it, or a cross-profile switch showed this
   *  window, and the page it shows has not painted yet. The frame's card shows the window's color meanwhile. */
  pageHeld: boolean
  swipe: { fraction: number; targetSpaceId: SpaceId | null } | null
  /** The frame's trackpad phases: `phased` once the device reports real phases, `lifts` counts finger lifts,
   *  `touches` counts gestures begun (phase began). */
  wheel: { phased: boolean; lifts: number; touches: number }
}
export const defaultSpacesWindow = (activeSpaceId: SpaceId): SpacesWindowFields => ({ activeSpaceId, spaceJump: false, switchTurns: 0, pageHeld: false, swipe: null, wheel: { phased: false, lifts: 0, touches: 0 } })

/** A neighbouring space of another profile, read from that profile's loaded model so a swipe draws its sidebar
 *  (favorites, pinned, Today, name, New Tab) beside the window's space before the switch swaps windows
 *. Its rows are only drawn, never acted on; `activeTabId` is that space's selected row. */
export interface SpacePreview {
  profileId: ProfileId
  favorites: TabId[]
  pinned: NodeRef[]
  today: TabId[]
  pinnedCollapsed: boolean
  activeTabId: TabId | null
  tabs: Record<TabId, TabState>
  folders: Record<string, FolderState>
  groups: Record<string, TabGroupState>
}
export interface SpacesTopFields { spaceOrder: SpaceId[]; spacePreviews: Record<SpaceId, SpacePreview> }
export const defaultSpacesTop = (): SpacesTopFields => ({ spaceOrder: [], spacePreviews: {} })
