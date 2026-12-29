// Reader: the article in one column over its own page. It is drawn in the page, in a closed
// shadow root Rio's isolated world makes, so links, zoom, Find, selection, printing and the page menu work as they do
// on the page, and the page under it stays as it was: leaving Reader takes the root away. The page is inert meanwhile.
import { DEFAULT_READER_LOOK, READER_FONTS, READER_TEXT_SIZES, READER_THEMES, READER_WIDTHS, type ReaderLook } from '../../../shared/reading'
import { readArticle, type Distilled } from './article'

/** `stopped`: nobody waits for this any more (the browser closed Reader, or waits anew). */
export type ReaderEvent = { kind: 'closed' } | { kind: 'stopped' } | { kind: 'look'; rect: { x: number; y: number; width: number; height: number } }

const FONTS: Record<ReaderLook['font'], string> = {
  serif: 'ui-serif, "New York", "Iowan Old Style", Georgia, serif',
  sans: '-apple-system, BlinkMacSystemFont, system-ui, sans-serif',
  mono: 'ui-monospace, "SF Mono", Menlo, monospace'
}
const WIDTHS: Record<ReaderLook['width'], string> = { narrow: '540px', medium: '680px', wide: '880px' }
const LIGHT = '--paper: #fdfcf9; --ink: #24221e; --dim: #6f6a61; --link: #2b5fc7; --rule: #e2ddd2; --fill: rgb(60 50 30 / 6%); --scheme: only light;'
const SEPIA = '--paper: #f4e9d2; --ink: #46371f; --dim: #7d6a4b; --link: #8f4d0c; --rule: #dcc9a2; --fill: rgb(90 60 20 / 9%); --scheme: only light;'
const DARK = '--paper: #1b1b1d; --ink: #e6e4e0; --dim: #a09d97; --link: #8fb2ff; --rule: #3a3a3d; --fill: rgb(255 255 255 / 8%); --scheme: dark;'

const oneOf = <T>(list: readonly T[], v: unknown, fallback: T): T => (list.includes(v as T) ? (v as T) : fallback)

/** The look's own rules; anything the browser would not send reads as the default. */
export function lookCss(look: Partial<ReaderLook> | null | undefined): string {
  const font = oneOf(READER_FONTS, look?.font, DEFAULT_READER_LOOK.font)
  const width = oneOf(READER_WIDTHS, look?.width, DEFAULT_READER_LOOK.width)
  const theme = oneOf(READER_THEMES, look?.theme, DEFAULT_READER_LOOK.theme)
  const size = oneOf<number>(READER_TEXT_SIZES, look?.size, DEFAULT_READER_LOOK.size)
  const base = `:host { --font: ${FONTS[font]}; --size: ${size}px; --column: ${WIDTHS[width]}; }`
  if (theme === 'auto') return `${base} :host { ${LIGHT} } @media (prefers-color-scheme: dark) { :host { ${DARK} } }`
  return `${base} :host { ${theme === 'dark' ? DARK : theme === 'sepia' ? SEPIA : LIGHT} }`
}

