// The swipe's foreground blend: the parts of the frame that stay still during a space
// swipe (the top row, the URL pill, a profile's favorites, the footer, toolbar mode's band) draw with tokens that
// blend from the shown space's values to the target's with the swipe's fraction, exactly like the background, so a
// dark space's light text never flips at the end of the swipe. Each space's pane wears its own space's tokens
// (spaceChromeOf, SpaceSlider), so the two sides are read off the panes. Written to the frame element's style per drag
// frame, no React render.
import type { SwipeBlend } from './swipeBlend'

/** The tokens the still parts draw their text, glyphs and fills with. */
export const INK_TOKENS = [
  '--ink',
  '--ink-2',
  '--ink3',
  '--glyph',
  '--glyph-inactive',
  '--glyph-disabled',
  '--label',
  '--text-on-tint',
  '--pill-text',
  '--pill-placeholder',
  '--loading-ink',
  '--loading-track',
  '--drag-hint',
  '--item-bg',
  '--item-hover',
  '--favorite-hover',
  '--pill-hover',
  '--button-hover',
  '--row-hover',
  '--row-current',
  '--row-pressed',
  '--divider',
  '--today-divider',
  '--separator',
  '--tint',
  // The veil of the page card under a fading page.
  '--page-bg',
  '--accent',
  '--accent-strong',
  '--accent-glyph'
] as const

export type Ink = Partial<Record<(typeof INK_TOKENS)[number], string>>

/** One token `fraction` of the way from `from` (the space the window shows) to `to` (the swipe's target). */
export function mixToken(from: string, to: string, fraction: number): string {
  const f = Number.isFinite(fraction) ? Math.max(0, Math.min(1, Math.abs(fraction))) : 0
  if (!from || !to || from === to) return from || to
  if (f === 0) return from
  if (f === 1) return to
  return `color-mix(in srgb, ${from} ${Math.round((1 - f) * 1000) / 10}%, ${to})`
}

/** The tokens an element draws with (a space's pane wears its space's); empty when it has none (no style engine). */
export function readInk(el: Element): Ink {
  const style = getComputedStyle(el)
  const ink: Ink = {}
  for (const token of INK_TOKENS) {
    const value = style.getPropertyValue(token).trim()
    if (value) ink[token] = value
  }
  return ink
}

/** Writes the blend on `frame`; a token one side lacks falls back to the stylesheet's. */
export function writeInk(frame: HTMLElement, from: Ink, to: Ink, fraction: number): void {
  for (const token of INK_TOKENS) {
    const a = from[token]
    const b = to[token]
    if (a && b) frame.style.setProperty(token, mixToken(a, b, fraction))
    else frame.style.removeProperty(token)
  }
}

export function clearInk(frame: HTMLElement): void {
  for (const token of INK_TOKENS) frame.style.removeProperty(token)
}

const paneOf = (frame: HTMLElement, spaceId: string) =>
  frame.querySelector<HTMLElement>(`.clu-sidebar .clu-space-panel[data-space-panel="${CSS.escape(spaceId)}"]`)

/**
 * Follows the swipe blend on `frame`: the space the window shows is the one its sidebar draws (data-active-space, the
 * same render as the panes; the state mirror runs a frame ahead of it). The two sides' tokens are read once per
 * pair of spaces (a style read per drag frame would force a layout), as soon as both panes are in the strip. Returns
 * the handler for each blend change.
 */
export function inkFollower(frame: HTMLElement): (blend: SwipeBlend | null) => void {
  const shown = () => frame.querySelector<HTMLElement>('.clu-sidebar[data-active-space]')?.dataset.activeSpace ?? null
  let key = ''
  let sides: { from: Ink; to: Ink } | null = null
  return (blend) => {
    const from = shown()
    if (!blend || !from || blend.targetSpaceId === from) {
      if (key) clearInk(frame)
      key = ''
      sides = null
      return
    }
    const next = `${from}\u0000${blend.targetSpaceId}`
    if (next !== key || !sides) {
      const a = paneOf(frame, from)
      const b = paneOf(frame, blend.targetSpaceId)
      // The neighbour's pane mounts a frame after the drag's first one: no blend until it is there (it starts at 0).
      if (!a || !b) return
      key = next
      sides = { from: readInk(a), to: readInk(b) }
    }
    writeInk(frame, sides.from, sides.to, blend.fraction)
  }
}
