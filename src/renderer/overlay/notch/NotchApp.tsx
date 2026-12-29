// The notch host's two parts (chromium/clu/browser/notch, beta.notchCommandBar and beta.notchNowPlaying):
// - command: the window's command bar session that the browser opened for the notch, inside a black rim that grows
//   out of the notch (or, on a screen without one, the bare bar dropping from the top center, no notch drawn).
// - now-playing: artwork left of the notch and a waveform right of it; when the browser grows the panel under the
//   pointer, a card with the title, the site and space, a scrubber, previous, play or pause, next and picture in
//   picture.
import { useEffect, useState, type CSSProperties, type SVGProps } from 'react'
import { LetterTile } from '../../common/LetterTile'
import { clu } from '../../common/clu'
import { useCluState } from '../../common/useCluState'
import type { OverlaySurfaceState } from '../../../shared/state'
import { registry } from '../core/registry'
import { safeIconSrc } from '../../common/favicon'
import { formatTime, isNotchSurface, nowPlayingTab, positionNow, siteOf, type NotchHost } from './host'
import type { MediaPosition } from '../../../shared/state/split'
import './notch.css'

const NONE: OverlaySurfaceState[] = []

export function NotchApp({ host, windowId }: { host: NotchHost; windowId: string }) {
  return host.part === 'command' ? <NotchCommand windowId={windowId} notch={host.notch} /> : <NotchNowPlaying windowId={windowId} pill={host.pill} tabId={host.tabId} />
}

function NotchCommand({ windowId, notch }: { windowId: string; notch: boolean }) {
  const surfaces = useCluState((s) => s.windows[windowId]?.overlay.surfaces ?? NONE)
  const instance = surfaces.find((i) => i.surface === 'command' && isNotchSurface(i))
  const Surface = registry.command
  if (!instance || !Surface) return null
  return (
    <div className="clu-notch-command" data-notch={String(notch)}>
      <div className="clu-notch-rim">
        <div key={instance.instanceId} data-surface="command" data-instance-id={instance.instanceId} data-layer="top">
          <Surface instance={instance} windowId={windowId} />
        </div>
      </div>
    </div>
  )
}

function usePanelHeight(): number {
  const [height, setHeight] = useState(() => window.innerHeight)
  useEffect(() => {
    const update = () => setHeight(window.innerHeight)
    window.addEventListener('resize', update)
    return () => window.removeEventListener('resize', update)
  }, [])
  return height
}

const icon = { width: 18, height: 18, viewBox: '0 0 16 16', 'aria-hidden': true } as const
const PlayIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><path d="M5 3.4v9.2a.6.6 0 0 0 .9.5l7.3-4.6a.6.6 0 0 0 0-1L5.9 2.9a.6.6 0 0 0-.9.5Z" /></svg>
)
const PauseIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><rect x="4" y="3" width="2.8" height="10" rx=".8" /><rect x="9.2" y="3" width="2.8" height="10" rx=".8" /></svg>
)
const PreviousIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><rect x="1.25" y="2.5" width="1.8" height="11" rx=".7" /><path d="M14.75 3.3v9.4a.6.6 0 0 1-.9.5L4.9 8.5a.6.6 0 0 1 0-1l8.95-4.7a.6.6 0 0 1 .9.5Z" /></svg>
)
const NextIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><rect x="12.95" y="2.5" width="1.8" height="11" rx=".7" /><path d="M1.25 3.3v9.4a.6.6 0 0 0 .9.5l8.95-4.7a.6.6 0 0 0 0-1L2.15 2.8a.6.6 0 0 0-.9.5Z" /></svg>
)
const PipIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="none" stroke="currentColor" strokeWidth={1.4} strokeLinejoin="round" {...p}>
    <rect x="1.5" y="3" width="13" height="10" rx="2" />
    <rect x="8" y="8" width="5" height="3.5" rx="1" fill="currentColor" stroke="none" />
  </svg>
)

function Wave({ playing }: { playing: boolean }) {
  return (
    <span className="clu-notch-wave" data-playing={String(playing)} aria-hidden="true">
      <i /><i /><i /><i /><i />
    </span>
  )
}

function Artwork({ favicon, title, size }: { favicon: string | null; title: string; size: number }) {
  // A junk favicon (a script URL, a stray string) reads as none: the letter tile shows instead.
  const src = safeIconSrc(favicon)
  return (
    <span className="clu-notch-art" style={{ width: size, height: size }}>
      {src ? <img src={src} alt="" draggable={false} /> : <LetterTile text={title} size={Math.round(size * 0.6)} />}
    </span>
  )
}