const SHEET = `
* { box-sizing: border-box; }
.scroll { position: absolute; inset: 0; overflow: auto; overscroll-behavior: contain; outline: none; color-scheme: var(--scheme); background: var(--paper); color: var(--ink); font: var(--size)/1.62 var(--font); -webkit-font-smoothing: antialiased; }
main { max-width: calc(var(--column) + 64px); margin: 0 auto; padding: 72px 32px 120px; overflow-wrap: break-word; }
h1.title { margin: 0 0 10px; font-size: 1.8em; line-height: 1.18; font-weight: 700; text-wrap: balance; }
.meta { margin: 0 0 1.8em; color: var(--dim); font: 13px/1.5 -apple-system, BlinkMacSystemFont, system-ui, sans-serif; }
h1, h2, h3, h4, h5, h6 { margin: 1.5em 0 .5em; line-height: 1.25; text-wrap: balance; }
h1, h2 { font-size: 1.3em; } h3 { font-size: 1.12em; } h4, h5, h6 { font-size: 1em; }
p, ul, ol, dl, blockquote, pre, table, figure { margin: 0 0 1.05em; }
ul, ol { padding-inline-start: 1.5em; } li + li { margin-top: .3em; } dd { margin-inline-start: 1.5em; }
a { color: var(--link); text-decoration-thickness: .06em; text-underline-offset: .16em; } a:hover { text-decoration-thickness: .12em; }
img { display: block; max-width: 100%; height: auto; margin: 0 auto; border-radius: 8px; }
figcaption, caption { margin-top: .5em; color: var(--dim); font: .76em/1.45 -apple-system, BlinkMacSystemFont, system-ui, sans-serif; }
blockquote { padding-inline-start: 1em; border-inline-start: 3px solid var(--rule); color: var(--dim); }
code, kbd, samp { font: .86em ui-monospace, "SF Mono", Menlo, monospace; }
pre { overflow-x: auto; padding: 12px 14px; border-radius: 8px; background: var(--fill); font: .8em/1.5 ui-monospace, "SF Mono", Menlo, monospace; } pre code { font: inherit; }
table { display: block; overflow-x: auto; border-collapse: collapse; } td, th { padding: 6px 10px; border: 1px solid var(--rule); font-size: .86em; text-align: start; }
hr { margin: 2em 0; border: 0; border-top: 1px solid var(--rule); }
::selection { background: color-mix(in srgb, var(--link) 28%, transparent); }
.bar { position: absolute; top: 14px; inset-inline-end: 22px; display: flex; gap: 6px; }
button { all: unset; box-sizing: border-box; display: grid; place-items: center; width: 34px; height: 30px; border-radius: 9px; background: color-mix(in srgb, var(--ink) 8%, var(--paper)); color: var(--ink); font: 600 14px/1 -apple-system, BlinkMacSystemFont, system-ui, sans-serif; cursor: default; }
button:hover { background: color-mix(in srgb, var(--ink) 15%, var(--paper)); } button:focus-visible, a:focus-visible { outline: 2px solid var(--link); outline-offset: 2px; }
@media print { .bar { display: none; } .scroll { position: static; overflow: visible; } main { padding: 0; max-width: none; } }
`

// In the page's own document, so a print shows the article and a scroll stays in it.
const PAGE_SHEET = `
html[data-rio-reader-on] { overflow: hidden !important; }
[data-rio-reader] { all: initial !important; position: fixed !important; inset: 0 !important; z-index: 2147483646 !important; display: block !important; }
@media print { html[data-rio-reader-on] { overflow: visible !important; } html[data-rio-reader-on] > body { display: none !important; } [data-rio-reader] { position: static !important; } }
`

export interface Reader {
  readonly on: boolean
  /** The shown article's root, for the translation. */
  readonly root: ShadowRoot | null
  show(found: Distilled | null | undefined, look: Partial<ReaderLook> | null | undefined): boolean
  restyle(look: Partial<ReaderLook> | null | undefined): void
  hide(): void
  /** The next thing the reader's own buttons or Escape asked for. */
  event(): Promise<ReaderEvent>
}

