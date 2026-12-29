// @vitest-environment jsdom
// The page script of Reader and translation: junk from the page stays out of the column, leaving Reader puts the page
// back, and a translation is written, extended and undone without losing the page's own words.
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { createReading, type ReadingApi } from './api'
import { readArticle } from './article'
import { lookCss } from './reader'
import { directionOf, fit, type Part } from './runs'
import { MAX_BATCH_TEXTS, SETTLE_MS } from './translate'

const LONG = 'The harbor was quiet before the first boats came in, and the gulls had the whole pier to themselves. '.repeat(4)
let api: ReadingApi
const host = () => document.querySelector('[data-rio-reader]')
const root = () => host()?.shadowRoot as ShadowRoot
const upper = (texts: string[]) => Object.fromEntries(texts.map((t, i) => [String(i), t.toUpperCase()]))

beforeEach(() => {
  document.title = 'Harbor News'
  document.body.innerHTML = ''
  api = createReading(document, 'open')
})
afterEach(() => {
  api.reset()
  vi.useRealTimers()
})

describe('the article', () => {
  const article = (content: string, more = {}) => readArticle(document, { title: 'Harbor', content, ...more })
  const html = (content: string) => {
    const div = document.createElement('div')
    div.append(article(content)?.body ?? '')
    return div
  }

  it('keeps text, links and pictures and drops everything that could run or restyle', () => {
    const out = html(`<div class="x" style="color:red" onclick="bad()"><p id="n1">${LONG}<a href="javascript:bad()" onclick="bad()">odd</a> <a href="/next">next</a></p>
      <script>bad()</script><style>p{}</style><iframe src="https://x.test"></iframe><form><input value="secret"></form><svg><text>pic</text></svg>
      <img src="/a.png" alt="A pier" onerror="bad()"><img src="data:text/html,x"><unknown-tag>kept words</unknown-tag></div>`)
    expect(out.querySelectorAll('script, style, iframe, form, input, svg, unknown-tag, div')).toHaveLength(0)
    expect(out.innerHTML).not.toMatch(/onclick|onerror|style=|class=|javascript:|secret|bad\(\)/)
    const [odd, next] = Array.from(out.querySelectorAll('a'))
    expect(odd?.hasAttribute('href')).toBe(false)
    expect(next?.href).toBe(new URL('/next', document.baseURI).href)
    expect(Array.from(out.querySelectorAll('img')).map((i) => i.alt)).toEqual(['A pier'])
    expect(out.textContent).toContain('kept words')
    expect(out.querySelector('#n1')).not.toBeNull()
  })
  it('is null for junk and for a page with too little text', () => {
    for (const bad of [null, undefined, {}, { content: 7 }, { content: '<p>Short.</p>' }, { content: '' }]) expect(readArticle(document, bad)).toBeNull()
  })
  it('shows the title once, falls back to the page title and counts the reading time', () => {
    const a = article(`<h1>harbor </h1><p>${'word '.repeat(690)}</p>`)
    expect(a?.body.querySelector('h1')).toBeNull()
    expect(a?.minutes).toBe(3)
    expect(article(`<p>${LONG}</p>`, { title: 5 })?.title).toBe('Harbor News')
  })
  it('stops at its depth cap instead of overflowing', () => {
    expect(() => article('<blockquote>'.repeat(400) + LONG + '</blockquote>'.repeat(400))).not.toThrow()
  })
})

