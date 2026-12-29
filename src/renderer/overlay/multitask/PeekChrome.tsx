// Peek chrome in the under-peek overlay view: the dimmed scrim over the page card shrunk to 0.983, the card
// frame under the Peek page and the button rail just outside its top-right corner. The card's top 32 px are the Peek's
// bar: Back, Forward, Reload (Stop while the page loads), the site and Copy link; the page sits below it
// (CluPeek::kBarHeight). The card unfolds from a band at the click point and reports peek.animationDone so main attaches
// the page; the rail shows 108 ms after the card starts. On close the card shrinks main's capture of the page back
// toward the click point. A scrim click closes the Peek, and so does a two-finger swipe to the right over the scrim
// (peek-swipe.ts). The rail holds Close, Open as tab (Cmd+click: in the tab under the Peek) and Open in split, plus
// Reader while beta.peekReader is on (PeekReader.tsx); the Peek page's own keys go back and reload it.
import { useEffect, useLayoutEffect, useRef, type ReactNode, type MouseEvent, type WheelEvent } from 'react'
import { LOOK } from '../../../shared/look/tokens'
import type { PeekSurfaceProps, PeekClosingFrame } from '../../../shared/multitask'
import type { Rect } from '../../../shared/types'
import { IconButton } from '../../common/IconButton'
import { CloseIcon } from '../../common/icons'
import { useCluState } from '../../common/useCluState'
import { useReducedMotion } from '../../common/useReducedMotion'
import { ThemeBackground } from '../../ui/theme/ThemeBackground'
import type { SurfaceProps } from '../core/types'
import { CLOSE_MS, closeMotion, OPEN_EASE, OPEN_MS, openMotion, play, RAIL_DELAY_MS, RAIL_FADE_MS, tokens } from './peek-motion'
import { clu } from '../../common/clu'
import { PeekReader, peekReaderOn } from './PeekReader'
import type { MultitaskWindowFields, PeekReader as Article } from '../../../shared/state/multitask'
import { PEEK_BAR, PeekBar } from './PeekBar'
import { PEEK_SWIPE_GAP_MS, peekSwipe } from './peek-swipe'

type OpenPeekState = NonNullable<MultitaskWindowFields['peek']>

// The rail: three 34 buttons on a 43 pitch, 13 right of the card, the first centered 24.25 below its top.
/** A swipe that stopped short of closing brings the card back this fast. */
const SPRING_BACK_MS = 180
const RAIL_BUTTON = LOOK.peek.buttonSize
const CARD_GAP = LOOK.peek.buttonGap
const RAIL_GAP = LOOK.peek.buttonPitch - LOOK.peek.buttonSize
const RAIL_TOP = LOOK.peek.firstButtonCenterY - LOOK.peek.buttonSize / 2
/** A hover preview's summary strip at the card's top, under the bar; the browser lays the page below it (CluPeek::kSummaryStrip). */
export const PEEK_SUMMARY_STRIP = 76

/** The on-device model's two or three sentences about a hover-previewed page, above the page in the card. */
function Summary({ text }: { text: string }) {
  return (
    <div
      data-peek-summary
      role="note"
      aria-label="Summary"
      style={{
        position: 'absolute',
        inset: `0 0 auto 0`,
        height: PEEK_SUMMARY_STRIP,
        boxSizing: 'border-box',
        display: 'flex',
        gap: 10,
        padding: '12px 16px',
        borderBottom: '1px solid var(--divider)',
        color: 'var(--label)',
        fontSize: 13,
        lineHeight: '17px',
        overflow: 'hidden'
      }}
    >
      <svg width="16" height="16" viewBox="0 0 16 16" fill="none" stroke="var(--accent-strong)" strokeWidth="1.4" strokeLinejoin="round" aria-hidden="true" style={{ flex: 'none', marginTop: 1 }}>
        <path d="M8 1.5 9.4 6.6 14.5 8 9.4 9.4 8 14.5 6.6 9.4 1.5 8 6.6 6.6Z" />
      </svg>
      <span style={{ display: '-webkit-box', WebkitLineClamp: 3, WebkitBoxOrient: 'vertical', overflow: 'hidden' }}>{text}</span>
    </div>
  )
}

