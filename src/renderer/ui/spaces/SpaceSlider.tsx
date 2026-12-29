// Space slider: on a switch the outgoing and incoming
// panels slide side by side for 240 ms on a critically damped spring (a higher-index
// target slides content left), or cross-fade for 120 ms under
// reduced motion. The page view does not animate; main swaps it when the switch commits. During a swipe the current
// panel and its neighbor follow the fingers; a commit settles from there once main has switched (at the
// start of the settle) on a curve that carries on at the release speed, a cancel springs back on one critically damped
// spring from the release velocity. data-state is idle | dragging | settling for tests.
// A neighbour of another profile draws its own favorites, name and rows from spacePreviews (swipeStrip.ts) and
// the profile's favorites slide with the current pane; its commit settles to the end, then the browser swaps windows.
// The window's color follows the strip through the settle and the spring back.
import { cloneElement, isValidElement, useLayoutEffect, useMemo, useRef, useState, type CSSProperties, type ReactElement, type ReactNode } from 'react'
import { cssLinear, LOOK } from '../../../shared/look/tokens'
import { sameItems, StateLensContext, useCluState, useWindowId } from '../../common/useCluState'
import { getSwipeBlend, setSwipeBlend } from '../theme/swipeBlend'
import { sameSpaceChrome, spaceChromeOf, type SpaceChrome } from '../theme/ThemeBackground'
import { FavoritesGrid } from '../tabs/FavoritesGrid'
import { exitCurve, settleStart, springCurve } from './swipeReducer'
import { HANDOFF_WAIT_MS, leftBlend, previewLens, settleBlend, springBlend, stripLayout, stripShift } from './swipeStrip'
import { PlusIcon } from '../../common/icons'
import { COMMIT_WAIT_MS, drawPull, favoritesOf, sendPageFade, sendSettled, swipeGeneration, useSpaceSwipe } from './useSpaceSwipe'
import './spaces.css'

export type SliderState = 'idle' | 'dragging' | 'settling'
/** `from` is how far the swipe had already moved the panels (0 for clicks and keys). */
interface Outgoing { spaceId: string; node: ReactNode; dir: 1 | -1; from: number; spring?: { ms: number; easing: string }; elapsed?: number }

/** A swipe's spring back: one spring over `distance` px from the release velocity toward the target. */
function swipeSpring(distance: number, toward: number): { ms: number; easing: string } {
  const { ms, curve } = springCurve(distance, toward)
  return { ms, easing: cssLinear(curve) }
}

/** A commit's settle over `distance` px: it carries on at the release speed and eases in (the
 *  spring's second frame stepped 11.7 to 19 px after a slow drag's 3 px frames). */
function swipeSettle(distance: number, toward: number): { ms: number; easing: string } {
  const { ms, curve } = exitCurve(distance, toward)
  return { ms, easing: cssLinear(curve) }
}

/** The slide: a spring with no overshoot, as a linear() curve over the slide's duration. */
const SLIDE_EASING = cssLinear(LOOK.motion.spaceSlideCurve)
/** Where in a cross-profile settle the space it leaves starts fading out (its eased progress). */
const TAIL_FADE_AT = 0.8

/** A duration token in ms (`--t-slow`, `--t-fade`), so reduced motion applies here too. */
function tokenMs(name: string, fallback: number): number {
  // Chromium may serialize the token as seconds ('0.26s') or milliseconds ('260ms').
  const m = /^\s*(\d*\.?\d+)(ms|s)\s*$/.exec(getComputedStyle(document.documentElement).getPropertyValue(name))
  return m ? Math.round(Number(m[1]) * (m[2] === 's' ? 1000 : 1)) : fallback
}

// Each step along the strip is a panel's width plus the gap between spaces.
const shift = stripShift
const px = (n: number) => `translateX(${n}px)`

/** A pane's own space's look: its chrome set and per-space tokens, so it keeps its colors as it
 *  slides in or out while the still parts blend (swipeInk.ts). */
function chromeProps(c: SpaceChrome | null): { 'data-chrome'?: string; style?: CSSProperties } {
  return c ? { 'data-chrome': c.chrome, style: c.vars as CSSProperties } : {}
}

