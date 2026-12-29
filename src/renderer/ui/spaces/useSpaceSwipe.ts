// Swipe binding (spaces-t4): wheel events on the sidebar root only (passive: false) run swipeReducer;
// the drag goes to main as spaces.swipe so windows[id].swipe follows the fingers, and 'end' switches the space.
// Swipes over the page never reach this view, so pages keep their own gestures. The slider draws `view`. Past the
// first space the Library waits: the panel follows the fingers right and a commit opens the Library.
// The drag never re-renders per wheel event ("jumpy"): `begin` and a change of neighbor set React state,
// every other update only records the travel, and one requestAnimationFrame per display frame writes the panels'
// transforms and sends spaces.swipe. The gesture state is the sidebar's shared one (`sharedSwipe`).
// The drag's begin covers the page area with the space color and `settled` uncovers it once the strip rests. A
// neighbour of another profile slides the whole strip (swipeStrip.ts); its commit settles here first and only then asks
// the browser to swap windows, so the other profile's window shows the frame this one ends on.
import { useCallback, useEffect, useLayoutEffect, useRef, useState, type RefObject } from 'react'
import { leaveSwipe, newTouch, opensLibrary, sharedSwipe, swipeEdges, swipeReducer, type SwipeEffect, type SwipeInput } from './swipeReducer'
import { clu } from '../../common/clu'
import { stateMirror } from '../../common/store'
import { useCluState, useWindowId } from '../../common/useCluState'
import { blendOf, getSwipeCover, setSwipeBlend, setSwipeCover } from '../theme/swipeBlend'
import { folderPeekCancel } from '../tabs/folderPeek'
import { hoverLeave } from '../tabs/hoverCard'
import { rowHoverReset } from '../tabs/rowHover'
import { crossProfile, pageFade, STRIP_GAP, stripLayout } from './swipeStrip'

export interface SwipeView {
  mode: 'dragging' | 'committing' | 'springing'
  /** Panel travel in px, positive toward the next space. */
  travel: number
  /** One step of the strip: the panel's width plus the gap between spaces (STRIP_GAP). */
  width: number
  /** The neighbor drawn beside the current panel (null past the first or last space). */
  peer: string | null
  /** The release's finger velocity in px/ms (positive toward the next space), for the settle's spring. */
  velocity?: number
  /** When a commit started settling (performance.now()), so the settle keeps its timeline when main's switch lands. */
  at?: number
  /** The neighbour belongs to another profile: the favorites slide too, and a commit swaps windows once it settles. */
  cross?: boolean
  /** A cross-profile commit settled and asked the browser for the swap. */
  handedOff?: boolean
  /** How full the "+" past the last space is (0 to 1), while a new space can be pulled out there. */
  pull?: number
}

const LINE_PX = 16

/** The space beside `spaceId` in the direction of `dir`'s sign. */
function neighborOf({ spaceId, order }: { spaceId: string; order: readonly string[] }, dir: number): string | null {
  const at = order.indexOf(spaceId)
  return at < 0 || dir === 0 ? null : (order[at + Math.sign(dir)] ?? null)
}

/** The event's own time on the performance clock; junk or a missing stamp falls back to now. */
export function eventTime(e: { timeStamp: number }): number {
  const now = performance.now()
  return Number.isFinite(e.timeStamp) && e.timeStamp > 0 && e.timeStamp <= now ? e.timeStamp : now
}

/**
 * The window's trackpad phases from the browser (windows[id].wheel): the returned ref says whether the device
 * reports real phases, and `onLift` runs when the fingers leave the trackpad. One render per gesture, never per event.
 */