function cardStyle(card: Rect, origin: string): React.CSSProperties {
  return {
    position: 'fixed',
    left: card.x,
    top: card.y,
    width: card.width,
    height: card.height,
    transformOrigin: origin,
    borderRadius: 'var(--peek-r)',
    background: 'var(--page-bg)',
    boxShadow: 'var(--shadow-peek)'
  }
}

/** A rounded rect as a path, clockwise from the top edge. */
function roundedRect({ x, y, width: w, height: h }: Rect, r: number): string {
  const n = (v: number) => +v.toFixed(2)
  return `M${n(x + r)} ${n(y)}H${n(x + w - r)}A${r} ${r} 0 0 1 ${n(x + w)} ${n(y + r)}V${n(y + h - r)}A${r} ${r} 0 0 1 ${n(x + w - r)} ${n(y + h)}H${n(x + r)}A${r} ${r} 0 0 1 ${n(x)} ${n(y + h - r)}V${n(y + r)}A${r} ${r} 0 0 1 ${n(x + r)} ${n(y)}Z`
}

/** The page card shrunk to LOOK.peek.backdropScale around its center (x 223 to 1261, y 19 to 781 in the design). */
export function backdropCard(page: Rect): Rect {
  const scale = LOOK.peek.backdropScale
  const width = page.width * scale
  const height = page.height * scale
  return { x: page.x + (page.width - width) / 2, y: page.y + (page.height - height) / 2, width, height }
}

/**
 * The backdrop: the page card shrinks to 0.983 around its center and is washed with the window's tint (the sidebar
 * stays as it is); a press on it closes. The page is a native view under this one, so the shrink is the window's own
 * background drawn over the ring between the card and its shrunk rect, the frame's ThemeBackground clipped to it.
 */
function Scrim({ windowId, onClose, onWheel, scrimRef }: { windowId: string; onClose?: () => void; onWheel?: (e: WheelEvent) => void; scrimRef: React.RefObject<HTMLDivElement | null> }) {
  const page = useCluState((s) => s.windows[windowId]?.shell.layout.pageRect ?? null)
  const shrunk = page ? backdropCard(page) : null
  const r = LOOK.card.radius
  return (
    <div ref={scrimRef} data-peek-scrim aria-hidden="true" style={{ position: 'fixed', inset: 0 }} onPointerDown={onClose} onWheel={onWheel}>
      {page && shrunk ? (
        <>
          <div data-peek-ring className="*:absolute *:inset-0" style={{ position: 'fixed', inset: 0, clipPath: `path(evenodd, '${roundedRect(page, r)}${roundedRect(shrunk, r)}')` }}>
            <ThemeBackground />
          </div>
          <div
            data-peek-wash
            style={{ position: 'fixed', left: shrunk.x, top: shrunk.y, width: shrunk.width, height: shrunk.height, borderRadius: 'var(--card-r)', background: 'color-mix(in srgb, var(--tint) var(--peek-wash), transparent)' }}
          />
        </>
      ) : null}
    </div>
  )
}

function RailButton({ label, onClick, disabled, children }: { label: string; onClick: (e: MouseEvent) => void; disabled?: boolean; children: ReactNode }) {
  return (
    <IconButton
      aria-label={label}
      disabled={disabled}
      onPointerDown={(e) => e.stopPropagation()}
      onClick={onClick}
      className="rounded-full! transition-transform active:scale-[var(--press-scale)]"
      style={{ width: RAIL_BUTTON, height: RAIL_BUTTON, background: 'var(--peek-button-bg)', color: 'var(--accent-strong)', boxShadow: 'var(--shadow-peek-button)' }}
    >
      {children}
    </IconButton>
  )
}

function ToggleRailButton({ label, pressed, onClick, children }: { label: string; pressed: boolean; onClick: () => void; children: ReactNode }) {
  return (
    <IconButton
      aria-label={label}
      aria-pressed={pressed}
      onPointerDown={(e) => e.stopPropagation()}
      onClick={onClick}
      className="rounded-full! transition-transform active:scale-[var(--press-scale)]"
      style={{
        width: RAIL_BUTTON,
        height: RAIL_BUTTON,
        background: pressed ? 'var(--accent-strong)' : 'var(--peek-button-bg)',
        color: pressed ? 'var(--peek-button-bg)' : 'var(--accent-strong)',
        boxShadow: 'var(--shadow-peek-button)'
      }}
    >
      {children}
    </IconButton>
  )
}