// The playback position, moved on twice a second from the browser's last report; a drag seeks on release.
function Scrubber({ tabId, position }: { tabId: string; position: MediaPosition | null }) {
  const [now, setNow] = useState(() => Date.now())
  const [drag, setDrag] = useState<number | null>(null)
  const moving = position !== null && position.rate > 0
  useEffect(() => {
    if (!moving) return
    const timer = window.setInterval(() => setNow(Date.now()), 500)
    return () => window.clearInterval(timer)
  }, [moving])
  const at = positionNow(position, Math.max(now, position?.at ?? 0))
  if (!at) return null
  const value = drag ?? at.positionMs
  const seek = () => {
    if (drag === null) return
    void clu().media.seek({ tabId, positionMs: Math.round(drag) })
    setDrag(null)
  }
  return (
    <div className="clu-notch-scrub">
      <span className="clu-notch-time">{formatTime(value)}</span>
      <input
        type="range"
        min={0}
        max={at.durationMs}
        step={1000}
        value={value}
        aria-label="Playback position"
        aria-valuetext={`${formatTime(value)} of ${formatTime(at.durationMs)}`}
        style={{ '--notch-progress': `${(value / at.durationMs) * 100}%` } as CSSProperties}
        onChange={(e) => setDrag(Number(e.currentTarget.value))}
        onPointerUp={seek}
        onKeyUp={seek}
        onBlur={seek}
      />
      <span className="clu-notch-time">{formatTime(at.durationMs)}</span>
    </div>
  )
}

function NotchNowPlaying({ windowId, pill, tabId }: { windowId: string; pill: NotchHost['pill']; tabId: string | null }) {
  const tab = useCluState((s) => nowPlayingTab(s, windowId, tabId))
  const spaceName = useCluState((s) => {
    const t = nowPlayingTab(s, windowId, tabId)
    return t?.spaceId ? (s.spaces[t.spaceId]?.name ?? '') : ''
  })
  // The browser sizes the panel to the pill, or to the pill plus the card while the pointer is over it.
  const expanded = usePanelHeight() > pill.height + 4
  if (!tab) return null
  const title = tab.titleOverride || tab.title || siteOf(tab.url) || 'Now playing'
  const playing = tab.mediaPlaying
  const detail = [siteOf(tab.url), spaceName].filter(Boolean).join(' · ')
  const focus = () => void clu().media.focus({ tabId: tab.id })
  return (
    <div
      className="clu-notch-now"
      style={{ '--notch-pill-w': `${pill.width}px`, '--notch-pill-h': `${pill.height}px` } as CSSProperties}
      data-expanded={String(expanded)} data-state={playing ? 'playing' : 'paused'} data-media-tab-id={tab.id}>
      <button type="button" className="clu-notch-pill" aria-label={title} onClick={focus}>
        <Artwork favicon={tab.favicon} title={title} size={20} />
        <Wave playing={playing} />
      </button>
      {expanded ? (
        <section className="clu-notch-card" aria-label="Now playing">
          <div className="clu-notch-card-head">
            <button type="button" className="clu-notch-card-art" aria-label={`Show ${title}`} onClick={focus}>
              <Artwork favicon={tab.favicon} title={title} size={56} />
            </button>
            <div className="clu-notch-card-text">
              <div className="clu-notch-card-title">{title}</div>
              {detail ? <div className="clu-notch-card-detail">{detail}</div> : null}
            </div>
            <Wave playing={playing} />
          </div>
          <Scrubber tabId={tab.id} position={tab.mediaPosition ?? null} />
          <div className="clu-notch-card-controls">
            <button type="button" aria-label="Previous track" disabled={!tab.mediaActions.includes('previous')} onClick={() => void clu().media.previous({ tabId: tab.id })}><PreviousIcon /></button>
            <button type="button" className="clu-notch-toggle" aria-label={playing ? 'Pause' : 'Play'} onClick={() => void clu().media.toggle({ tabId: tab.id })}>
              {playing ? <PauseIcon width={24} height={24} /> : <PlayIcon width={24} height={24} />}
            </button>
            <button type="button" aria-label="Next track" disabled={!tab.mediaActions.includes('next')} onClick={() => void clu().media.next({ tabId: tab.id })}><NextIcon /></button>
            <button type="button" className="clu-notch-pip" aria-label="Picture in picture" onClick={() => void clu().media.pictureInPicture({ tabId: tab.id })}><PipIcon /></button>
          </div>
        </section>
      ) : null}
    </div>
  )
}