describe('Reader', () => {
  const show = () => api.show(() => ({ title: 'Harbor', byline: 'Ana Reis', content: `<p>${LONG}</p>` }), { font: 'sans', size: 22, width: 'wide', theme: 'dark' })

  it('draws the column over an inert page and leaves no trace when it closes', () => {
    document.body.innerHTML = '<p>page</p>'
    const before = document.documentElement.outerHTML
    expect(show()).toBe(true)
    expect(root().querySelector('.title')?.textContent).toBe('Harbor')
    expect(root().querySelector('.meta')?.textContent).toMatch(/^Ana Reis · .+ min read$/)
    expect(document.body.inert).toBe(true)
    api.hide()
    expect(host()).toBeNull()
    expect(document.body.inert).toBe(false)
    expect(document.documentElement.outerHTML).toBe(before)
  })
  it('keeps a page that was inert already inert', () => {
    document.body.inert = true
    show()
    api.hide()
    expect(document.body.inert).toBe(true)
    document.body.inert = false
  })
  it('shows nothing for a page with no article and says so', () => {
    expect(api.show(() => undefined, null)).toBe(false)
    expect(host()).toBeNull()
  })
  it('shows once when asked twice', () => {
    show()
    show()
    expect(document.querySelectorAll('[data-rio-reader]')).toHaveLength(1)
  })
  it('ignores clicks and Escape the page forged', async () => {
    show()
    const event = api.readerEvent()
    root().querySelector<HTMLElement>('[aria-label="Close Reader"]')?.click()
    window.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape' }))
    expect(host()).not.toBeNull()
    api.hide()
    expect(await event).toEqual({ kind: 'stopped' })
  })
  it('reads a junk look as the default and never lets it into the CSS', () => {
    const css = lookCss({ font: 'x;}body{display:none' as never, size: 9999, width: '1px' as never, theme: null as never })
    expect(css).toBe(lookCss(null))
    expect(css).toContain('--size: 18px')
    expect(lookCss({ theme: 'sepia' })).not.toContain('prefers-color-scheme')
  })
})

