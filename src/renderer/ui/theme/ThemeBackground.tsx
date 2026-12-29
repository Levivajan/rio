// Frame background slot: the active space's theme (flat fill or gradient, grain),
// opaque. A space switch cross-fades it over 120 ms (none with reduced motion); during
// a sidebar swipe it follows the frame's swipe blend (swipeBlend.ts) toward the target, or windows[id].swipe without one. Edits to the shown space's theme (the
// picker's live preview) apply at once. The main color (first stop) is published as --tint (the empty page, tooltips);
// the color the sidebar sits on picks the frame's chrome set (useTintChrome: a pastel is light chrome in dark
// mode, a dark color dark chrome in light mode) and, with light chrome, a near-black in its hue as --ink.
import { useEffect, useLayoutEffect, useRef, type CSSProperties } from 'react'
import { clu } from '../../common/clu'
import { stateMirror } from '../../common/store'
import { useCluState, useWindowId } from '../../common/useCluState'
import { useReducedMotion } from '../../common/useReducedMotion'
import { chromeForTint, inkForTint } from '../../../shared/look/derive'
import type { ResolvedMode } from '../../../shared/theme/appearance'
import { glyphOnTint, hexToRgb, rgbToHex } from '../../../shared/theme/space'
import type { CluState } from '../../../shared/state'
import { CARD_GRAIN, grainAlpha, grainTileUrl } from './grain'
import { CROSS_FADE_MS, frameLayer, mainTint, sameLayer, sidebarTint, strongAccent, type LayerInput, type LayerSpace } from './layer'
import { getSwipeBlend, subscribeSwipeBlend, useSwipeTarget, type SwipeBlend } from './swipeBlend'
import { inkFollower } from './swipeInk'
import './theme.css'

const FADED = ['--clu-theme-c0', '--clu-theme-c1', '--clu-theme-c2', 'opacity']

function spaceOf(s: CluState, id: string | null | undefined): LayerSpace | undefined {
  const space = id ? s.spaces[id] : undefined
  return space ? { theme: space.theme, color: space.color } : undefined
}

/**
 * The swipe the frame's layer blends toward: the sidebar drag's own blend (the drag never round-trips to the
 * browser), else the browser's windows[id].swipe. A blend whose target is already the active space (the switch landed)
 * is over, so the switch's cross-fade finishes it.
 */
export function layerSwipe(s: CluState, windowId: string, blend: SwipeBlend | null): LayerInput['swipe'] {
  const w = s.windows[windowId]
  if (blend && blend.targetSpaceId !== w?.activeSpaceId) return { target: spaceOf(s, blend.targetSpaceId), fraction: blend.fraction }
  if (blend) return null
  return w?.swipe ? { target: spaceOf(s, w.swipe.targetSpaceId), fraction: w.swipe.fraction } : null
}

/**
 * What one space wears on its own: the chrome set its tint picks and the per-space tokens
 * ThemeBackground puts on the root for the active space (--tint, --ink, the accents). A pane of the sidebar strip wears
 * its own space's, so a dark space's light text is light as it swipes in. Null in a private window (its frame keeps one
 * dark set) and for an unknown space.
 */
export interface SpaceChrome {
  chrome: ResolvedMode
  vars: Record<string, string>
}

export function spaceChromeOf(s: CluState, spaceId: string | null | undefined, windowId: string): SpaceChrome | null {
  const w = s.windows[windowId]
  const space = spaceId ? s.spaces[spaceId] : undefined
  const look = spaceOf(s, spaceId)
  if (!w || w.private || !space || !look) return null
  const resolved = s.app.appearance.resolved
  const layer = frameLayer({ active: look, swipe: null, resolved, reduceTransparency: s.app.appearance.reduceTransparency, focused: w.focused })
  const rgb = hexToRgb(sidebarTint(layer.stops, look.theme?.colors.length ?? 0))
  const chrome = rgb ? chromeForTint(rgb, resolved) : resolved
  const vars: Record<string, string> = {}
  const tint = mainTint(layer)
  if (hexToRgb(tint)) vars['--tint'] = tint
  if (rgb && chrome === 'light') vars['--ink'] = inkForTint(rgb)
  if (space.accent) {
    vars['--accent'] = space.accent
    const strong = strongAccent(space.accent, resolved === 'light')
    if (strong) vars['--accent-strong'] = strong
    const a = hexToRgb(space.accent)
    if (a && rgb) vars['--accent-glyph'] = rgbToHex(glyphOnTint(a, rgb))
  }
  return { chrome, vars }
}

