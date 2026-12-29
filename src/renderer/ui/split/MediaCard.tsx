// Sidebar media bar: the tab main picked for windows[id].mediaTabId, the most
// recently started audible tab out of sight, as a 33 pt white bar with no title: its favicon brings the
// tab back (media.focus, named by the title), previous and next track go to the page's media session (media.previous,
// media.next), the middle button pauses and plays it (media.toggle) and the last one mutes it (tabs.setMuted).
// Previous and next are off while the page's media session offers no such track (tab.mediaActions), a page with a video
// gets a Picture in Picture button, and a hover shows a ✕ on the corner that pauses it and puts the bar away.
// Settings ▸ Advanced ▸ Sidebar turns the bar off (the tab plays on) or fills it with the space's color.
import type { SVGProps } from 'react'
import { IconButton } from '../../common/IconButton'
import { LetterTile } from '../../common/LetterTile'
import { useCluState, useWindowId } from '../../common/useCluState'
import './split.css'
import { clu } from '../../common/clu'
import type { MediaAction } from '../../../shared/state/split'

const icon = { width: 16, height: 16, viewBox: '0 0 16 16', 'aria-hidden': true } as const
const PlayIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><path d="M5 3.4v9.2a.6.6 0 0 0 .9.5l7.3-4.6a.6.6 0 0 0 0-1L5.9 2.9a.6.6 0 0 0-.9.5Z" /></svg>
)
const PauseIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><rect x="4" y="3" width="2.8" height="10" rx=".8" /><rect x="9.2" y="3" width="2.8" height="10" rx=".8" /></svg>
)
/** Previous and next track, 13.5 x 11: a bar and a triangle. */
const PreviousIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><rect x="1.25" y="2.5" width="1.8" height="11" rx=".7" /><path d="M14.75 3.3v9.4a.6.6 0 0 1-.9.5L4.9 8.5a.6.6 0 0 1 0-1l8.95-4.7a.6.6 0 0 1 .9.5Z" /></svg>
)
const NextIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="currentColor" {...p}><rect x="12.95" y="2.5" width="1.8" height="11" rx=".7" /><path d="M1.25 3.3v9.4a.6.6 0 0 0 .9.5l8.95-4.7a.6.6 0 0 0 0-1L2.15 2.8a.6.6 0 0 0-.9.5Z" /></svg>
)
const SpeakerIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="none" stroke="currentColor" strokeWidth={1.6} strokeLinecap="round" strokeLinejoin="round" {...p}>
    <path d="M2.5 6v4h2.5l3.5 3V3L5 6Z" />
    <path d="M11 5.8a3 3 0 0 1 0 4.4M12.8 4a5.5 5.5 0 0 1 0 8" />
  </svg>
)
const MutedIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="none" stroke="currentColor" strokeWidth={1.6} strokeLinecap="round" strokeLinejoin="round" {...p}>
    <path d="M2.5 6v4h2.5l3.5 3V3L5 6Z" />
    <path d="m11 6 3 4m0-4-3 4" />
  </svg>
)

const PipIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} fill="none" stroke="currentColor" strokeWidth={1.5} strokeLinejoin="round" {...p}>
    <rect x="1.5" y="3" width="13" height="10" rx="2" />
    <rect x="8" y="8" width="5" height="3.5" rx="1" fill="currentColor" stroke="none" />
  </svg>
)
const CloseIcon = (p: SVGProps<SVGSVGElement>) => (
  <svg {...icon} width={8} height={8} fill="none" stroke="currentColor" strokeWidth={2.4} strokeLinecap="round" {...p}><path d="m3 3 10 10M13 3 3 13" /></svg>
)

const NO_TABS: string[] = []

/** The bar, and the bars of the other tabs that play behind it: an edge shows above it, a hover or focus opens them. */
export function MediaCard() {
  const windowId = useWindowId() ?? ''
  const front = useCluState((s) => s.windows[windowId]?.mediaTabId ?? null)
  const behind = useCluState((s) => s.windows[windowId]?.mediaBehind ?? NO_TABS)
  // Settings ▸ Advanced ▸ Sidebar.
  const shown = useCluState((s) => s.settings.global['player.sidebar'] !== false)
  if (!front || !shown) return null
  if (!behind.length) return <MediaBar key={front} tabId={front} label="Now playing" />
  return (
    <div className="clu-media-stack">
      <div className="clu-media-behind">
        <div>
          {[...behind].reverse().map((id) => (
            <MediaBar key={id} tabId={id} label="Also playing" />
          ))}
        </div>
      </div>
      <MediaBar key={front} tabId={front} label="Now playing" />
    </div>
  )
}

function MediaBar({ tabId, label }: { tabId: string; label: string }) {
  const tab = useCluState((s) => s.tabs[tabId])
  const spaceColor = useCluState((s) => s.settings.global['player.spaceColor'] === true)
  if (!tab) return null
  const title = tab.titleOverride || tab.title || tab.url
  const playing = tab.mediaPlaying
  const can = (action: MediaAction) => tab.mediaActions.includes(action)
  return (
    <section
      className="clu-media-card"
      aria-label={label}
      data-media-tab-id={tab.id}
      data-state={playing ? 'playing' : 'paused'}
      data-muted={String(tab.muted)}
      data-space-color={spaceColor || undefined}
    >
      <button type="button" className="clu-media-title" aria-label={title} onClick={() => void clu().media.focus({ tabId: tab.id })}>
        {tab.favicon ? <img className="clu-row-favicon" src={tab.favicon} alt="" draggable={false} /> : <LetterTile text={title} />}
      </button>
      <IconButton aria-label="Previous track" className="clu-media-previous" disabled={!can('previous')} onClick={() => void clu().media.previous({ tabId: tab.id })}>
        <PreviousIcon />
      </IconButton>
      <IconButton aria-label={playing ? 'Pause' : 'Play'} className="clu-media-toggle" onClick={() => void clu().media.toggle({ tabId: tab.id })}>
        {playing ? <PauseIcon /> : <PlayIcon />}
      </IconButton>
      <IconButton aria-label="Next track" className="clu-media-next" disabled={!can('next')} onClick={() => void clu().media.next({ tabId: tab.id })}>
        <NextIcon />
      </IconButton>
      {can('pip') ? (
        <IconButton aria-label="Picture in picture" className="clu-media-pip" data-on={tab.pip ? true : undefined} onClick={() => void clu().media.pictureInPicture({ tabId: tab.id })}>
          <PipIcon />
        </IconButton>
      ) : null}
      <IconButton aria-label={tab.muted ? 'Unmute tab' : 'Mute tab'} className="clu-media-mute" data-muted={String(tab.muted)} onClick={() => void clu().tabs.setMuted({ tabId: tab.id, muted: !tab.muted })}>
        {tab.muted ? <MutedIcon /> : <SpeakerIcon />}
      </IconButton>
      <button type="button" aria-label="Stop and close player" className="clu-media-close" onClick={() => void clu().media.dismiss({ tabId: tab.id })}>
        <CloseIcon />
      </button>
    </section>
  )
}
