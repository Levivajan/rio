// The Reader and Translate buttons of the URL pill and the Mini window toolbar. Reader shows
// for a page that reads as an article, pressed while it is on; a right-click sets its text and colors. Translate shows
// when Rio offers to translate the page, is translating it or has translated it, and opens its panel.
import type { MouseEvent } from 'react'
import { languageName } from '../../../shared/reading'
import { readerOf, readingPageId, translationOf } from '../../../shared/state/reading'
import type { Rect } from '../../../shared/types'
import { clu } from '../../common/clu'
import { IconButton } from '../../common/IconButton'
import { useCluState, useWindowId } from '../../common/useCluState'
import './readingButtons.css'

const line = { width: 17, height: 17, viewBox: '0 0 17 17', fill: 'none', stroke: 'currentColor', strokeWidth: 1.4, strokeLinecap: 'round', strokeLinejoin: 'round', 'aria-hidden': true } as const
/** A page with a heading and lines of text. */
const ReaderIcon = () => (
  <svg {...line}>
    <rect x="2.6" y="1.1" width="11.8" height="14.8" rx="2.6" />
    <path d="M5.6 5h5.8M5.6 8.5h5.8M5.6 12h3.4" />
  </svg>
)
/** A letter of one script and a character of another. */
const TranslateIcon = () => (
  <svg {...line}>
    <path d="M1.4 4.1h8.2M5.5 2.2v1.9M8 4.1C7.4 7 5 9.6 2 10.700M3.3 6.300c.9 1.9 2.7 3.4 4.7 4.1" />
    <path d="m8.3 15.3 3.4-8.4 3.4 8.400M9.5 12.500h4.4" />
  </svg>
)

const rectOf = (e: MouseEvent<HTMLElement>): Rect => {
  const r = e.currentTarget.getBoundingClientRect()
  return { x: r.x, y: r.y, width: r.width, height: r.height }
}

export interface ReadingShown {
  tabId: string | null
  /** A button that shows only on hover, one that always shows, or none. */
  reader: 'hover' | 'on' | null
  translate: 'offer' | 'translating' | 'translated' | null
}

/** Which of the two buttons the window's page has. */
export function useReadingShown(): ReadingShown {
  const windowId = useWindowId() ?? ''
  const tabId = useCluState((s) => readingPageId(s, windowId))
  const reader = useCluState((s) => readerOf(s, windowId))
  const status = useCluState((s) => translationOf(s, windowId)?.status ?? 'none')
  return { tabId, reader: !tabId ? null : reader.on ? 'on' : reader.available ? 'hover' : null, translate: !tabId || status === 'none' ? null : status }
}

export function ReaderButton({ tabId, on, className = '' }: { tabId: string; on: boolean; className?: string }) {
  const windowId = useWindowId() ?? ''
  const open = useCluState((s) => s.windows[windowId]?.overlay.surfaces.some((o) => o.surface === 'reader-look') ?? false)
  return (
    <IconButton
      aria-label={on ? 'Close Reader' : 'Show Reader'}
      command="reader.toggle"
      aria-pressed={on}
      aria-expanded={open}
      className={`clu-reading-button ${className}`}
      data-reader-button
      onClick={() => void clu().reader.toggle({ tabId })}
      onContextMenu={(e) => {
        e.preventDefault()
        e.stopPropagation()
        void clu().reader.openLook({ anchor: rectOf(e) })
      }}
    >
      <ReaderIcon />
    </IconButton>
  )
}

export function TranslateButton({ status, className = '' }: { status: 'offer' | 'translating' | 'translated'; className?: string }) {
  const windowId = useWindowId() ?? ''
  const source = useCluState((s) => translationOf(s, windowId)?.source ?? null)
  const target = useCluState((s) => translationOf(s, windowId)?.target ?? '')
  const open = useCluState((s) => s.windows[windowId]?.overlay.surfaces.some((o) => o.surface === 'translate') ?? false)
  const label = status === 'offer' ? `Translate from ${languageName(source)}` : status === 'translating' ? 'Translating…' : `Translated to ${languageName(target)}`
  return (
    <IconButton
      aria-label={label}
      aria-haspopup="dialog"
      aria-expanded={open}
      className={`clu-reading-button ${className}`}
      data-translate-button={status}
      onClick={(e) => void clu().translate.open({ anchor: rectOf(e) })}
    >
      <TranslateIcon />
    </IconButton>
  )
}