export const sameSpaceChrome = (a: SpaceChrome | null, b: SpaceChrome | null): boolean => JSON.stringify(a) === JSON.stringify(b)

/** The chrome set the frame wears for the active space's tint; the frame's App applies it as data-theme. */
export function useTintChrome(): ResolvedMode {
  const windowId = useWindowId() ?? ''
  return useCluState((s) => {
    const resolved = s.app.appearance.resolved
    const w = s.windows[windowId]
    const active = spaceOf(s, w?.activeSpaceId)
    const layer = frameLayer({ active, swipe: null, resolved, reduceTransparency: s.app.appearance.reduceTransparency, focused: w?.focused ?? false })
    const rgb = hexToRgb(sidebarTint(layer.stops, active?.theme?.colors.length ?? 0))
    return rgb ? chromeForTint(rgb, resolved) : resolved
  })
}

/**
 * Tells the browser the frame's chrome set, so the two-pane split's native pill (Chromium's resize area) takes
 * the color split.css gives the frame's pill between 3 and 4 panes. Sent when it changes; `enabled` is false in the
 * Mini window, which never splits.
 */
export function usePublishChrome(chrome: ResolvedMode, enabled: boolean): void {
  useEffect(() => {
    if (enabled) void clu().shell.setChrome({ mode: chrome })
  }, [chrome, enabled])
}

function layerOf(s: CluState, windowId: string, blend: SwipeBlend | null) {
  const w = s.windows[windowId]
  return frameLayer({
    active: spaceOf(s, w?.activeSpaceId),
    swipe: layerSwipe(s, windowId, blend),
    resolved: s.app.appearance.resolved,
    reduceTransparency: s.app.appearance.reduceTransparency,
    focused: w?.focused ?? false
  })
}