function wearChrome(el: HTMLElement, c: SpaceChrome | null): void {
  for (const name of [...el.style].filter((n) => n.startsWith('--'))) el.style.removeProperty(name)
  if (!c) {
    delete el.dataset.chrome
    return
  }
  el.dataset.chrome = c.chrome
  for (const [name, value] of Object.entries(c.vars)) el.style.setProperty(name, value)
}

/** Runs `blend(progress)` on every display frame of `anim` (its eased progress), so the window's color moves with the
 *  strip. Returns the stop. */
function followBlend(anim: Animation | undefined, blend: (progress: number) => void): () => void {
  if (!anim || typeof requestAnimationFrame !== 'function') return () => undefined
  let frame = 0
  const step = () => {
    const progress = anim.effect?.getComputedTiming().progress
    blend(typeof progress === 'number' ? progress : anim.playState === 'finished' ? 1 : 0)
    if (anim.playState === 'running') frame = requestAnimationFrame(step)
  }
  step()
  return () => cancelAnimationFrame(frame)
}

/** The "+" that comes in past the last space as the fingers pull: its ring fills with them (drawPull), and a lift with it
 *  full opens the New Space panel. It goes back out with the strip. */
function SpacePull({ pull }: { pull: number }) {
  const ref = useRef<HTMLDivElement>(null)
  useLayoutEffect(() => {
    if (ref.current) drawPull(ref.current, pull)
  }, [pull])
  return (
    <div ref={ref} className="clu-space-pull" aria-hidden="true">
      <svg viewBox="0 0 30 30" width="30" height="30">
        <circle className="clu-space-pull-disc" cx="15" cy="15" r="15" />
        <circle className="clu-space-pull-ring" cx="15" cy="15" r="13.75" pathLength={1} />
      </svg>
      <PlusIcon />
    </div>
  )
}

