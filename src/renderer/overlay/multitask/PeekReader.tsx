// Reader in Peek (beta.peekReader): the Peek page's article as one calm column in the card,
// with the text size control at its top, under the Peek's bar (the site). The browser hides the page while Reader shows, so this column, drawn in the
// under-peek overlay under it, is what the card holds; Escape closes the Peek as on the page.
import { useEffect, useRef, useState, type KeyboardEvent } from 'react'
import type { PeekReader as Article, PeekReaderBlock } from '../../../shared/state/multitask'
import type { Json } from '../../../shared/types'
import { clu } from '../../common/clu'
import './reader.css'

/** The beta switch (registered in settings.ts, default false). */
export const PEEK_READER_KEY = 'beta.peekReader'
export const peekReaderOn = (global: Readonly<Record<string, Json | undefined>> | undefined): boolean => global?.[PEEK_READER_KEY] === true

/** Text sizes in px; the middle one is the default. */
export const READER_SIZES = [14, 16, 17, 19, 22, 25] as const
const DEFAULT_SIZE = 2
/** The size the user picked lasts for the overlay's life, so the next Peek reads at it too. */
let lastSize: number = DEFAULT_SIZE

export function resetReaderSizeForTesting(): void {
  lastSize = DEFAULT_SIZE
}

/** Consecutive list items group into one list; every other block stands alone. */
export function runs(blocks: readonly PeekReaderBlock[]): { at: number; list: boolean; blocks: PeekReaderBlock[] }[] {
  const out: { at: number; list: boolean; blocks: PeekReaderBlock[] }[] = []
  blocks.forEach((b, i) => {
    const last = out.at(-1)
    if (b.kind === 'li' && last?.list) last.blocks.push(b)
    else out.push({ at: i, list: b.kind === 'li', blocks: [b] })
  })
  return out
}

function Block({ block }: { block: PeekReaderBlock }) {
  switch (block.kind) {
    case 'h':
      return <h2>{block.text}</h2>
    case 'quote':
      return <blockquote>{block.text}</blockquote>
    case 'pre':
      return <pre>{block.text}</pre>
    default:
      return <p>{block.text}</p>
  }
}

export function PeekReader({ article }: { article: Article }) {
  const [size, setSize] = useState(lastSize)
  const root = useRef<HTMLDivElement>(null)
  useEffect(() => {
    root.current?.focus({ preventScroll: true })
  }, [])
  const step = (by: number) => {
    const next = Math.min(READER_SIZES.length - 1, Math.max(0, size + by))
    lastSize = next
    setSize(next)
  }
  const onKeyDown = (e: KeyboardEvent) => {
    if (e.key === 'Escape') {
      e.preventDefault()
      void clu().peek.close({})
    } else if (e.metaKey && (e.key === '=' || e.key === '+')) {
      e.preventDefault()
      step(1)
    } else if (e.metaKey && e.key === '-') {
      e.preventDefault()
      step(-1)
    }
  }
  const minutes = Math.max(1, Math.round(article.minutes) || 1)
  return (
    <div ref={root} data-peek-reader className="clu-reader" tabIndex={-1} role="document" aria-label="Reader" onKeyDown={onKeyDown} onPointerDown={(e) => e.stopPropagation()}>
      <div className="clu-reader-bar">
        <span className="clu-reader-sizes" role="group" aria-label="Text size">
          <button type="button" className="clu-reader-size" aria-label="Smaller text" disabled={size === 0} onClick={() => step(-1)} style={{ fontSize: 11 }}>
            A
          </button>
          <button type="button" className="clu-reader-size" aria-label="Larger text" disabled={size === READER_SIZES.length - 1} onClick={() => step(1)} style={{ fontSize: 15 }}>
            A
          </button>
        </span>
      </div>
      <div className="clu-reader-scroll">
        <article className="clu-reader-col" style={{ fontSize: READER_SIZES[size] }}>
          {article.title ? <h1 className="clu-reader-title">{article.title}</h1> : null}
          <p className="clu-reader-meta">
            {article.byline ? `${article.byline} · ` : ''}
            {minutes} min read
          </p>
          {runs(article.blocks).map((run) =>
            run.list ? (
              <ul key={run.at}>
                {run.blocks.map((b, i) => (
                  <li key={i}>{b.text}</li>
                ))}
              </ul>
            ) : (
              run.blocks.map((b, i) => <Block key={run.at + i} block={b} />)
            )
          )}
        </article>
      </div>
    </div>
  )
}