export function useWheelLift(onLift: () => void): RefObject<boolean> {
  const windowId = useWindowId() ?? ''
  const phased = useCluState((s) => s.windows[windowId]?.wheel?.phased === true)
  const lifts = useCluState((s) => s.windows[windowId]?.wheel?.lifts ?? 0)
  const phasedRef = useRef(phased)
  const liftRef = useRef(onLift)
  useLayoutEffect(() => {
    phasedRef.current = phased
    liftRef.current = onLift
  })
  const seen = useRef(lifts)
  // A layout effect: the release and the settle's first frame land before the next paint, not a frame later.
  useLayoutEffect(() => {
    if (lifts === seen.current) return
    seen.current = lifts
    liftRef.current()
  }, [lifts])
  return phasedRef
}

/**
 * Whether the fingers touched down for a new gesture since the sidebar last read it (windows[id].wheel.touches). The
 * wheel handler reads the mirror itself, before the gesture's first wheel event is reduced: a render would come a frame
 * late, and those first events would still count as the last swipe's momentum.
 */
export function useWheelTouch(): () => boolean {
  const windowId = useWindowId() ?? ''
  const mirror = stateMirror()
  return useCallback(() => newTouch(mirror.get().windows[windowId]?.wheel?.touches ?? 0), [mirror, windowId])
}

// The page's opacity the browser last heard of, so a drag sends a fade only when it changes.
let lastFade = 1
// Counts the swipes begun, so a settle that ends after a newer swipe began leaves that swipe's cover alone.
let generation = 0

/** A commit the browser answered (or a Library that should have opened) springs back this long after with no switch. */
export const COMMIT_WAIT_MS = 500

/** Which swipe owns the browser's cover: a settle sends settled only while it is still the one it began under. */
export const swipeGeneration = (): number => generation

function send(phase: 'begin' | 'update' | 'end' | 'cancel' | 'settled' | 'fade', dx: number, spaceId?: string | null, floating = false): Promise<unknown> {
  // The page card follows the browser's cover: the blended color under the fading page, never the page's white. A swipe
  // in the floating sidebar leaves the page alone (the browser covers nothing while no sidebar is docked).
  if (phase === 'begin') {
    generation += 1
    setSwipeCover(!floating)
  }
  if (phase === 'settled') setSwipeCover(false)
  if (phase === 'begin' || phase === 'settled') {
    lastFade = 1
    document.documentElement.style.removeProperty('--page-fade')
  }
  return clu().spaces.swipe({ phase, dx, dy: 0, momentum: false, ...(spaceId ? { spaceId } : {}) }).catch(() => undefined)
}

/** The page area shows its page again: the strip rests (a settle or a spring back ended). The browser fades in a page
 *  the swipe switched to once it has painted (windows[id].pageHeld). */
export function sendSettled(): void {
  send('settled', 0)
}

/** The page fades with the strip: its opacity for the blend toward the neighbour, in steps of 1%, at most once per
 *  display frame (the callers run per frame). The browser sets it on the page's layer, no state round trip. */
export function sendPageFade(blend: number): void {
  const opacity = Math.round(pageFade(blend) * 100) / 100
  if (opacity === lastFade || !getSwipeCover()) return
  lastFade = opacity
  // The parts of the frame that belong to the page (the Developer Mode strip) fade with it.
  document.documentElement.style.setProperty('--page-fade', String(opacity))
  send('fade', opacity)
}

/** The favorites grid of the sidebar around `slider`, which slides with the strip toward another profile. */
export function favoritesOf(slider: HTMLElement | null): HTMLElement | null {
  return slider?.closest('.clu-sidebar')?.querySelector<HTMLElement>(':scope > .clu-favorites') ?? null
}

/** The "+" past the last space, `pull` full: it comes in over the first half and its ring fills all the way. */
export function drawPull(el: HTMLElement, pull: number): void {
  const p = Number.isFinite(pull) ? Math.max(0, Math.min(1, pull)) : 0
  el.style.setProperty('--pull-in', String(Math.min(1, p * 2)))
  el.style.setProperty('--pull', String(p))
  el.toggleAttribute('data-full', p === 1)
}

