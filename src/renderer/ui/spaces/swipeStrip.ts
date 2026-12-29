// The space swipe's strip: what slides, where, and the color blend, as pure
// rules. A neighbour in the same profile slides only its space pane (the favorites belong to the profile and stay). A
// neighbour in another profile slides the whole strip: the favorites ride with the current pane, and the
// neighbour draws its own favorites, name, pinned and Today rows from spacePreviews (data the browser reads from that
// profile's model), lifted to the favorites' top. The blend follows the same travel through the settle and the spring
// back, so the window's color never steps.
import type { CluState, SpacePreview } from '../../../shared/state'
import { LOOK } from '../../../shared/look/tokens'

/**
 * The gap between two spaces in the strip, in px (about 15 pt between one space's
 * favorites and the next one's). The slider clips one sidebar inset past each edge of the panel, so a gap of two insets
 * keeps the neighbour wholly outside the clip at rest: it enters from the clipped edge with the drag and leaves the
 * same way on a cancel, never showing its first inset at the start. A swipe's width (`SwipeView.width`) is the panel's
 * width plus this gap, so one full step moves the strip by exactly one pitch.
 */
export const STRIP_GAP = 2 * LOOK.sidebar.inset

/** A transform `n` pitches along the strip: `n` panel widths plus `n` gaps. */
export function stripShift(n: number): string {
  return `translateX(calc(${n * 100}% + ${n * STRIP_GAP}px))`
}

/** Whether `peer` is a space of another profile than `spaceId` (the switch swaps windows). */
export function crossProfile(s: CluState, spaceId: string, peer: string | null): boolean {
  if (!peer || peer === spaceId) return false
  const from = s?.spaces?.[spaceId]?.profileId
  const to = s?.spaces?.[peer]?.profileId
  return !!from && !!to && from !== to
}

/** The pieces' offsets in px for a travel (positive toward the next space): the current pane, the neighbour beside
 *  it, and the favorites grid (null when it stays: a neighbour in the same profile). `width` is the swipe's width, one
 *  pitch of the strip (the panel's width plus STRIP_GAP). */
export function stripLayout(travel: number, width: number, cross: boolean): { current: number; peer: number; favorites: number | null } {
  const w = Number.isFinite(width) && width > 0 ? width : 0
  const t = Number.isFinite(travel) ? Math.max(-w, Math.min(w, travel)) : 0
  return { current: -t, peer: (t < 0 ? -w : w) - t, favorites: cross ? -t : null }
}

/** The blend toward the neighbour while a commit settles: from where the fingers left it (`share`) to 1. */
export function settleBlend(share: number, progress: number): number {
  const s = clamp01(share)
  return s + (1 - s) * clamp01(progress)
}

/** The blend toward the neighbour while a cancel springs back: from `share` to 0. */
export function springBlend(share: number, progress: number): number {
  return clamp01(share) * (1 - clamp01(progress))
}

/** After a same-profile switch landed mid-settle, the blend toward the space it left: what is left of the settle. */
export function leftBlend(share: number, progress: number): number {
  return (1 - clamp01(share)) * (1 - clamp01(progress))
}

/** The share of a step over which the page fades out: a quarter of the way
 *  shows no page, only the blended color, so the page is gone by then and back by the time a spring back rests. */
export const PAGE_FADE_SHARE = 0.25

/** The page's opacity for a blend toward the neighbour (0 at rest, 1 at the neighbour). */
export function pageFade(blend: number): number {
  return 1 - Math.min(1, clamp01(blend) / PAGE_FADE_SHARE)
}

/** How long a commit into another profile waits for the window swap (the browser's paint cap is 5 s) before it
 *  springs back. */
export const HANDOFF_WAIT_MS = 5500

function clamp01(n: number): number {
  return Number.isFinite(n) ? Math.max(0, Math.min(1, Math.abs(n))) : 0
}

const lenses = new Map<string, (s: CluState) => CluState>()

/**
 * The state as the neighbour's own window would draw it: its profile's favorites, the space's pinned and Today lists,
 * its rows and folders, and the window on that space with its selected row. Memoized per state object, so a selector
 * sees the same object until the state changes. Without a preview (the profile is not loaded) it draws what the state
 * already holds for that space: its name and New Tab, in the browser.
 */
export function previewLens(spaceId: string, windowId: string): (s: CluState) => CluState {
  const key = `${windowId}\u0000${spaceId}`
  const known = lenses.get(key)
  if (known) return known
  const memo = new WeakMap<CluState, CluState>()
  const lens = (s: CluState): CluState => {
    const hit = memo.get(s)
    if (hit) return hit
    const next = applyPreview(s, spaceId, windowId, s.spacePreviews?.[spaceId])
    memo.set(s, next)
    return next
  }
  if (lenses.size > 32) lenses.clear()
  lenses.set(key, lens)
  return lens
}

function applyPreview(s: CluState, spaceId: string, windowId: string, p: SpacePreview | undefined): CluState {
  const space = s.spaces[spaceId]
  const win = s.windows[windowId]
  if (!space || !win) return s
  const profileId = p?.profileId ?? space.profileId
  return {
    ...s,
    tabs: p ? { ...s.tabs, ...p.tabs } : s.tabs,
    folders: p ? { ...s.folders, ...p.folders } : s.folders,
    groups: p ? { ...s.groups, ...p.groups } : s.groups,
    favorites: { ...s.favorites, [profileId]: p?.favorites ?? s.favorites[profileId] ?? [] },
    spaces: p ? { ...s.spaces, [spaceId]: { ...space, pinned: p.pinned, today: p.today, pinnedCollapsed: p.pinnedCollapsed } } : s.spaces,
    windows: { ...s.windows, [windowId]: { ...win, activeSpaceId: spaceId, activeTabId: p?.activeTabId ?? null } }
  }
}
