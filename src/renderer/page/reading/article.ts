// The article Chromium's extraction found (components/web_distiller, Mozilla's Readability), rebuilt for Reader. Its
// HTML comes from the page, so none of it is used as is: the text goes into elements made here, from a short list of
// tags, and only http(s) links and pictures keep their address.

/** What Chromium's distiller script answers. */
export interface Distilled { title?: unknown; byline?: unknown; siteName?: unknown; content?: unknown; dir?: unknown; lang?: unknown }

export interface Article { title: string; byline: string; site: string; dir: 'ltr' | 'rtl' | ''; lang: string; minutes: number; body: DocumentFragment }

const KEEP = new Set([
  'P', 'H1', 'H2', 'H3', 'H4', 'H5', 'H6', 'UL', 'OL', 'LI', 'DL', 'DT', 'DD', 'BLOCKQUOTE', 'PRE', 'CODE', 'KBD', 'SAMP', 'EM', 'STRONG', 'B', 'I', 'U', 'S', 'MARK',
  'SMALL', 'SUB', 'SUP', 'ABBR', 'CITE', 'Q', 'TIME', 'A', 'IMG', 'FIGURE', 'FIGCAPTION', 'BR', 'HR', 'TABLE', 'THEAD', 'TBODY', 'TFOOT', 'TR', 'TD', 'TH', 'CAPTION'
])
/** Dropped with everything in them; every other unknown tag leaves its children. */
const DROP = new Set(['SCRIPT', 'STYLE', 'NOSCRIPT', 'TEMPLATE', 'IFRAME', 'OBJECT', 'EMBED', 'FORM', 'INPUT', 'BUTTON', 'SELECT', 'TEXTAREA', 'SVG', 'CANVAS', 'VIDEO', 'AUDIO', 'LINK', 'META'])
const MAX_NODES = 20_000
const MAX_DEPTH = 200
const WORDS_A_MINUTE = 230
/** Less text than this is no article. */
export const MIN_ARTICLE_CHARS = 200

const text = (v: unknown, max: number): string => (typeof v === 'string' ? v.replace(/\s+/g, ' ').trim().slice(0, max) : '')

function webUrl(raw: string | null, base: string): URL | null {
  if (!raw) return null
  try {
    const u = new URL(raw, base)
    return u.protocol === 'http:' || u.protocol === 'https:' ? u : null
  } catch {
    return null
  }
}

/** `from`'s children as fresh elements of `doc`. */
function rebuild(doc: Document, from: Node, into: Node, budget: { nodes: number }, depth: number): void {
  if (depth > MAX_DEPTH) return
  for (const child of Array.from(from.childNodes)) {
    if (budget.nodes-- <= 0) return
    if (child.nodeType === 3) {
      into.appendChild(doc.createTextNode(child.nodeValue ?? ''))
      continue
    }
    if (child.nodeType !== 1) continue
    const el = child as Element
    const tag = el.tagName.toUpperCase()
    if (DROP.has(tag)) continue
    if (!KEEP.has(tag)) {
      rebuild(doc, el, into, budget, depth + 1)
      continue
    }
    const made = doc.createElement(tag.toLowerCase())
    if (tag === 'IMG') {
      const src = webUrl(el.getAttribute('src'), doc.baseURI)
      if (!src) continue
      const img = made as HTMLImageElement
      img.src = src.href
      img.alt = text(el.getAttribute('alt'), 1000)
      img.loading = 'lazy'
      into.appendChild(img)
      continue
    }
    if (tag === 'A') {
      const href = webUrl(el.getAttribute('href'), doc.baseURI)
      if (href) (made as HTMLAnchorElement).href = href.href
    }
    if (tag === 'TD' || tag === 'TH') {
      for (const span of ['colspan', 'rowspan']) {
        const n = Number(el.getAttribute(span))
        if (Number.isInteger(n) && n > 1 && n <= 100) made.setAttribute(span, String(n))
      }
    }
    // Footnotes link to these; Reader scrolls to them itself.
    const anchor = el.id || el.getAttribute('name')
    if (anchor && anchor.length <= 256) made.id = anchor
    if (el.getAttribute('translate') === 'no' || tag === 'PRE' || tag === 'CODE') made.setAttribute('translate', 'no')
    rebuild(doc, el, made, budget, depth + 1)
    into.appendChild(made)
  }
}

const sameWords = (a: string, b: string) => a.replace(/\s+/g, ' ').trim().toLowerCase() === b.replace(/\s+/g, ' ').trim().toLowerCase()

/** The article to show, or null when the page has none. */
export function readArticle(doc: Document, found: Distilled | null | undefined): Article | null {
  if (!found || typeof found.content !== 'string') return null
  // An inert document: nothing in it loads or runs.
  const parsed = new DOMParser().parseFromString(found.content, 'text/html')
  const body = doc.createDocumentFragment()
  rebuild(doc, parsed.body, body, { nodes: MAX_NODES }, 0)
  const words = (body.textContent ?? '').trim()
  if (words.length < MIN_ARTICLE_CHARS) return null
  const title = text(found.title, 300) || text(doc.title, 300)
  // The title shows above the column; the article's own heading would show it twice.
  const heading = Array.from(body.querySelectorAll('h1, h2')).find((h) => sameWords(h.textContent ?? '', title))
  heading?.remove()
  // Scripts without spaces between words count their characters.
  const spaced = words.split(/\s+/).length
  const dense = (words.match(/[\u3040-\u30ff\u3400-\u9fff\uac00-\ud7af\u0e00-\u0e7f]/g) ?? []).length
  return {
    title,
    byline: text(found.byline, 200),
    site: text(found.siteName, 100) || doc.location.hostname.replace(/^www\./, ''),
    dir: found.dir === 'rtl' || found.dir === 'ltr' ? found.dir : '',
    lang: text(found.lang, 35) || doc.documentElement.lang,
    minutes: Math.max(1, Math.round((spaced + dense / 2) / WORDS_A_MINUTE)),
    body
  }
}