export function useSpaceSwipe(slider: RefObject<HTMLElement | null>, spaceId: string, order: readonly string[]) {
  const [view, setView] = useState<SwipeView | null>(null)
  const viewRef = useRef<SwipeView | null>(null)
  const frame = useRef(0)
  const where = useRef({ spaceId, order })
  const mirror = stateMirror()
  const cross = useCallback((peer: string | null) => crossProfile(mirror.get(), where.current.spaceId, peer), [mirror])
  useLayoutEffect(() => {
    where.current = { spaceId, order }
  })
  // The space a commit switches to until the switch lands: a touch before then waits, so the next swipe starts from
  // the new space instead of being dropped when it lands.
  const landing = useRef<string | null>(null)
  useLayoutEffect(() => {
    landing.current = null
  }, [spaceId])

  const show = useCallback((v: SwipeView | null) => {
    viewRef.current = v
    setView(v)
    setSwipeBlend(blendOf(v))
  }, [])

  // The panels' transforms in px, written in the wheel handler itself, so the next frame moves them by exactly the
  // wheel's delta on the compositor. Nothing goes to the browser per frame (the per-frame spaces.swipe state
  // round trip re-rendered the sidebar and stalled the drag for up to 183 ms).
  const paint = useCallback(() => {
    const v = viewRef.current
    const root = slider.current
    if (!v || v.mode !== 'dragging' || !root) return
    const at = stripLayout(v.travel, v.width, v.cross === true)
    const cur = root.querySelector<HTMLElement>('.clu-space-panel:not([data-outgoing]):not([data-peer])')
    if (cur) cur.style.transform = `translateX(${at.current}px)`
    const peer = root.querySelector<HTMLElement>('.clu-space-panel[data-peer]')
    if (peer) peer.style.transform = `translateX(${at.peer}px)`
    const favorites = favoritesOf(root)
    const plus = root.querySelector<HTMLElement>('.clu-space-pull')
    if (plus) drawPull(plus, v.pull ?? 0)
    if (favorites) favorites.style.transform = at.favorites === null ? '' : `translateX(${at.favorites}px)`
    // The theme blend follows the fingers in the same call: ThemeBackground writes its style, no render. The page
    // fades with it: it never vanishes at the first frame.
    const blend = blendOf(v)
    setSwipeBlend(blend)
    sendPageFade(blend?.fraction ?? 0)
  }, [slider])

  /** A commit that never switched (the target went away): spring back instead. */
  const springBack = useCallback(() => {
    landing.current = null
    const v = viewRef.current
    // A settle that ran to the neighbor springs back from there; a Library commit held where the fingers left it.
    if (v && v.mode === 'committing') show({ ...v, mode: 'springing', handedOff: false, ...(v.peer ? { travel: v.travel < 0 ? -v.width : v.width, velocity: 0 } : {}) })
  }, [show])

  const apply = useCallback((effect: SwipeEffect | null, width: number) => {
    if (!effect) return
    if (effect.kind === 'begin' || effect.kind === 'update') {
      const peer = neighborOf(where.current, effect.travel)
      const v = viewRef.current
      if (effect.kind === 'update' && v?.mode === 'dragging' && v.peer === peer && v.width === width && (v.pull === undefined) === (effect.pull === undefined)) {
        // The same view object stays in state, so a render for any other reason draws the latest travel too.
        v.travel = effect.travel
        v.pull = effect.pull
        paint()
        return
      }
      // The page card shows the space color under the page from the drag's first frame until the strip rests.
      // The rows slide off the pointer without a scroll or a pointer move: a hover card, a folder's popover or one
      // about to open would belong to a row that is gone.
      if (effect.kind === 'begin') {
        rowHoverReset()
        hoverLeave()
        folderPeekCancel()
        send('begin', peer ? Math.sign(effect.travel) : 0, null, slider.current?.closest<HTMLElement>('.clu-sidebar')?.dataset.mode === 'peek')
      }
      show({ mode: 'dragging', travel: effect.travel, width, peer, cross: cross(peer), pull: effect.pull })
      sendPageFade(blendOf(viewRef.current)?.fraction ?? 0)
      return
    }
    if (effect.kind === 'commit' && opensLibrary(where.current.order.indexOf(where.current.spaceId), effect.step)) {
      // The Library replaces the space list; if it never opens, the commit wait springs the panel back.
      show({ mode: 'committing', travel: effect.travel, width, peer: null })
      send('cancel', 0)
      sendSettled()
      void clu().archive.open().catch(() => undefined)
    } else if (effect.kind === 'commit') {
      const peer = neighborOf(where.current, effect.step)
      landing.current = peer
      const across = cross(peer)
      show({ mode: 'committing', travel: effect.travel, width, peer, velocity: sharedSwipe.state.velocity, at: performance.now(), cross: across })
      // Another profile's space: the strip settles here first, then handOff() asks for the window swap.
      // `end` names the space the strip shows, so a switch already on its way never carries the swipe one space on.
      if (across) return
      // A busy browser answers late: the strip rests at the neighbour until then, and the switch lands on it. Springing
      // back on a clock from the lift slid it back, then in again. Answered with no switch, it goes back.
      const committed = viewRef.current
      void send('end', effect.travel || effect.step, peer).then(() =>
        setTimeout(() => {
          if (viewRef.current === committed) springBack()
        }, COMMIT_WAIT_MS)
      )
    } else {
      const v = viewRef.current
      const springs = !!v && effect.travel !== 0
      show(springs ? { ...v, mode: 'springing', travel: effect.travel, velocity: sharedSwipe.state.velocity } : null)
      send('cancel', effect.travel)
      // Past the last space with the "+" full: the strip goes back and the New Space panel opens, as from the + menu.
      if (effect.kind === 'create') void clu().spaces.openEditor({}).catch(() => undefined)
      // Nothing to spring back: the strip already rests.
      if (!springs) sendSettled()
    }
  }, [paint, show, cross, slider, springBack])

  // `now` is the wheel event's own timestamp, so events queued behind a busy frame keep their real 8 ms spacing and
  // never read as the fingers pausing. The idle end is checked once per display frame: Chromium dispatches
  // queued wheel events before the frame's callbacks, so a slow frame never ends a gesture whose fingers still move.
  const dispatch = useCallback(
    (input: SwipeInput, width: number, now: number) => {
      const next = swipeReducer(sharedSwipe.state, input, now)
      sharedSwipe.state = next
      apply(next.effect, width)
      const { phase } = next
      if ((phase === 'pending' || phase === 'dragging' || phase === 'ignored') && !frame.current) {
        const watch = () => {
          frame.current = 0
          const s = dispatch({ kind: 'tick' }, width, performance.now())
          if (s.phase !== 'pending' && s.phase !== 'dragging' && s.phase !== 'ignored') return
          if (!frame.current) frame.current = requestAnimationFrame(watch)
        }
        frame.current = requestAnimationFrame(watch)
      }
      return next
    },
    [apply]
  )

  const phased = useWheelLift(() => dispatch({ kind: 'lift' }, viewRef.current?.width ?? 0, performance.now()))
  const touched = useWheelTouch()
  const windowId = useWindowId() ?? ''
  const isPrivate = useCluState((s) => s.windows[windowId]?.private === true)

  useEffect(() => {
    const root = slider.current?.closest<HTMLElement>('.clu-sidebar')
    // The docked and the floating sidebar swipe alike, each over its own view's wheels; private windows have one space.
    if (!root || isPrivate || (root.dataset.mode !== 'main' && root.dataset.mode !== 'peek')) return
    const onWheel = (e: WheelEvent) => {
      // Advanced's "Swipe between spaces in the sidebar": off, no gesture begins (one under way still finishes).
      if (mirror.get().settings?.global['spaces.swipe'] === false && sharedSwipe.state.phase !== 'dragging') return
      // The panels' own width, the one their % transforms use (the sidebar's is 2 insets wider, and the commit's first
      // render stepped the strip 5.5 px), plus the gap between spaces: one step of the strip (stripShift()).
      const width = (slider.current?.getBoundingClientRect().width || root.getBoundingClientRect().width) + STRIP_GAP
      const unit = e.deltaMode === 1 ? LINE_PX : e.deltaMode === 2 ? width : 1
      const { spaceId: cur, order: ids } = where.current
      if (landing.current === null && touched()) dispatch({ kind: 'touch' }, width, eventTime(e))
      const s = dispatch(
        { kind: 'wheel', dx: e.deltaX * unit, dy: e.deltaY * unit, ctrlKey: e.ctrlKey, shiftKey: e.shiftKey, width, phased: phased.current, ...swipeEdges(ids.indexOf(cur), ids.length) },
        width,
        eventTime(e)
      )
      if (s.handled) e.preventDefault()
    }
    root.addEventListener('wheel', onWheel, { passive: false })
    return () => {
      root.removeEventListener('wheel', onWheel)
      cancelAnimationFrame(frame.current)
      frame.current = 0
      if (sharedSwipe.state.phase === 'dragging') send('cancel', 0)
      if (viewRef.current) sendSettled()
      leaveSwipe()
      setSwipeBlend(null)
    }
  }, [slider, dispatch, phased, touched, isPrivate, mirror])

  // The hand-off: the other profile's window is on screen and the switch hid this one, or a newer switch showed it
  // again (CluWindowFade). It rests on its own space at once, for when it shows. The browser's
  // turn drives it, since a window that owns a full-screen space or a newer fade's target stays on screen.
  const turns = useCluState((s) => s.windows[windowId]?.switchTurns ?? 0)
  const parked = useCallback(() => {
    const v = viewRef.current
    if (!v || v.mode !== 'committing' || !v.cross) return
    landing.current = null
    // The page shows again. A window that hid already has it back (the browser ends the cover as the window hides);
    // one a newer fade keeps on screen would otherwise wait for the cover's 8 s cap.
    sendSettled()
    show(null)
  }, [show])
  const seenTurns = useRef(turns)
  useLayoutEffect(() => {
    if (turns === seenTurns.current) return
    seenTurns.current = turns
    parked()
  }, [turns, parked])
  useEffect(() => {
    const onVisibility = () => {
      if (document.visibilityState === 'hidden') parked()
    }
    document.addEventListener('visibilitychange', onVisibility)
    return () => document.removeEventListener('visibilitychange', onVisibility)
  }, [parked])

  // The active space changed under a running drag (a key or a click): drop the rest of that gesture.
  useEffect(() => {
    if (sharedSwipe.state.phase !== 'dragging') return
    sharedSwipe.state = swipeReducer(sharedSwipe.state, { kind: 'abandon' }, performance.now())
    cancelAnimationFrame(frame.current)
    frame.current = 0
    send('cancel', 0)
    sendSettled()
    show(null)
  }, [spaceId, show])

  /** The slider finished drawing the settle or spring back. */
  const settled = useCallback(() => {
    landing.current = null
    show(null)
  }, [show])
  /** The slider drops the swipe's view with no animation of its own left to end it (a switch landed under it, or a
   *  jump): the page shows again now. */
  const dropped = useCallback(() => {
    if (viewRef.current) sendSettled()
    settled()
  }, [settled])
  /** A cross-profile commit finished its settle: the browser swaps windows now (the strip holds at the neighbour). */
  const handOff = useCallback(() => {
    const v = viewRef.current
    if (!v || v.mode !== 'committing' || !v.cross || v.handedOff || !v.peer) return
    const step = where.current.order.indexOf(v.peer) - where.current.order.indexOf(where.current.spaceId)
    show({ ...v, travel: v.travel < 0 ? -v.width : v.width, handedOff: true })
    send('end', Math.sign(step) || Math.sign(v.travel), v.peer)
  }, [show])
  return { view, settled, dropped, springBack, handOff }
}
