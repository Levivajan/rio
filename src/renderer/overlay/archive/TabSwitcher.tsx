// Ctrl+Tab switcher: up to 5 recent tabs as cards with a preview (or a large favicon
// tile) and the title. A split is one card with its panes' previews side by side or stacked, as they stand on
// screen, and their icons under them. A passive surface that never takes focus; the keys and the Ctrl release reach
// the browser through its own monitor. The pointer selects the card it moves over. Clicking a card commits it, on the primary button's
// release: the hand still holds Control, and on Mac a Control click is a secondary click that never fires click.
import { useRef, type CSSProperties } from 'react'
import { safeIconSrc } from '../../common/favicon'
import { LetterTile } from '../../common/LetterTile'
import type { SurfaceProps } from '../core/types'
import { clu } from '../../common/clu'

export interface SwitcherPageProps { tabId: string; title: string; host: string; favicon: string | null; thumb: string | null }
export interface SwitcherPaneProps extends SwitcherPageProps {
  /** The pane's share of the split, in (0, 1]. */
  share: number
}
export interface SwitcherCardProps extends SwitcherPageProps {
  /** A split's panes in pane order; empty for a tab. */
  panes: SwitcherPaneProps[]
  dir: 'row' | 'col'
}

const THUMB = /^data:image\/(png|jpeg);base64,/
/** The base64 of kMaxThumbnailBytes (clu_tab_thumbnails.cc) with its prefix. */
const MAX_THUMB_URL = 350 * 1024
const MAX_PANES = 4

const str = (v: unknown): string => (typeof v === 'string' ? v : '')
const object = (v: unknown): Record<string, unknown> => (v && typeof v === 'object' ? v : {}) as Record<string, unknown>
const thumbSrc = (v: unknown): string | null => (typeof v === 'string' && v.length <= MAX_THUMB_URL && THUMB.test(v) ? v : null)

function readPage(v: unknown): SwitcherPageProps | null {
  const o = object(v)
  const tabId = str(o.tabId)
  return tabId ? { tabId, title: str(o.title), host: str(o.host), favicon: safeIconSrc(o.favicon), thumb: thumbSrc(o.thumb) } : null
}

function readPanes(v: unknown): SwitcherPaneProps[] {
  const panes = (Array.isArray(v) ? v.slice(0, MAX_PANES) : []).flatMap((p: unknown) => {
    const page = readPage(p)
    const share = object(p).share
    return page ? [{ ...page, share: typeof share === 'number' && share > 0 && share <= 1 ? share : 0.5 }] : []
  })
  return panes.length > 1 ? panes : []
}

/** Reads the props defensively: a junk card is dropped, a bad selection reads as none. */
export function readSwitcherProps(props: unknown): { cards: SwitcherCardProps[]; selected: number } {
  const p = object(props)
  const cards = (Array.isArray(p.cards) ? p.cards : []).flatMap((c: unknown): SwitcherCardProps[] => {
    const page = readPage(c)
    return page ? [{ ...page, panes: readPanes(object(c).panes), dir: object(c).dir === 'col' ? 'col' : 'row' }] : []
  })
  const selected = typeof p.selected === 'number' && Number.isInteger(p.selected) ? p.selected : -1
  return { cards, selected }
}

function Preview({ page, size = 40, style }: { page: SwitcherPageProps; size?: number; style?: CSSProperties }) {
  return (
    <div className="clu-switcher-preview" style={style}>
      {page.thumb ? (
        <img src={page.thumb} alt="" draggable={false} />
      ) : page.favicon ? (
        <img className="clu-switcher-favicon-large" src={page.favicon} width={size} height={size} alt="" draggable={false} />
      ) : (
        <LetterTile text={page.title || page.host} size={size} />
      )}
    </div>
  )
}

function Icon({ page }: { page: SwitcherPageProps }) {
  return page.favicon
    ? <img className="clu-switcher-favicon" src={page.favicon} alt="" draggable={false} />
    : <LetterTile text={page.title || page.host} />
}

export function TabSwitcher({ instance }: SurfaceProps) {
  const { cards, selected } = readSwitcherProps(instance.props)
  // Where the pointer was seen first: cards that show or move under a resting pointer keep the keys' selection.
  const rest = useRef<{ x: number; y: number } | null>(null)
  return (
    <div className="clu-switcher" role="listbox" aria-label="Recent tabs" data-count={cards.length}>
      {cards.map((c, i) => (
        <div
          key={c.tabId}
          role="option"
          aria-selected={i === selected}
          aria-label={c.panes.length > 0 ? c.panes.map((p) => p.title || p.host).join(', ') : undefined}
          className="clu-switcher-card"
          data-tab-id={c.tabId}
          onPointerMove={(e) => {
            const from = rest.current
            rest.current = { x: e.screenX, y: e.screenY }
            const moved = from !== null && (from.x !== e.screenX || from.y !== e.screenY)
            if (moved && i !== selected) void clu().switcher.respond({ action: 'point', tabId: c.tabId })
          }}
          onPointerDown={(e) => e.preventDefault()}
          onPointerUp={(e) => {
            if (e.button === 0) void clu().switcher.respond({ action: 'commit', tabId: c.tabId })
          }}
          onContextMenu={(e) => e.preventDefault()}
        >
          {c.panes.length > 0 ? (
            <>
              <div className="clu-switcher-split" data-dir={c.dir}>
                {c.panes.map((p) => <Preview key={p.tabId} page={p} size={24} style={{ flexGrow: p.share }} />)}
              </div>
              <div className="clu-switcher-label" data-split="">
                {c.panes.map((p) => <span key={p.tabId} style={c.dir === 'row' ? { flexGrow: p.share } : undefined}><Icon page={p} /></span>)}
              </div>
            </>
          ) : (
            <>
              <Preview page={c} />
              <div className="clu-switcher-label">
                <Icon page={c} />
                <span className="clu-switcher-title">{c.title}</span>
              </div>
            </>
          )}
        </div>
      ))}
    </div>
  )
}