function Rail({ card, railRef, reader }: { card: Rect; railRef: React.RefObject<HTMLDivElement | null>; reader: boolean | null }) {
  // Outside the card (the Peek view takes input over its whole rect), kept inside the window on narrow layouts.
  const left = Math.min(card.x + card.width + CARD_GAP, window.innerWidth - RAIL_BUTTON - 4)
  return (
    <div
      ref={railRef}
      role="toolbar"
      aria-label="Peek"
      aria-orientation="vertical"
      data-peek-rail
      className="fixed flex flex-col [&_.clu-tooltip]:top-0! [&_.clu-tooltip]:left-[calc(100%+6px)]! [&_.clu-tooltip]:transform-none!"
      style={{ left, top: card.y + RAIL_TOP, gap: RAIL_GAP }}
    >
      <RailButton label="Close Peek" onClick={() => void clu().peek.close({})}>
        <CloseIcon width={14} height={14} />
      </RailButton>
      <RailButton label="Open as tab" onClick={(e) => void clu().peek.expand(e.metaKey ? { inSource: true } : {})}>
        {/* Two arrows out to opposite corners, 14.5 across (the expand glyph). */}
        <svg width="15" height="15" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.6" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
          <path d="M9.5 2.25h4.25V6.5M13.75 2.25 9.25 6.75M6.5 13.75H2.25V9.5M2.25 13.75l4.5-4.5" />
        </svg>
      </RailButton>
      <RailButton label="Open in split" onClick={() => void clu().peek.toSplit({})}>
        <svg width="14" height="14" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.6" strokeLinejoin="round" aria-hidden="true">
          <rect x="2.5" y="3" width="11" height="10" rx="2" />
          <path d="M8 3v10" />
        </svg>
      </RailButton>
      {reader !== null ? (
        // Reader in Peek (beta.peekReader): the page as a clean column, and back.
        <ToggleRailButton label="Reader" pressed={reader} onClick={() => void clu().peek.reader({ on: !reader })}>
          <svg width="15" height="15" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.5" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
            <path d="M8 4c-1.6-1.2-3.6-1.5-5.75-1.25v9.5C4.4 12 6.4 12.3 8 13.5 9.6 12.3 11.6 12 13.75 12.25v-9.5C11.6 2.5 9.6 2.8 8 4ZM8 4v9.5" />
          </svg>
        </ToggleRailButton>
      ) : null}
    </div>
  )
}

/** The card and its rail follow a swipe over the scrim, and the page with them (peek.swipe): a view of its own, not part
 *  of this one. A swipe that stops short springs back. */
function useSwipeAway(parts: React.RefObject<HTMLDivElement | null>[], reduced: boolean): (e: WheelEvent) => void {
  const swipe = useRef(peekSwipe())
  const at = useRef(0)
  const rest = useRef<number | undefined>(undefined)
  const frame = useRef(0)
  useEffect(() => () => {
    window.clearTimeout(rest.current)
    cancelAnimationFrame(frame.current)
  }, [])

  const place = (x: number): void => {
    const next = Math.round(x)
    if (next === at.current) return
    at.current = next
    for (const part of parts) if (part.current) part.current.style.translate = next ? `${next}px` : ''
    void clu().peek.swipe({ x: next })
  }
  const springBack = (): void => {
    const from = at.current
    if (reduced || !from) return place(0)
    let start: number | null = null
    const step = (now: number): void => {
      start ??= now
      const t = Math.min(1, (now - start) / SPRING_BACK_MS)
      place(from * (1 - t) ** 3)
      if (t < 1) frame.current = requestAnimationFrame(step)
    }
    frame.current = requestAnimationFrame(step)
  }
  return (e) => {
    const { x, close } = swipe.current(e.deltaX, e.deltaY, e.timeStamp)
    window.clearTimeout(rest.current)
    cancelAnimationFrame(frame.current)
    place(x)
    if (close) void clu().peek.scrimClose({})
    // Also after a close: one that was refused (a Capture selects on the page) puts the card back.
    if (at.current) rest.current = window.setTimeout(springBack, PEEK_SWIPE_GAP_MS)
  }
}