export function createReader(doc: Document, mode: ShadowRootMode = 'closed'): Reader {
  const lookSheet = new CSSStyleSheet()
  const sheet = new CSSStyleSheet()
  sheet.replaceSync(SHEET)
  const pageSheet = new CSSStyleSheet()
  pageSheet.replaceSync(PAGE_SHEET)
  let host: HTMLElement | null = null
  let shadow: ShadowRoot | null = null
  let wasInert = false
  let waiting: ((e: ReaderEvent) => void) | null = null
  const queue: ReaderEvent[] = []

  const emit = (e: ReaderEvent) => {
    if (waiting) {
      const w = waiting
      waiting = null
      w(e)
    } else if (queue.length < 4) queue.push(e)
  }
  const onKey = (e: KeyboardEvent) => {
    if (!e.isTrusted || e.key !== 'Escape' || e.isComposing || e.metaKey || e.ctrlKey || e.altKey) return
    e.preventDefault()
    e.stopImmediatePropagation()
    takeDown()
    emit({ kind: 'closed' })
  }
  const button = (label: string, face: string, act: (at: HTMLElement) => void) => {
    const b = doc.createElement('button')
    b.type = 'button'
    b.textContent = face
    b.title = label
    b.setAttribute('aria-label', label)
    b.addEventListener('click', (e) => {
      if (e.isTrusted) act(b)
    })
    return b
  }

  function takeDown(): void {
    if (!host) return
    window.removeEventListener('keydown', onKey, true)
    host.remove()
    host = null
    shadow = null
    doc.documentElement.removeAttribute('data-rio-reader-on')
    if (doc.adoptedStyleSheets) doc.adoptedStyleSheets = doc.adoptedStyleSheets.filter((s) => s !== pageSheet)
    if (doc.body) doc.body.inert = wasInert
  }

  return {
    get on() {
      return host !== null
    },
    get root() {
      return shadow
    },
    show(found, look) {
      const article = readArticle(doc, found)
      if (!article) return false
      takeDown()
      queue.length = 0
      lookSheet.replaceSync(lookCss(look))
      host = doc.createElement('div')
      host.setAttribute('data-rio-reader', '')
      shadow = host.attachShadow({ mode })
      shadow.adoptedStyleSheets = [lookSheet, sheet]
      const scroll = doc.createElement('div')
      scroll.className = 'scroll'
      scroll.tabIndex = -1
      const main = doc.createElement('main')
      if (article.dir) main.dir = article.dir
      if (article.lang) main.lang = article.lang
      const title = doc.createElement('h1')
      title.className = 'title'
      title.textContent = article.title
      const meta = doc.createElement('p')
      meta.className = 'meta'
      meta.setAttribute('translate', 'no')
      meta.textContent = [article.byline, article.site, `${article.minutes} min read`].filter(Boolean).join(' · ')
      main.append(title, meta, article.body)
      scroll.append(main)
      const bar = doc.createElement('div')
      bar.className = 'bar'
      bar.setAttribute('translate', 'no')
      bar.append(
        button('Text and colors', 'Aa', (at) => {
          const r = at.getBoundingClientRect()
          emit({ kind: 'look', rect: { x: r.x, y: r.y, width: r.width, height: r.height } })
        }),
        button('Close Reader', '✕', () => {
          takeDown()
          emit({ kind: 'closed' })
        })
      )
      const root = shadow
      // A footnote or a heading of this page: its target is in the column, where the page's own fragment can't reach.
      root.addEventListener('click', (e) => {
        const link = (e.target as Element | null)?.closest?.('a[href]') as HTMLAnchorElement | null
        if (!link?.hash || link.href.split('#')[0] !== doc.location.href.split('#')[0]) return
        e.preventDefault()
        let name = link.hash.slice(1)
        try {
          name = decodeURIComponent(name)
        } catch {
          // A stray % stays as it is.
        }
        root.getElementById(name)?.scrollIntoView({ block: 'start' })
      })
      root.append(scroll, bar)
      wasInert = doc.body?.inert ?? false
      if (doc.body) doc.body.inert = true
      doc.documentElement.setAttribute('data-rio-reader-on', '')
      if (doc.adoptedStyleSheets) doc.adoptedStyleSheets = [...doc.adoptedStyleSheets, pageSheet]
      doc.documentElement.append(host)
      window.addEventListener('keydown', onKey, true)
      scroll.focus({ preventScroll: true })
      return true
    },
    restyle(look) {
      const scroll = shadow?.querySelector<HTMLElement>('.scroll')
      // The place in the article stays where it was as the text grows or narrows.
      const before = scroll && scroll.scrollHeight > 0 ? scroll.scrollTop / scroll.scrollHeight : 0
      lookSheet.replaceSync(lookCss(look))
      if (scroll && before > 0) scroll.scrollTop = before * scroll.scrollHeight
    },
    hide() {
      takeDown()
      const w = waiting
      waiting = null
      w?.({ kind: 'stopped' })
    },
    event() {
      const next = queue.shift()
      if (next) return Promise.resolve(next)
      // A newer wait replaces the older one, whose caller is gone.
      waiting?.({ kind: 'stopped' })
      return new Promise((resolve) => {
        waiting = resolve
      })
    }
  }
}
