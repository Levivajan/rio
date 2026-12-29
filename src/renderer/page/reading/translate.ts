// The page's side of translation: collects the words the page shows, hands them to the
// browser in batches (what is on screen first), writes the translations in place and puts the page's own words back.
// Nothing here leaves the page but to the browser, and the browser's translator runs on the Mac.
import { directionOf, fit, squeeze, type Part } from './runs'

/** `texts`: distinct strings, none translated yet, in the order to translate them. `written`: how many pieces of the
 * page show a translation, so an empty batch says whether the page is done or has no words at all. */
export interface TextBatch { texts: string[]; written: number }

const SKIP = new Set(['SCRIPT', 'STYLE', 'NOSCRIPT', 'TEMPLATE', 'TEXTAREA', 'INPUT', 'SELECT', 'OPTION', 'CODE', 'PRE', 'KBD', 'SAMP', 'SVG', 'MATH', 'IFRAME', 'OBJECT', 'CANVAS'])
/** One batch's most strings and characters; the browser caps them again. */
export const MAX_BATCH_TEXTS = 1500
export const MAX_BATCH_CHARS = 120_000
/** A single string longer than this is data, not prose. */
export const MAX_TEXT_CHARS = 10_000
/** Quiet time after the page adds text before it is collected. */
export const SETTLE_MS = 600
/** A sentence in more pieces than this is a list, and its pieces are translated one by one. */
const MAX_PARTS = 40

export interface PageTranslator {
  /** The next batch for `target`; translations known already are written at once. Empty when nothing is left. */
  collect(target: string): TextBatch
  /** The same in a frame of another site, whose language nobody looked at: nothing when it names another than `target`
   * is from, or when it is an editor. */
  collectFrame(target: string): TextBatch
  /** Translations of the last batch, by index, as they come. */
  apply(out: Record<string, unknown>): number
  /** The last batch is over: a string the translator left out stays as it is, and isn't asked for again. */
  settle(): void
  /** Resolves true when the page has text that isn't translated yet, false when the translation stopped. */
  more(): Promise<boolean>
  /** The page's own words; the translations stay known, so the same language is back at once. */
  restore(): void
  /** Runs `work` with the page's own words in place. */
  withOriginal<T>(work: () => T): T
}

interface Written { original: string; shown: string }
/** Text nodes translated together: one, or the pieces of a sentence that links and bold words cut (runs.ts). */
interface Unit { nodes: Text[]; was: string[]; parts: Part[]; whole: string; block: Element | null }

const LETTER = /\p{L}/u
const words = (node: Text): string => (node.nodeValue ?? '').trim()

function eligible(node: Node): boolean {
  if (!LETTER.test(node.nodeValue ?? '') || (node.nodeValue?.length ?? 0) > MAX_TEXT_CHARS) return false
  for (let el = node.parentElement; el; el = el.parentElement) {
    // `translate="yes"` inside a `no` opts back in, as the attribute says; the nearest one decides.
    const own = el.getAttribute('translate')
    if (SKIP.has(el.tagName.toUpperCase()) || (el as HTMLElement).isContentEditable || el.classList.contains('notranslate')) return false
    if (own === 'no') return false
    if (own === 'yes' || own === '') break
  }
  return true
}