function OpenPeek({ windowId, peek }: { windowId: string; peek: OpenPeekState }) {
  const { seq, originRect, cardRect, summary } = peek
  const article: Article | null = peek.reader ?? null
  const readerOn = useCluState((s) => peekReaderOn(s.settings.global))
  const tabId = useCluState((s) => s.windows[windowId]?.activeTabId ?? null)
  const reduced = useReducedMotion()
  const scrim = useRef<HTMLDivElement>(null)
  const card = useRef<HTMLDivElement>(null)
  const rail = useRef<HTMLDivElement>(null)
  const motion = openMotion(originRect, cardRect)
  const onWheel = useSwipeAway([card, rail], reduced)

  // The scrim fades in once per Peek; a replacement Peek keeps it dimmed.
  useLayoutEffect(() => {
    const { base, ease } = tokens()
    const anim = play(scrim.current, [{ opacity: 0 }, { opacity: 1 }], { duration: base, easing: ease })
    return anim.cancel
  }, [])

  // Every seq (a new Peek or a replacement) replays the card from its own origin, then main attaches the page.
  useLayoutEffect(() => {
    const anim = play(card.current, motion.keyframes, { duration: reduced ? 0 : OPEN_MS, easing: OPEN_EASE, fill: 'both' })
    const buttons = play(rail.current, [{ opacity: 0 }, { opacity: 1 }], { delay: reduced ? 0 : RAIL_DELAY_MS, duration: reduced ? 0 : RAIL_FADE_MS, fill: 'backwards' })
    let live = true
    void anim.done.then((finished) => {
      if (live && finished) void clu().peek.animationDone({ seq })
    })
    return () => {
      live = false
      anim.cancel()
      buttons.cancel()
    }
    // The animation belongs to one seq; rect changes after it (window resize) just move the card.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [seq])

  return (
    <>
      <Scrim windowId={windowId} scrimRef={scrim} onClose={() => void clu().peek.scrimClose({})} onWheel={onWheel} />
      <div ref={card} data-peek-card data-seq={seq} style={{ ...cardStyle(cardRect, motion.transformOrigin), overflow: 'hidden' }}>
        <PeekBar tabId={tabId} url={peek.url} canGoBack={peek.canGoBack} canGoForward={peek.canGoForward} loading={peek.loading} />
        <div style={{ position: 'absolute', inset: `${PEEK_BAR}px 0 0 0` }}>
          {article && readerOn ? <PeekReader article={article} /> : summary ? <Summary text={summary} /> : null}
        </div>
      </div>
      <Rail card={cardRect} railRef={rail} reader={readerOn ? !!article : null} />
    </>
  )
}

function ClosingPeek({ windowId, frame }: { windowId: string; frame: PeekClosingFrame }) {
  const reduced = useReducedMotion()
  const scrim = useRef<HTMLDivElement>(null)
  const card = useRef<HTMLDivElement>(null)
  const motion = closeMotion(frame.originRect, frame.cardRect)

  // Until main has the capture the Peek page is still on screen, so the frame holds still under it.
  useLayoutEffect(() => {
    if (!frame.shrinking) return
    const { ease } = tokens()
    const duration = reduced ? 0 : CLOSE_MS
    const fade = play(scrim.current, [{ opacity: 1 }, { opacity: 0 }], { duration, easing: ease, fill: 'forwards' })
    const anim = play(card.current, motion.keyframes, { duration, easing: ease, fill: 'forwards' })
    let live = true
    void anim.done.then((finished) => {
      if (live && finished) void clu().peek.animationDone({ seq: frame.seq })
    })
    return () => {
      live = false
      anim.cancel()
      fade.cancel()
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [frame.seq, frame.shrinking])

  return (
    <>
      <Scrim windowId={windowId} scrimRef={scrim} />
      <div ref={card} data-peek-card data-peek-closing data-seq={frame.seq} style={{ ...cardStyle(frame.cardRect, motion.transformOrigin), overflow: 'hidden' }}>
        {frame.image ? <img data-peek-snapshot src={frame.image} alt="" draggable={false} style={{ display: 'block', width: '100%', height: '100%' }} /> : null}
      </div>
    </>
  )
}

export function PeekChrome({ windowId, instance }: SurfaceProps) {
  const peek = useCluState((s) => s.windows[windowId]?.peek ?? null)
  const closing = (instance.props as PeekSurfaceProps | null)?.closing ?? null
  if (closing) return <ClosingPeek windowId={windowId} frame={closing} />
  if (!peek) return null
  return <OpenPeek windowId={windowId} peek={peek} />
}