describe('translation', () => {
  it('collects each string once, skips code, fields and notranslate, and keeps the spaces around a word', () => {
    document.body.innerHTML = '<p> Bonjour <b>le monde</b></p><p>Bonjour</p><code>code</code><p translate="no">Marque</p><p class="notranslate">Nom</p><textarea>champ</textarea><p>42</p>'
    const { texts } = api.collect('en')
    expect(texts).toEqual(['Bonjour le monde', 'le monde', 'Bonjour'])
    expect(api.apply({ 0: 'Hello world', 1: 'world', 2: 'Hello', 9: 'x', 3: 5 })).toBe(3)
    expect(document.body.innerHTML).toContain('<p> Hello <b>world</b></p><p>Hello</p><code>code</code>')
    expect(api.collect('en').texts).toEqual([])
  })
  it("puts the page's own words back, and is back at once in the same language", () => {
    document.body.innerHTML = '<p>Bonjour</p>'
    api.apply(upper(api.collect('en').texts))
    expect(document.body.textContent).toBe('BONJOUR')
    api.restore()
    expect(document.body.textContent).toBe('Bonjour')
    expect(api.collect('en').texts).toEqual([])
    expect(document.body.textContent).toBe('BONJOUR')
  })
  it("starts another language from the page's own words", () => {
    document.body.innerHTML = '<p>Bonjour</p>'
    api.apply(upper(api.collect('en').texts))
    expect(api.collect('de').texts).toEqual(['Bonjour'])
  })
  it('leaves text the page changed meanwhile alone', () => {
    document.body.innerHTML = '<p>Bonjour</p>'
    api.collect('en')
    const p = document.querySelector('p') as HTMLElement
    p.textContent = 'Salut'
    expect(api.apply({ 0: 'Hello' })).toBe(0)
    expect(p.textContent).toBe('Salut')
    api.restore()
    expect(p.textContent).toBe('Salut')
  })
  it('hears of text the page adds later, and answers false when the translation stops', async () => {
    vi.useFakeTimers()
    document.body.innerHTML = '<p>Bonjour</p>'
    api.apply(upper(api.collect('en').texts))
    const more = api.more()
    const settled = vi.fn()
    void more.then(settled)
    await vi.advanceTimersByTimeAsync(SETTLE_MS * 2)
    expect(settled).not.toHaveBeenCalled()
    document.body.insertAdjacentHTML('beforeend', '<p>Encore</p><p>Bonjour</p>')
    await vi.advanceTimersByTimeAsync(SETTLE_MS * 2)
    expect(settled).toHaveBeenCalledWith(true)
    // The string it knew is written without asking.
    expect(document.body.lastElementChild?.textContent).toBe('BONJOUR')
    expect(api.collect('en').texts).toEqual(['Encore'])
    const stopped = api.more()
    api.restore()
    expect(await stopped).toBe(false)
  })
  it('caps a batch and carries on with the next', () => {
    document.body.innerHTML = Array.from({ length: MAX_BATCH_TEXTS + 5 }, (_, i) => `<p>mot${'a'.repeat(i % 7)} ${i} fin</p>`).join('')
    const first = api.collect('en').texts
    expect(first).toHaveLength(MAX_BATCH_TEXTS)
    api.apply(upper(first))
    expect(api.collect('en').texts).toHaveLength(5)
  })
  it('leaves a string the translator skipped as it is and does not ask for it again', async () => {
    vi.useFakeTimers()
    document.body.innerHTML = '<p>Bonjour</p><p>Rio</p>'
    expect(api.collect('en')).toEqual({ texts: ['Bonjour', 'Rio'], written: 0 })
    api.apply({ 0: 'Hello' })
    api.settle()
    expect(api.collect('en')).toEqual({ texts: [], written: 2 })
    expect(document.body.innerHTML).toBe('<p>Hello</p><p>Rio</p>')
    const settled = vi.fn()
    void api.more().then(settled)
    await vi.advanceTimersByTimeAsync(SETTLE_MS * 2)
    expect(settled).not.toHaveBeenCalled()
  })
  /** Answers every string from a table; one that isn't in it is a failure of the test. */
  const speak = (table: Record<string, string>) => {
    for (let round = 0; round < 5; round++) {
      const { texts } = api.collect('fr>en')
      if (texts.length === 0) return
      for (const text of texts) expect(Object.keys(table)).toContain(text)
      api.apply(Object.fromEntries(texts.map((text, i) => [String(i), table[text]])))
      api.settle()
    }
    throw new Error('the batches never end')
  }
  it('translates a sentence as a whole and finds its link again', () => {
    document.body.innerHTML = '<p>Lire <a href="/x">le rapport entier</a> <b>gratuitement</b>, puis <code>npm run</code>.</p>'
    const before = document.body.innerHTML
    speak({ 'Lire le rapport entier gratuitement, puis npm run.': 'Read the whole report for free, then npm run.', 'le rapport entier': 'The whole report', gratuitement: 'for free' })
    expect(document.body.innerHTML).toBe('<p>Read <a href="/x">the whole report</a> <b>for free</b>, then <code>npm run</code>.</p>')
    api.restore()
    expect(document.body.innerHTML).toBe(before)
  })
  it('translates the pieces one by one when the link has no place in the sentence', () => {
    document.body.innerHTML = '<p>Il parle <a href="/x">du port</a> souvent</p>'
    speak({ 'Il parle du port souvent': 'He often speaks about it', 'du port': 'of the harbor', 'Il parle': 'He speaks', souvent: 'often' })
    expect(document.body.innerHTML).toBe('<p>He speaks <a href="/x">of the harbor</a> often</p>')
  })
  it('never joins two blocks or two lines', () => {
    document.body.innerHTML = '<div>Un<p>Deux</p>Trois<br>Quatre</div><ul><li>Cinq</li><li>Six</li></ul>'
    expect(api.collect('fr>en').texts).toEqual(['Un', 'Deux', 'Trois', 'Quatre', 'Cinq', 'Six'])
  })
  it('turns the translated blocks to the direction of their language and names it, and takes both back', () => {
    document.documentElement.lang = 'fr'
    document.body.innerHTML = '<h1>Bonjour</h1><ul><li>Un</li></ul><p id="n">42</p>'
    const before = document.documentElement.outerHTML
    api.apply(upper(api.collect('fr>ar').texts))
    expect(document.documentElement.lang).toBe('ar')
    expect(document.documentElement.hasAttribute('dir')).toBe(false)
    expect(document.querySelector('h1')?.dir).toBe('rtl')
    expect(document.querySelector('ul')?.dir).toBe('rtl')
    expect(document.getElementById('n')?.dir).toBe('')
    let seen = ''
    api.show(() => {
      seen = document.documentElement.outerHTML
      return null
    }, null)
    expect(seen).toBe(before)
    expect(document.documentElement.lang).toBe('ar')
    api.restore()
    expect(document.documentElement.outerHTML).toBe(before)
    document.documentElement.removeAttribute('lang')
  })
  it('translates a frame of the same site, also what it adds later, and leaves an editor alone', async () => {
    vi.useFakeTimers()
    document.body.innerHTML = '<p>Bonjour</p><iframe id="a"></iframe><iframe id="b"></iframe>'
    const [frame, editor] = ['a', 'b'].map((id) => (document.getElementById(id) as HTMLIFrameElement).contentDocument as Document) as [Document, Document]
    frame.body.innerHTML = '<p>Un article</p>'
    editor.body.innerHTML = '<p>Un brouillon</p>'
    editor.designMode = 'on'
    const { texts } = api.collect('fr>en')
    expect(texts).toEqual(['Bonjour', 'Un article'])
    api.apply(upper(texts))
    const settled = vi.fn()
    void api.more().then(settled)
    await vi.advanceTimersByTimeAsync(SETTLE_MS * 2)
    expect(settled).not.toHaveBeenCalled()
    frame.body.insertAdjacentHTML('beforeend', '<p>Encore</p>')
    await vi.advanceTimersByTimeAsync(SETTLE_MS * 2)
    expect(settled).toHaveBeenCalledWith(true)
    api.restore()
    expect(frame.body.innerHTML).toBe('<p>Un article</p><p>Encore</p>')
  })
  it('translates a frame of another site in its own document, unless it names another language or is an editor', () => {
    for (const [lang, word] of [['', 'Bonjour'], ['fr', 'Salut'], ['fr-CA', 'Merci']] as const) {
      document.documentElement.lang = lang
      document.body.innerHTML = `<p>${word}</p>`
      expect(api.collectFrame('fr>en').texts).toEqual([word])
      api.apply({ 0: 'Hello' })
      // Rio named the shown language itself; what the page said still counts.
      expect(document.documentElement.lang).toBe('en')
      expect(api.collectFrame('fr>en')).toEqual({ texts: [], written: 1 })
      api.restore()
    }
    document.documentElement.lang = 'es'
    expect(api.collectFrame('fr>en')).toEqual({ texts: [], written: 0 })
    document.documentElement.removeAttribute('lang')
    document.designMode = 'on'
    expect(api.collectFrame('fr>en')).toEqual({ texts: [], written: 0 })
    document.designMode = 'off'
  })
  it('says that a page without words has none', () => {
    document.body.innerHTML = '<img alt="Plage"><p>2026</p>'
    expect(api.collect('en')).toEqual({ texts: [], written: 0 })
  })
  it('gives Reader the page in its own words, then translates the column', () => {
    document.body.innerHTML = `<p>${LONG.trim()}</p>`
    api.apply(upper(api.collect('en').texts))
    let seen = ''
    api.show(() => {
      seen = document.body.textContent ?? ''
      return { title: 'Titre', content: `<p>${seen}</p>` }
    }, null)
    expect(seen).toBe(LONG.trim())
    expect(document.body.textContent).toBe(LONG.trim().toUpperCase())
    // Known already but for the title.
    expect(api.collect('en').texts).toEqual(['Titre'])
    expect(root().querySelector('p:not(.meta)')?.textContent).toBe(LONG.trim().toUpperCase())
    api.restore()
    expect(root().querySelector('p:not(.meta)')?.textContent).toBe(LONG.trim())
  })
})