export function SpaceSlider({ spaceId, children }: { spaceId: string; children: ReactNode }) {
  const order = useCluState((s) => s.spaceOrder, sameItems)
  const windowId = useWindowId() ?? ''
  const jump = useCluState((s) => s.windows[windowId]?.spaceJump === true)
  const [shown, setShown] = useState(spaceId)
  const [outgoing, setOutgoing] = useState<Outgoing | null>(null)
  const root = useRef<HTMLDivElement>(null)
  const { view, settled, dropped, springBack, handOff } = useSpaceSwipe(root, spaceId, order)
  const cross = view?.cross === true
  const peer = view?.peer ?? null
  // How far the neighbour of another profile reaches above the slider: up to the favorites' top, where its own
  // favorites draw (0 without a favorites grid).
  const [lift, setLift] = useState(0)
  // The last committed children, i.e. the panel for `shown`, kept so it can render as the outgoing panel.
  const lastNode = useRef<ReactNode>(children)
  const incoming = useRef<HTMLDivElement>(null)
  const leaving = useRef<HTMLDivElement>(null)
  const peerRef = useRef<HTMLDivElement>(null)
  const outgoingId = outgoing?.spaceId ?? null
  const chromes = useCluState(
    (st) => ({ cur: spaceChromeOf(st, spaceId, windowId), out: spaceChromeOf(st, outgoingId, windowId), peer: spaceChromeOf(st, peer, windowId) }),
    (a, b) => sameSpaceChrome(a.cur, b.cur) && sameSpaceChrome(a.out, b.out) && sameSpaceChrome(a.peer, b.peer)
  )

  if (shown !== spaceId) {
    const from = order.indexOf(shown)
    const to = order.indexOf(spaceId)
    setShown(spaceId)
    if (jump) {
      // A hidden window took the space for a cross-profile switch; its first frame on screen already shows it,
      // never the old space sliding out.
      if (view) dropped()
      setOutgoing(null)
    } else if (view?.mode === 'committing' && view.peer === spaceId && view.width > 0) {
      // Main switched at the start of the settle: the swiped panels carry on from where the fingers left them.
      settled()
      const dir = view.travel < 0 ? -1 : 1
      const share = Math.min(1, Math.abs(view.travel) / view.width)
      const spring = swipeSettle((1 - share) * view.width, (view.velocity ?? 0) * dir)
      // The settle began at the lift; it carries on at the same point of the same curve, with no held frame.
      const elapsed = settleStart(view.at, performance.now(), spring.ms)
      setOutgoing({ spaceId: shown, node: lastNode.current, dir, from: share, spring, elapsed })
    } else {
      // A slide of its own (from 0) sends no settled when it ends, so a swipe view it replaces uncovers the page now.
      if (view) dropped()
      setOutgoing(shown && spaceId ? { spaceId: shown, node: lastNode.current, dir: from >= 0 && to >= 0 && to < from ? -1 : 1, from: 0 } : null)
    }
  } else if (view?.mode === 'dragging' && outgoing) {
    // A drag that starts while a click's slide is still running takes over from it.
    setOutgoing(null)
  }

  useLayoutEffect(() => {
    lastNode.current = children
  })

  // Layout effect: the incoming panel never paints at rest before its animation starts.
  useLayoutEffect(() => {
    if (!outgoing) return
    const inc = incoming.current
    const out = leaving.current
    const finish = () => setOutgoing((cur) => (cur === outgoing ? null : cur))
    if (!inc || !out || typeof inc.animate !== 'function') return finish()
    // A swipe's settle always slides: the panels already follow the fingers, so a cross-fade would jump.
    const swiped = outgoing.from > 0
    const reduced = !swiped && document.documentElement.dataset.reducedMotion === 'true'
    const spring = swiped ? outgoing.spring : undefined
    const duration = spring ? spring.ms : reduced ? tokenMs('--t-fade', 120) : tokenMs('--t-slow', LOOK.motion.spaceSlideMs)
    const timing: KeyframeAnimationOptions = { duration, easing: spring ? spring.easing : reduced ? 'linear' : SLIDE_EASING, fill: 'both' }
    const { dir, from } = outgoing
    const animations = reduced
      ? [inc.animate([{ opacity: 0 }, { opacity: 1 }], timing), out.animate([{ opacity: 1 }, { opacity: 0 }], timing)]
      : [inc.animate([{ transform: shift(dir * (1 - from)) }, { transform: shift(0) }], timing), out.animate([{ transform: shift(-dir * from) }, { transform: shift(-dir) }], timing)]
    if (spring && outgoing.elapsed) for (const a of animations) a.currentTime = Math.min(duration, outgoing.elapsed)
    // A swipe's settle: the color goes on from the space it left with the strip, and the page shows when it rests.
    const stopBlend = swiped ? followBlend(animations[0], (p) => setSwipeBlend({ targetSpaceId: outgoing.spaceId, fraction: leftBlend(from, p) })) : () => undefined
    let ended = false
    // A drag that took over this settle owns the cover from its begin; its own settle uncovers.
    const owner = swipeGeneration()
    const uncover = () => {
      if (swiped && !ended && swipeGeneration() === owner) sendSettled()
      ended = true
    }
    const done = () => {
      uncover()
      finish()
    }
    animations[0]?.finished.then(done, () => undefined)
    // A window the compositor does not draw may not tick animations; never stay settling.
    const fallback = setTimeout(done, duration + 120)
    return () => {
      clearTimeout(fallback)
      // A key or click switch replaced this settle before it ended; the page shows again now, not at the cap.
      uncover()
      stopBlend()
      if (swiped && getSwipeBlend()?.targetSpaceId === outgoing.spaceId) setSwipeBlend(null)
      for (const a of animations) a.cancel()
    }
  }, [outgoing])

  // A cancelled swipe springs back from where the fingers left the panels.
  const springing = view?.mode === 'springing' ? view : null
  useLayoutEffect(() => {
    if (!springing) return
    const cur = incoming.current
    if (!cur || typeof cur.animate !== 'function') return settled()
    const s = springing.width > 0 ? springing.travel / springing.width : 0
    const dir = s < 0 ? -1 : 1
    // Back to rest: the speed toward it is the release velocity against the travel's direction.
    const spring = swipeSpring(Math.abs(springing.travel), -(springing.velocity ?? 0) * dir)
    const timing: KeyframeAnimationOptions = { duration: spring.ms, easing: spring.easing, fill: 'both' }
    const animations = [cur.animate([{ transform: shift(-s) }, { transform: shift(0) }], timing)]
    if (peerRef.current) animations.push(peerRef.current.animate([{ transform: shift(dir - s) }, { transform: shift(dir) }], timing))
    const favorites = springing.cross ? favoritesOf(root.current) : null
    if (favorites) animations.push(favorites.animate([{ transform: px(-springing.travel) }, { transform: px(0) }], timing))
    // The color springs back with the strip instead of snapping to the space at the lift.
    const target = springing.peer
    // The page comes back with them.
    const stopBlend = target
      ? followBlend(animations[0], (p) => {
          const fraction = springBlend(s, p)
          setSwipeBlend({ targetSpaceId: target, fraction })
          sendPageFade(fraction)
        })
      : () => undefined
    const done = () => {
      sendSettled()
      settled()
    }
    animations[0]?.finished.then(done, () => undefined)
    const fallback = setTimeout(done, spring.ms + 120)
    return () => {
      clearTimeout(fallback)
      stopBlend()
      for (const a of animations) a.cancel()
    }
  }, [springing, settled])

  // A commit settles from the frame after the lift (it held 50 ms for main's switch): the panels run the
  // settle's spring at once, and the switch picks the same spring up where it got to. If the browser answers with no
  // switch, they spring back (useSpaceSwipe); one that never answers gets this timer. A commit into the Library holds; the Library replaces the list.
  // A commit into another profile settles to the end here, holds there and hands off (handOff): the browser shows the
  // other profile's window, drawn at rest on that space, over this one, then hides this one. Its wait covers the
  // profile's load and first paint.
  const committing = view?.mode === 'committing' ? view : null
  useLayoutEffect(() => {
    if (!committing) return
    const t = setTimeout(springBack, committing.peer ? HANDOFF_WAIT_MS : COMMIT_WAIT_MS)
    const cur = incoming.current
    const next = peerRef.current
    // Handed off: the strip already rests at the neighbour (its inline transforms), waiting for the swap.
    if (committing.handedOff || !committing.peer || !cur || !next || typeof cur.animate !== 'function' || committing.width <= 0) return () => clearTimeout(t)
    const dir = committing.travel < 0 ? -1 : 1
    const share = Math.min(1, Math.abs(committing.travel) / committing.width)
    const spring = swipeSettle((1 - share) * committing.width, (committing.velocity ?? 0) * dir)
    const timing: KeyframeAnimationOptions = { duration: spring.ms, easing: spring.easing, fill: 'both' }
    // Across profiles the strip steps by the panel's width but the sidebar clips at its own edges, so the space it
    // leaves would rest with its tail in the sidebar's gutter, which the other window doesn't draw: it fades out over
    // the settle's last stretch and stays hidden while the frame holds for the swap.
    const out = (from: string, to: string): Keyframe[] =>
      committing.cross ? [{ transform: from, opacity: 1 }, { opacity: 1, offset: TAIL_FADE_AT }, { transform: to, opacity: 0 }] : [{ transform: from }, { transform: to }]
    const animations = [cur.animate(out(shift(-dir * share), shift(-dir)), timing), next.animate([{ transform: shift(dir * (1 - share)) }, { transform: shift(0) }], timing)]
    const favorites = committing.cross ? favoritesOf(root.current) : null
    if (favorites) animations.push(favorites.animate(out(px(-dir * share * committing.width), px(-dir * committing.width)), timing))
    // One frame in: the first frame after the lift moves from where the last drag frame left the strip.
    const start = settleStart(committing.at, performance.now(), spring.ms)
    for (const a of animations) a.currentTime = start
    // Another profile's space: the color settles with the strip (a same-profile switch lands on the next frame and
    // the outgoing settle carries the color on), and the swap waits for the strip's last frame.
    const target = committing.peer
    // The page goes on fading out with it; the swap shows the other window's page.
    const stopBlend = committing.cross
      ? followBlend(animations[0], (p) => {
          const fraction = settleBlend(share, p)
          setSwipeBlend({ targetSpaceId: target, fraction })
          sendPageFade(fraction)
        })
      : () => undefined
    let fallback: ReturnType<typeof setTimeout> | undefined
    if (committing.cross) {
      animations[0]?.finished.then(handOff, () => undefined)
      fallback = setTimeout(handOff, spring.ms + 120)
    }
    return () => {
      clearTimeout(t)
      clearTimeout(fallback)
      stopBlend()
      for (const a of animations) a.cancel()
    }
  }, [committing, springBack, handOff])

  // The neighbour of another profile reaches up to the favorites' margin edge, where its own grid (with the same margin)
  // starts; measured before the frame paints. Measured to the border box, the peer would draw 4 px low.
  useLayoutEffect(() => {
    const favorites = cross ? favoritesOf(root.current) : null
    const top = root.current?.getBoundingClientRect().top ?? 0
    const margin = favorites ? parseFloat(getComputedStyle(favorites).marginTop) || 0 : 0
    setLift(favorites ? Math.max(0, top - (favorites.getBoundingClientRect().top - margin)) : 0)
  }, [cross, peer])

  // The favorites grid rests where the strip is whenever no animation drives it: at the neighbour once handed off,
  // back in place once the swipe is over.
  useLayoutEffect(() => {
    const favorites = favoritesOf(root.current)
    if (!favorites || view?.mode === 'dragging') return
    favorites.style.transform = view?.cross ? px(stripLayout(view.travel, view.width, true).favorites ?? 0) : ''
    // Held for the swap: the window's own favorites are off the strip, as the other window draws it.
    favorites.style.visibility = view?.handedOff ? 'hidden' : ''
  }, [view])
  // Toward another profile the window's favorites slide out with its pane: they keep that space's colors, as the
  // neighbour's own grid wears its own. Toward a space of the profile they stay and blend with the still parts.
  const favoritesChrome = cross ? chromes.cur : null
  useLayoutEffect(() => {
    const favorites = favoritesOf(root.current)
    if (!favorites) return
    wearChrome(favorites, favoritesChrome)
    return () => wearChrome(favorites, null)
  }, [favoritesChrome])

  // The neighbor beside the current panel during a swipe: the same tab list, for that space. A space of another
  // profile draws from that profile's rows (spacePreviews), with its own favorites above its name.
  const peerNode = useMemo(() => {
    if (!peer || !isValidElement(children)) return null
    const pane = cloneElement(children as ReactElement<{ spaceId: string }>, { spaceId: peer })
    if (!cross) return pane
    return (
      <StateLensContext.Provider value={previewLens(peer, windowId)}>
        <FavoritesGrid />
        {pane}
      </StateLensContext.Provider>
    )
  }, [children, peer, cross, windowId])
  const s = view && view.width > 0 ? Math.max(-1, Math.min(1, view.travel / view.width)) : 0
  const dir = s < 0 ? -1 : 1
  const follow = (n: number): CSSProperties | undefined => (view ? { transform: shift(n), ...(view.handedOff ? { visibility: 'hidden' } : {}) } : undefined)
  const out = chromeProps(chromes.out)
  const cur = chromeProps(chromes.cur)
  const next = chromeProps(chromes.peer)

  // One keyed array, so the outgoing panel keeps its DOM (and scroll position) from when it was the shown one. The
  // peer comes after the current panel, so a commit keeps both in the same order and keeps their DOM.
  const panels = [
    outgoing ? (
      <div key={outgoing.spaceId} ref={leaving} className="clu-space-panel" data-space-panel={outgoing.spaceId} data-outgoing="true" aria-hidden="true" inert data-chrome={out['data-chrome']} style={out.style}>
        {outgoing.node}
      </div>
    ) : null,
    <div key={spaceId} ref={incoming} className="clu-space-panel" data-space-panel={spaceId} data-chrome={cur['data-chrome']} style={{ ...cur.style, ...follow(-s) }}>
      {children}
    </div>,
    view && peer && peerNode && peer !== spaceId ? (
      <div key={peer} ref={peerRef} className="clu-space-panel" data-space-panel={peer} data-peer="true" data-cross={cross ? 'true' : undefined} aria-hidden="true" inert data-chrome={next['data-chrome']} style={{ ...next.style, ...(view ? { transform: shift(dir - s), ...(cross ? { top: -lift } : {}) } : {}) }}>
        {peerNode}
      </div>
    ) : null
  ]
  const state: SliderState = view?.mode === 'dragging' ? 'dragging' : outgoing || view ? 'settling' : 'idle'
  return (
    <div ref={root} className="clu-space-slider" data-state={state} data-cross={cross ? 'true' : undefined}>
      {panels}
      {view?.pull !== undefined ? <SpacePull pull={view.mode === 'dragging' ? view.pull : 0} /> : null}
    </div>
  )
}