export function createTranslator(doc: Document, readerRoot: () => ShadowRoot | null): PageTranslator {
  const known = new Map<string, string>()
  const written = new Map<Text, Written>()
  /** Sentences whose links have no place in their translation: their pieces go one by one. */
  const unfit = new Set<string>()
  const attributes = new Map<Element, Map<string, { original: string | null; shown: string }>>()
  let waiting: Unit[] = []
  let batch: string[] = []
  let target: string | null = null
  let on = false
  let observer: MutationObserver | null = null
  let timer: ReturnType<typeof setTimeout> | null = null
  let more: ((has: boolean) => void) | null = null
  /** Where text was found: the reader's column, the body, open shadow roots, frames of the same site. */
  const seen = new Set<Node>()
  let watched = new WeakSet<Node>()

  const setText = (node: Text, shown: string) => {
    written.set(node, { original: node.nodeValue ?? '', shown })
    node.nodeValue = shown
  }

  function setAttribute(el: Element, name: string, value: string): void {
    const now = el.getAttribute(name)
    if (now === value) return
    const all = attributes.get(el) ?? new Map<string, { original: string | null; shown: string }>()
    all.set(name, { original: all.get(name)?.original ?? now, shown: value })
    attributes.set(el, all)
    el.setAttribute(name, value)
  }

  /** The words' own block reads in the direction of their language; the page's layout stays where it is. */
  function turn(block: Element | null): void {
    if (!block || !target) return
    const wanted = directionOf(target.split('>').pop() ?? '')
    // A bullet belongs to its list, which keeps the room for it on that side.
    const list = block.tagName === 'LI' ? block.closest('ul, ol') : null
    for (const el of list ? [list, block] : [block]) {
      if (getComputedStyle(el).direction !== wanted) setAttribute(el, 'dir', wanted)
    }
  }

  function write(unit: Unit, translations: readonly string[]): void {
    for (const [i, node] of unit.nodes.entries()) {
      const original = node.nodeValue ?? ''
      const lead = i === 0 ? (/^\s*/.exec(original)?.[0] ?? '') : ''
      const trail = i === unit.nodes.length - 1 ? (/\s*$/.exec(original)?.[0] ?? '') : ''
      setText(node, lead + (translations[i] ?? '') + trail)
    }
    turn(unit.block)
  }

  /** Writes what is known by now; false while words of it are missing. A sentence that can't be cut is written piece by
   * piece as those become known. */
  function settleUnit(unit: Unit): boolean {
    const whole = known.get(unit.whole)
    if (whole === undefined) return false
    if (unit.nodes.length === 1) {
      write(unit, [whole])
      return true
    }
    const parts: Part[] = []
    for (const part of unit.parts) {
      const its = part.marked && part.known === undefined ? known.get(part.text) : part.known
      if (part.marked && its === undefined) return false
      parts.push({ ...part, known: its })
    }
    const cut = fit(parts, whole)
    if (cut) write(unit, cut)
    else unfit.add(unit.whole)
    return true
  }

  const single = (node: Text, block: Element | null): Unit => ({ nodes: [node], was: [node.nodeValue ?? ''], parts: [], whole: words(node), block })

  function unitsOf(run: { node: Text; ok: boolean }[], block: Element | null): Unit[] {
    const alone = () => run.filter((r) => r.ok).map((r) => single(r.node, block))
    let from = 0
    let to = run.length
    while (from < to && !words(run[from]?.node as Text)) from++
    while (to > from && !words(run[to - 1]?.node as Text)) to--
    const nodes = run.slice(from, to)
    const spoken = nodes.filter((r) => LETTER.test(r.node.nodeValue ?? ''))
    if (spoken.length < 2 || nodes.length > MAX_PARTS || !spoken.some((r) => r.ok)) return alone()
    const whole = squeeze(nodes.map((r) => r.node.nodeValue ?? '').join('')).trim()
    if (whole.length > MAX_TEXT_CHARS || unfit.has(whole)) return alone()
    // The words that stand in the sentence itself; the others are in a link or bold words of it.
    let base = nodes[0]?.node.parentElement ?? null
    while (base && !nodes.every((r) => base?.contains(r.node))) base = base.parentElement
    const parts = nodes.map(({ node, ok }): Part => {
      const text = squeeze(node.nodeValue ?? '').trim()
      // Code, names marked `translate="no"` and numbers keep their words, and have to stand in the sentence as they are.
      return { text, marked: !ok ? text !== '' && node.parentElement !== base || LETTER.test(text) : node.parentElement !== base, ...(ok ? {} : { known: text }) }
    })
    return [{ nodes: nodes.map((r) => r.node), was: nodes.map((r) => r.node.nodeValue ?? ''), parts, whole, block }]
  }

  /** The document of a frame of the same site; null for another site's, and for an editor built as a frame. */
  function inside(el: Element): Document | null {
    if (el.tagName !== 'IFRAME' && el.tagName !== 'FRAME') return null
    try {
      const inner = (el as HTMLIFrameElement).contentDocument
      return inner?.body && inner.designMode !== 'on' && !inner.body.isContentEditable ? inner : null
    } catch {
      return null
    }
  }

  /** Every text Rio hasn't translated: the reader's column, the page, its open shadow roots and its own frames. */
  function fresh(limit: number): Unit[] {
    const out: Unit[] = []
    const roots: Node[] = []
    const inline = new Map<Element, boolean>()
    const isInline = (el: Element): boolean => {
      let is = inline.get(el)
      if (is === undefined) {
        const display = getComputedStyle(el).display
        is = el.tagName !== 'BR' && (display === 'inline' || display === 'contents')
        inline.set(el, is)
      }
      return is
    }
    const reader = readerRoot()
    if (reader) roots.push(reader)
    if (doc.body) roots.push(doc.body)
    let count = 0
    while (roots.length > 0 && count < limit) {
      const root = roots.shift()
      if (!root) break
      seen.add(root)
      let run: { node: Text; ok: boolean }[] = []
      let block: Element | null = null
      const close = () => {
        if (run.length > 0) out.push(...unitsOf(run, block))
        run = []
      }
      const walker = (root.ownerDocument ?? doc).createTreeWalker(root, NodeFilter.SHOW_TEXT | NodeFilter.SHOW_ELEMENT)
      for (let n = walker.nextNode(); n && count < limit; n = walker.nextNode()) {
        if (n.nodeType === 1) {
          const el = n as Element
          if (el.shadowRoot) roots.push(el.shadowRoot)
          const frame = inside(el)
          if (frame) roots.push(frame.body)
          if (!isInline(el)) close()
          continue
        }
        const node = n as Text
        const was = written.get(node)
        // A page that wrote its own text over a translation gets that text translated again.
        if (was && node.nodeValue === was.shown) {
          close()
          continue
        }
        if (was) written.delete(node)
        let at = node.parentElement
        while (at && isInline(at)) at = at.parentElement
        if (at !== block) close()
        block = at
        const ok = eligible(node)
        if (ok) count++
        run.push({ node, ok })
      }
      close()
    }
    return out
  }

  /** On screen first, then below it, then above; hidden text last. */
  function order(units: Unit[]): Unit[] {
    const rank = (unit: Unit): number => {
      const el = unit.nodes[0]?.parentElement
      const r = el?.getBoundingClientRect()
      if (!el || !r || (r.width === 0 && r.height === 0)) return 3
      let top = 0
      for (let w = el.ownerDocument.defaultView; w?.frameElement; w = w.parent as typeof w) top += w.frameElement.getBoundingClientRect().top
      if (r.bottom + top < 0) return 2
      return r.top + top > window.innerHeight ? 1 : 0
    }
    return units.map((unit) => ({ unit, at: rank(unit) })).sort((a, b) => a.at - b.at).map((e) => e.unit)
  }

  /** The strings a unit still needs. */
  function missing(unit: Unit): string[] {
    const all = [unit.whole, ...unit.parts.filter((p) => p.marked && p.known === undefined).map((p) => p.text)]
    return [...new Set(all)].filter((text) => !known.has(text))
  }

  const changed = (unit: Unit): boolean => unit.nodes.some((node, i) => !node.isConnected || node.nodeValue !== unit.was[i])

  function check(): void {
    timer = null
    if (!more || !on) return
    // Known strings need no translator: a list that repeats itself is written here.
    let unknown = false
    for (const unit of fresh(MAX_BATCH_TEXTS)) if (!settleUnit(unit) || (unit.nodes.length > 1 && unfit.has(unit.whole))) unknown = true
    watch()
    if (!unknown) return
    const m = more
    more = null
    m(true)
  }

  const later = () => {
    timer ??= setTimeout(check, SETTLE_MS)
  }

  function watch(): void {
    if (!observer) {
      observer = new MutationObserver(later)
      // A frame that loads another page changes nothing in this one.
      doc.addEventListener('load', later, true)
    }
    const reader = readerRoot()
    if (reader) seen.add(reader)
    for (const root of [doc.documentElement, ...seen]) {
      if (watched.has(root)) continue
      watched.add(root)
      observer.observe(root, { childList: true, characterData: true, subtree: true })
    }
  }

  function originals(): void {
    for (const [node, w] of written) if (node.nodeValue === w.shown) node.nodeValue = w.original
    for (const [el, all] of attributes) {
      for (const [name, a] of all) {
        if (el.getAttribute(name) !== a.shown) continue
        if (a.original === null) el.removeAttribute(name)
        else el.setAttribute(name, a.original)
      }
    }
  }

  function forget(): void {
    written.clear()
    attributes.clear()
  }

  /** Screen readers, hyphens and fonts go by it. */
  function name(): void {
    const language = target?.split('>').pop()
    if (!language) return
    setAttribute(doc.documentElement, 'lang', language)
    const column = readerRoot()?.querySelector('main')
    if (column) setAttribute(column, 'lang', language)
  }

  function stop(): void {
    on = false
    observer?.disconnect()
    observer = null
    doc.removeEventListener('load', later, true)
    watched = new WeakSet()
    seen.clear()
    if (timer) clearTimeout(timer)
    timer = null
    waiting = []
    batch = []
    const m = more
    more = null
    m?.(false)
  }

  /** Whether the document says it is in another language than `to` ("fr>en") translates from. */
  function foreign(to: string): boolean {
    const plain = (tag: string) => (tag.trim().toLowerCase().split(/[-_]/)[0] ?? '').replace(/^(no|nn)$/, 'nb')
    const own = plain(attributes.get(doc.documentElement)?.get('lang')?.original ?? doc.documentElement.lang)
    return own !== '' && own !== plain(to.split('>')[0] ?? '')
  }

  const translator: PageTranslator = {
    collectFrame(to) {
      if (foreign(to) || doc.designMode === 'on' || doc.body?.isContentEditable) return { texts: [], written: 0 }
      return translator.collect(to)
    },
    collect(to) {
      if (target !== to) {
        // Another language starts from the page's own words.
        originals()
        forget()
        known.clear()
        unfit.clear()
        target = to
      }
      on = true
      waiting = []
      batch = []
      const asked = new Set<string>()
      let chars = 0
      let units = fresh(MAX_BATCH_TEXTS * 4)
      // Known words are written at once; a sentence that can't be cut comes back as its pieces.
      const cutAnew = (unit: Unit): Unit[] => {
        if (!settleUnit(unit)) return [unit]
        if (!unfit.has(unit.whole) || unit.nodes.length === 1) return []
        return unit.nodes.filter(eligible).map((node) => single(node, unit.block)).filter((one) => !settleUnit(one))
      }
      units = units.flatMap(cutAnew)
      for (const unit of order(units)) {
        const needs = missing(unit).filter((text) => !asked.has(text))
        const size = needs.reduce((sum, text) => sum + text.length, 0)
        if (batch.length + needs.length > MAX_BATCH_TEXTS || chars + size > MAX_BATCH_CHARS) continue
        for (const text of needs) {
          asked.add(text)
          batch.push(text)
        }
        chars += size
        waiting.push(unit)
      }
      if (written.size > 0) name()
      return { texts: batch, written: written.size }
    },
    apply(out) {
      if (!on) return 0
      const before = written.size
      for (const [key, value] of Object.entries(out)) {
        const text = batch[Number(key)]
        if (text !== undefined && typeof value === 'string') known.set(text, value)
      }
      // The page may have changed or dropped the text meanwhile.
      waiting = waiting.filter((unit) => !changed(unit) && !settleUnit(unit))
      if (written.size > 0) name()
      return written.size - before
    },
    settle() {
      if (!on) return
      for (const text of batch) if (!known.has(text)) known.set(text, text)
      for (const unit of waiting) if (!changed(unit)) settleUnit(unit)
      waiting = []
    },
    more() {
      more?.(false)
      return new Promise((resolve) => {
        if (!on) return resolve(false)
        more = resolve
        watch()
        later()
      })
    },
    restore() {
      stop()
      originals()
      forget()
    },
    withOriginal(work) {
      const back = [...written]
      const marks = [...attributes].flatMap(([el, all]) => [...all].map(([attribute, a]) => ({ el, attribute, ...a })))
      originals()
      try {
        return work()
      } finally {
        for (const [node, w] of back) if (node.nodeValue === w.original) node.nodeValue = w.shown
        for (const m of marks) if (m.el.getAttribute(m.attribute) === m.original) m.el.setAttribute(m.attribute, m.shown)
      }
    }
  }
  return translator
}
