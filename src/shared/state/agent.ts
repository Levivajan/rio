// State fields of the agent module (beta.agentControl). The browser publishes them; with the switch off they stay
// at their defaults.
import type { SpaceId, TabId } from '../types'

/** Why a held action waits for a click: a checkout, a sign-in or password form, a banking site, files the page would
 * get, a file it would save here, or something the agent asked the user to do themselves. */
export const AGENT_PAUSE_REASONS = ['purchase', 'sign-in', 'bank', 'upload', 'download', 'handoff'] as const
export type AgentPauseReason = (typeof AGENT_PAUSE_REASONS)[number]

/** `icon` is the agent's own app icon as a data:image/png URL, when the browser found one (agentIcon checks it). `from`
 * is who is really asking, as the kernel and the code signature report it ('Terminal', '/tmp/tool in Terminal'), and
 * `newCaller` is true when another program was allowed under the same client name before. `alwaysApp` is the name of the
 * verified app the caller runs inside, which the sheet offers to always allow; absent for any other caller. `kind` is
 * 'history' when it asks to read the space's history, which is never always allowed. */
export interface AgentRequest {
  id: string
  kind?: 'space' | 'history'
  client: string
  spaceId: SpaceId
  spaceName: string
  icon?: string
  from?: string
  newCaller?: boolean
  alwaysApp?: string
}
/** While `paused`: `pauseId` is this pause's own id for agent.resume, `action` the tool and `target` what the card
 * names ('click "Place order" (e4) on shop.example'); for a handoff `target` is what the agent asks the user to do. */
export interface AgentHold {
  client: string
  paused: AgentPauseReason | null
  pauseId?: string | null
  action: string | null
  target?: string | null
  icon?: string
}
export interface AgentLogEntry { at: number; action: string; target: string; outcome: string }
/** `spaces` are the ones it may use now. */
export interface AgentSession { id: string; client: string; startedAt: number; endedAt: number | null; spaces?: SpaceId[]; log: AgentLogEntry[] }
/** What an agent does now, for the sidebar's card: "Clicking" on a tab, or on none (`tabId` null, or a page with no
 * window). It stays a few seconds after the call. */
export interface AgentWorking { sessionId: string; client: string; tabId: TabId | null; text: string; paused: boolean; icon?: string }
/** A verified app a space always lets in, remembered by its signature's team and its bundle id. */
export interface AgentAlwaysRow { teamId: string; bundleId: string; name: string; spaceId: SpaceId }

/** An agent found on this Mac: 'added' starts this Rio's tool, 'other' an older place of it, 'unreadable' is a file Rio
 * can't change safely, with `manual` to copy into it. */
export interface AgentSetupRow {
  id: string
  name: string
  state: 'absent' | 'added' | 'other' | 'unreadable'
  files: string[]
  after: string
  manual: string
  icon: string
}
/** The lines of one file that change, from line `line`. `made` is a file that isn't there yet. */
export interface AgentSetupChange { path: string; made: boolean; line: number; removed: string; added: string }
export interface AgentSetupPlan { changes: AgentSetupChange[]; token: string }
/** What an agent noted about a site. */
export interface AgentNote { site: string; text: string; at: number }

export interface AgentTopFields {
  agent: {
    /** The oldest request waiting for the approval sheet. */
    request: AgentRequest | null
    /** Tabs an agent holds: a ring and the agent's name on the row, Stop in the URL pill. */
    holds: Record<TabId, AgentHold>
    /** One row per session at work. */
    working: AgentWorking[]
    /** This run's sessions, newest first, for the Library's action log. */
    sessions: AgentSession[]
    /** The apps this profile's spaces always let in, for Settings. Kept while the switch is off. */
    alwaysAllowed: AgentAlwaysRow[]
  }
}
export const defaultAgentTop = (): AgentTopFields => ({ agent: { request: null, holds: {}, working: [], sessions: [], alwaysAllowed: [] } })

/** The largest icon the sheet draws, in PNG bytes. The browser sends a 64 x 64 PNG (kAgentIconMaxBytes in C++). */
export const AGENT_ICON_MAX_BYTES = 32 * 1024
const PNG_URL = 'data:image/png;base64,'
const PNG_SIGNATURE = [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]

/** `url` when it is a base64 PNG data URL of at most AGENT_ICON_MAX_BYTES that starts with PNG's signature, else null. */
export function agentIcon(url: unknown): string | null {
  if (typeof url !== 'string' || !url.startsWith(PNG_URL)) return null
  const data = url.slice(PNG_URL.length)
  if (data.length % 4 !== 0 || !/^[A-Za-z0-9+/]+={0,2}$/.test(data)) return null
  const bytes = (data.length / 4) * 3 - (data.endsWith('==') ? 2 : data.endsWith('=') ? 1 : 0)
  if (bytes < PNG_SIGNATURE.length || bytes > AGENT_ICON_MAX_BYTES) return null
  const head = atob(data.slice(0, 12))
  return PNG_SIGNATURE.every((b, i) => head.charCodeAt(i) === b) ? url : null
}