describe('fit', () => {
  const parts = (...all: [string, string?][]): Part[] => all.map(([text, known]) => ({ text, marked: known !== undefined, ...(known === undefined ? {} : { known }) }))
  it('keeps every word of the translation, whatever stands around the link', () => {
    expect(fit(parts(['Le '], ['port', 'harbor'], [' de Rio']), 'Rio harbor')).toEqual(['Rio ', 'harbor', ''])
    expect(fit(parts(['port', 'harbor'], ['vieux', 'old']), 'harbor, old!')).toEqual(['harbor, ', 'old!'])
    expect(fit(parts(['港', 'みなと'], ['です']), 'それはみなとです')).toBeNull()
    expect(fit(parts(['le '], ['港', 'みなと'], ['です']), 'それはみなとです')).toEqual(['それは', 'みなと', 'です'])
  })
  it('gives up on a part that is missing, stands there twice, is half a word, or comes in another order', () => {
    expect(fit(parts(['a '], ['b', 'sea']), 'a lake')).toBeNull()
    expect(fit(parts(['a '], ['b', 'sea']), 'sea to sea')).toBeNull()
    expect(fit(parts(['a '], ['b', 'sea']), 'a season')).toBeNull()
    expect(fit(parts(['b', 'sea'], [' and '], ['c', 'sky']), 'sky and sea')).toBeNull()
  })
  it('knows the languages that read from the right', () => {
    expect(['ar', 'he', 'fa-IR', 'ur', 'en', 'ja', ''].map(directionOf)).toEqual(['rtl', 'rtl', 'rtl', 'rtl', 'ltr', 'ltr', 'ltr'])
  })
})
