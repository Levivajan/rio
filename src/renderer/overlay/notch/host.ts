// The overlay document as a notch host (chromium/clu/browser/notch): chrome://clu-overlay/?layer=top&host=notch&part=...
// is the top overlay of a Rio window shown in a borderless panel at the notch, rendering only its part.
import type { OverlaySurfaceState, TabState, CluState } from '../../../shared/state'
import type { MediaPosition } from '../../../shared/state/split'

export type NotchPart = 'command' | 'now-playing'
export interface NotchHost {
  part: NotchPart
  /** The panel grew out of a notch; false on a screen without one, where the bar drops from the top center. */
  notch: boolean
  /** Now playing's compact pill (the notch plus a wing each side), which keeps its size when the card opens. */
  pill: { width: number; height: number }
  /** The tab the browser picked for now playing (CluMediaCards::NowPlaying), or null. */
  tabId: string | null
}

const PILL = { width: 273, height: 32 }

function intParam(q: URLSearchParams, key: string, fallback: number, max: number): number {
  const n = Number(q.get(key))
  return Number.isInteger(n) && n > 0 && n <= max ? n : fallback
}

export function notchHost(search: string): NotchHost | null {
  const q = new URLSearchParams(search)
  if (q.get('host') !== 'notch') return null
  const part = q.get('part')
  if (part !== 'command' && part !== 'now-playing') return null
  return {
    part,
    notch: q.get('notch') !== '0',
    pill: { width: intParam(q, 'pw', PILL.width, 800), height: intParam(q, 'ph', PILL.height, 64) },
    tabId: /^[0-9a-f-]{36}$/i.test(q.get('tab') ?? '') ? q.get('tab') : null
  }
}

/** The command bar session the browser opened for the notch panel ("host": "notch" in its props). */
export function isNotchSurface(instance: OverlaySurfaceState): boolean {
  const props = instance.props
  return typeof props === 'object' && props !== null && !Array.isArray(props) && (props as Record<string, unknown>).host === 'notch'
}

/**
 * The tab now playing names: the one the browser picked (`tabId`, the same rule in C++), else a playing tab of this
 * window (the active tab first), else the media card's tab, which may be one paused from the card. Only this window's
 * tabs: its active space's and its profile's favorites.
 */
export function nowPlayingTab(s: CluState, windowId: string, tabId: string | null = null): TabState | undefined {
  const win = s.windows[windowId]
  if (!win) return undefined
  const picked = tabId ? s.tabs[tabId] : undefined
  if (picked) return picked
  const active = win.activeTabId ? s.tabs[win.activeTabId] : undefined
  if (active?.mediaPlaying) return active
  const profileId = s.spaces[win.activeSpaceId]?.profileId ?? active?.profileId
  const mine = (t: TabState) => t.spaceId === win.activeSpaceId || (t.spaceId === null && t.profileId === profileId)
  const playing = Object.values(s.tabs).find((t) => t.mediaPlaying && (t.audible || t.muted) && mine(t))
  if (playing) return playing
  return win.mediaTabId ? s.tabs[win.mediaTabId] : undefined
}

/** The playback position now, in ms, from the browser's last report moving at its rate; null without one. */
export function positionNow(p: MediaPosition | null, now: number): { positionMs: number; durationMs: number } | null {
  if (!p || !(p.durationMs > 0) || !Number.isFinite(p.positionMs)) return null
  const moved = p.rate > 0 && now > p.at ? (now - p.at) * p.rate : 0
  return { positionMs: Math.max(0, Math.min(p.durationMs, p.positionMs + moved)), durationMs: p.durationMs }
}

/** 61000 as "1:01", 3723000 as "1:02:03". */
export function formatTime(ms: number): string {
  const total = Math.max(0, Math.floor(ms / 1000))
  const h = Math.floor(total / 3600)
  const m = Math.floor((total % 3600) / 60)
  const sec = String(total % 60).padStart(2, '0')
  return h > 0 ? `${h}:${String(m).padStart(2, '0')}:${sec}` : `${m}:${sec}`
}

/** The site a tab plays from, for the card's second line ("YouTube Music" reads as music.youtube.com). */
export function siteOf(url: string): string {
  try {
    const u = new URL(url)
    return u.protocol === 'http:' || u.protocol === 'https:' ? u.hostname.replace(/^www\./, '') : ''
  } catch {
    return ''
  }
}