export function ThemeBackground() {
  const windowId = useWindowId() ?? ''
  const reduced = useReducedMotion()
  // Renders when the drag's target changes; each drag frame writes the blend to the style below without a render.
  useSwipeTarget()
  const blend = getSwipeBlend()
  const layer = useCluState((s) => layerOf(s, windowId, blend), sameLayer)
  const swiping = useCluState((s) => !!layerSwipe(s, windowId, blend))
  // A swipe toward another space keeps the diagonal; three colors at rest take the corner layout.
  const colors = useCluState((s) => {
    const w = s.windows[windowId]
    return layerSwipe(s, windowId, blend) ? 0 : (s.spaces[w?.activeSpaceId ?? '']?.theme?.colors.length ?? 0)
  })
  const spaceId = useCluState((s) => s.windows[windowId]?.activeSpaceId ?? null)
  // The cross-fade runs for a space switch only; the render that sees the new space starts it.
  const shown = useRef(spaceId)
  const fadeUntil = useRef(0)
  if (shown.current !== spaceId) {
    shown.current = spaceId
    fadeUntil.current = performance.now() + CROSS_FADE_MS
  }
  const accent = useCluState((s) => {
    const spaceId = s.windows[windowId]?.activeSpaceId
    return spaceId ? s.spaces[spaceId]?.accent : undefined
  })

  const tint = mainTint(layer)
  const sidebar = sidebarTint(layer.stops, colors)
  const light = useCluState((s) => s.app.appearance.resolved === 'light')
  useEffect(() => {
    const root = document.documentElement.style
    if (accent) root.setProperty('--accent', accent)
    const strong = accent ? strongAccent(accent, light) : null
    if (strong) root.setProperty('--accent-strong', strong)
    else root.removeProperty('--accent-strong')
  }, [accent, light])
  useEffect(() => {
    const root = document.documentElement.style
    if (hexToRgb(tint)) root.setProperty('--tint', tint)
    const rgb = hexToRgb(sidebar)
    if (!rgb) return
    // The chrome follows the color, not macOS: a pastel sidebar gets dark text in dark mode too, a dark
    // color keeps light text in light mode.
    if (chromeForTint(rgb, light ? 'light' : 'dark') === 'light') root.setProperty('--ink', inkForTint(rgb))
    else root.removeProperty('--ink')
  }, [tint, sidebar, light])

  // Glyphs drawn in the accent (folder rows) keep their contrast on the sidebar.
  useEffect(() => {
    const root = document.documentElement.style
    const a = accent ? hexToRgb(accent) : null
    const t = hexToRgb(sidebar)
    if (a && t) root.setProperty('--accent-glyph', rgbToHex(glyphOnTint(a, t)))
    else root.removeProperty('--accent-glyph')
  }, [accent, sidebar])

  // The window always carries grain (at least sd 0.83); the empty page card draws the same tile as
  // overlay, which moves a bright card less, so at CARD_GRAIN times the window's alpha it carries about a third of
  // the window's spread (shell.css).
  const noise = useCluState((s) => s.spaces[s.windows[windowId]?.activeSpaceId ?? '']?.theme?.noise ?? 0)
  const tile = grainTileUrl(noise)
  const grainOpacity = grainAlpha(layer.grain)
  const cardOpacity = Math.round(grainOpacity * CARD_GRAIN * 1000) / 1000
  useEffect(() => {
    const root = document.documentElement.style
    if (tile) root.setProperty('--clu-grain-tile', `url(${tile})`)
    root.setProperty('--clu-grain-opacity', String(cardOpacity))
  }, [tile, cardOpacity])

  // The drag's frames: the same call that moves the panels writes the blended stops, so the colors
  // follow the fingers with no React render per frame. A render (a new target, the switch) draws the same values.
  const bgRef = useRef<HTMLDivElement>(null)
  const grainRef = useRef<HTMLDivElement>(null)
  // The frame's still parts blend their text and fills with the same fraction.
  useLayoutEffect(() => {
    const frame = bgRef.current?.closest<HTMLElement>('.clu-frame')
    if (!frame) return
    const follow = inkFollower(frame)
    const stop = subscribeSwipeBlend(() => follow(getSwipeBlend()))
    return () => {
      stop()
      follow(null)
    }
  }, [])
  useLayoutEffect(
    () =>
      subscribeSwipeBlend(() => {
        const el = bgRef.current
        const next = getSwipeBlend()
        if (!el || !next) return
        const l = layerOf(stateMirror().get(), windowId, next)
        el.style.setProperty('--clu-theme-c0', l.stops[0])
        el.style.setProperty('--clu-theme-c1', l.stops[1])
        el.style.setProperty('--clu-theme-c2', l.stops[2])
        el.style.opacity = String(l.alpha)
        if (grainRef.current) grainRef.current.style.opacity = String(grainAlpha(l.grain))
      }),
    [windowId]
  )

  const fade = swiping || reduced || performance.now() >= fadeUntil.current ? 0 : CROSS_FADE_MS
  const transition = fade ? FADED.map((p) => `${p} ${fade}ms var(--ease-tint)`).join(', ') : 'none'
  const style = {
    '--clu-theme-c0': layer.stops[0],
    '--clu-theme-c1': layer.stops[1],
    '--clu-theme-c2': layer.stops[2],
    opacity: layer.alpha,
    transition
  } as CSSProperties

  return (
    <div ref={bgRef} className="clu-theme-bg" aria-hidden="true" data-opaque={layer.alpha === 1} data-swiping={swiping} data-colors={colors || undefined} style={style}>
      {tile ? (
        <div
          ref={grainRef}
          className="clu-theme-grain"
          style={{ backgroundImage: `url(${tile})`, opacity: grainOpacity, transition: fade ? `opacity ${fade}ms var(--ease-tint)` : 'none' }}
        />
      ) : null}
    </div>
  )
}
