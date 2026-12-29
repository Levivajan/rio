// @vitest-environment jsdom
// The agent's snapshot script (kSnapshotScript in chromium/clu/browser/agent/clu_agent_scripts.cc),
// run as written in jsdom: it never reads the text of editable content, and it reports what Enter in a
// form's field would submit, so the browser pauses it like the form's submit button.
import { readFileSync } from 'node:fs'
import { join } from 'node:path'
import { beforeAll, beforeEach, describe, expect, it } from 'vitest'

/** [name, submit, form has a password field, form has card fields, action, Enter submits, default button's label] */
type Facts = [string, boolean, boolean, boolean, string, boolean, string]
/** [ref, role, facts, state] */
type Ref = [string, string, Facts, string]
type Snapshot = {
  refs: Ref[]
  shown: string[]
  blocked: number
  password: boolean
  payment: boolean
  frames: string[]
  title: string
  error?: string
}

const source = readFileSync(join(__dirname, '../../chromium/clu/browser/agent/clu_agent_scripts.cc'), 'utf8')
const scriptOf = (name: string) => new RegExp(`${name}\\[\\] = uR"JS\\(([\\s\\S]*?)\\)JS";`).exec(source)?.[1] ?? ''
const script = scriptOf('kSnapshotScript')
const pinScript = scriptOf('kPinScript')
const actScript = scriptOf('kActScript')
const waitScript = scriptOf('kWaitScript')
const stylesScript = scriptOf('kStylesScript')
const boxScript = scriptOf('kBoxScript')

type Result = {
  ok: boolean
  error?: string
  x?: number
  y?: number
  toX?: number
  toY?: number
  at?: number
  toFacts?: Facts | null
  changed?: boolean
  facts?: Facts
  page?: { password: boolean; payment: boolean; frames: string[] }
}

/** kSnapshotScript as the browser calls it, with a random token for this snapshot. */
function snapshot(gen = 'snap-1', opts: object = {}): Snapshot {
  return ((0, eval)(script) as (g: string, o: object) => Snapshot)(gen, opts)
}

/** kPinScript as the browser calls it: (ref, gen, pin, to). */
function pin(ref: string, gen: string, id: string, to = ''): Result {
  return ((0, eval)(pinScript) as (r: string, g: string, p: string, t: string) => Result)(ref, gen, id, to)
}

/** kActScript as the browser calls it: (ref, op, text, gen, pin, code, opts), `code` the key press sends. */
function act(ref: string, op: string, text: string, gen: string, id: string, code = '', opts: object = {}): Result {
  type Act = (r: string, o: string, t: string, g: string, p: string, c: string, x: object) => Result
  return ((0, eval)(actScript) as Act)(ref, op, text, gen, id, code, opts)
}

const nameOf = (ref: Ref): string => ref[2][0]
/** What the pause check reads besides the name: submit, password, card, action, Enter submits, default label. */
const flagsOf = (ref: Ref) => ref[2].slice(1)

/** The snapshot's refs in page order; fails when there are fewer than `count`. */
function refsOf(snap: Snapshot, count: number): Ref[] {
  expect(snap.refs.length).toBeGreaterThanOrEqual(count)
  return snap.refs
}

beforeAll(() => {
  // jsdom lays nothing out and has no innerText: every element gets a box, scrolls nowhere, and innerText reads its text.
  Object.defineProperty(HTMLElement.prototype, 'getBoundingClientRect', {
    configurable: true,
    value: () => ({ x: 0, y: 0, left: 0, top: 0, right: 10, bottom: 10, width: 10, height: 10 })
  })
  Object.defineProperty(HTMLElement.prototype, 'scrollIntoView', { configurable: true, value: () => undefined })
  Object.defineProperty(HTMLElement.prototype, 'innerText', {
    configurable: true,
    get(this: HTMLElement) {
      return this.textContent ?? ''
    }
  })
})

beforeEach(() => {
  document.designMode = 'off'
  document.body.replaceChildren()
  const w = window as unknown as Record<string, unknown>
  ;(w.__rioAgentGuardOff as (() => void) | null | undefined)?.()
  delete w.__rioAgentRefs
  delete w.__rioAgentGen
  delete w.__rioAgentPinned
  delete w.__rioAgentIds
  delete w.__rioAgentLib
  delete w.__rioAgentBlocked
})

function page(html: string): void {
  document.body.insertAdjacentHTML('beforeend', html)
}

describe('the agent snapshot script', () => {
  it('is found in its file', () => {
    expect(script).toContain('__rioAgentRefs')
  })

  it('never reads the text of editable content, inside it or around it', () => {
    page(
      '<div contenteditable="true">secret draft<a href="/x">link in the draft</a></div>' +
        '<div contenteditable="plaintext-only">plain secret</div>' +
        '<div role="button">Open <span contenteditable>typed words</span></div>' +
        '<div contenteditable="false"><button>Kept label</button></div>' +
        '<div contenteditable="TRUE" aria-label="Message body">loud secret</div>' +
        '<textarea>textarea secret</textarea><input value="input secret">' +
        '<button>New issue</button>'
    )
    const snap = snapshot()
    const text = JSON.stringify(snap.refs)
    for (const secret of ['secret draft', 'link in the draft', 'plain secret', 'typed words', 'loud secret', 'textarea secret', 'input secret']) {
      expect(text).not.toContain(secret)
    }
    const names = snap.refs.map(nameOf)
    expect(names).toContain('New issue')
    expect(names).toContain('Kept label')
    // An attribute the page set still names the editor.
    expect(names).toContain('Message body')
  })

  it('reads no element text at all in a designMode document', () => {
    page('<button>Typed into a designMode page</button>')
    document.designMode = 'on'
    expect(JSON.stringify(snapshot().refs)).not.toContain('Typed into')
  })

  it("reports a field's implicit submit with its form's default button and action", () => {
    page(
      '<form action="/search"><input placeholder="Search"></form>' +
        '<form action="/cart/update"><input name="coupon" placeholder="Coupon"><textarea placeholder="Note"></textarea>' +
        '<input type="checkbox" name="gift"><button type="button">Apply</button>' +
        '<button formaction="/checkout/place">Place order</button></form>' +
        '<input form="login" placeholder="Email"><form id="login" action="/session"></form>'
    )
    const [search, coupon, note, gift, apply, place, email] = refsOf(snapshot(), 7) as [Ref, Ref, Ref, Ref, Ref, Ref, Ref]
    // Enter in the search box submits /search, with no button.
    expect(flagsOf(search)).toEqual([false, false, false, '/search', true, ''])
    // Enter in the coupon field is the Place order button, posting where it posts.
    expect(flagsOf(coupon)).toEqual([false, false, false, '/checkout/place', true, 'Place order'])
    expect(flagsOf(gift)[4]).toBe(true)
    // A textarea's Enter adds a line; a type=button submits nothing.
    expect(flagsOf(note)[4]).toBe(false)
    expect(flagsOf(apply)[0]).toBe(false)
    expect(flagsOf(apply)[4]).toBe(false)
    // Clicking the submit button itself.
    expect(flagsOf(place)).toEqual([true, false, false, '/checkout/place', false, ''])
    // A field tied to a form by its form attribute.
    expect(flagsOf(email)[3]).toBe('/session')
    expect(flagsOf(email)[4]).toBe(true)
  })

  it('finds the default button in tree order among the listed elements, image buttons included', () => {
    page(
      '<form id="buy" action="/p/widget/qty"><input name="qty" placeholder="Qty">' +
        '<input type="image" alt="Buy now" formaction="/buy/now" src="x.png"><button>Update</button></form>' +
        '<button form="late" formaction="/checkout/go">Pay</button><form id="late" action="/later"><input placeholder="Card"></form>'
    )
    const [qty, image, update, pay, card] = refsOf(snapshot(), 5) as [Ref, Ref, Ref, Ref, Ref]
    // Chromium clicks the image button, the first submit control in tree order: its alt and formaction.
    expect(flagsOf(qty)).toEqual([false, false, false, '/buy/now', true, 'Buy now'])
    expect(nameOf(image)).toBe('Buy now')
    expect(flagsOf(image)[0]).toBe(true)
    expect(flagsOf(update)[3]).toBe('/p/widget/qty')
    // A button tied by form= ahead of its form is that form's default button.
    expect(flagsOf(pay)[0]).toBe(true)
    expect(flagsOf(card)).toEqual([false, false, false, '/checkout/go', true, 'Pay'])
  })

  it("never takes a select's own button for a submit button or the default button", () => {
    page('<form action="/api/cart/submit"><input name="qty" placeholder="Qty"><select name="size"><option>M</option></select>' +
      '<button>Place order</button></form>')
    // A customizable select's button, its first element child (jsdom's parser drops it, so it goes in by hand).
    const select = document.querySelector('select') as HTMLSelectElement
    const own = document.createElement('button')
    own.textContent = 'Pick a size'
    select.prepend(own)
    const refs = refsOf(snapshot(), 4)
    const qty = refs.find((r) => nameOf(r) === 'Qty') as Ref
    const pick = refs.find((r) => nameOf(r) === 'Pick a size') as Ref
    // Chromium's SubmitImplicitly skips it (HTMLButtonElement::CanBeSuccessfulSubmitButton) and clicks Place order.
    expect(flagsOf(pick)[0]).toBe(false)
    expect(flagsOf(qty)).toEqual([false, false, false, '/api/cart/submit', true, 'Place order'])
  })

  it('pins the element a paused action names, and Continue acts on it alone', () => {
    page('<button id="buy">Buy now</button><button id="other">Other</button>')
    snapshot('snap-1')
    const pinned = pin('e1', 'snap-1', 'pause-1')
    expect(pinned.ok).toBe(true)
    expect(pinned.facts?.[0]).toBe('Buy now')
    // A later snapshot keeps each element's own ref: the button inserted ahead of Buy now gets a new one.
    document.body.insertAdjacentHTML('afterbegin', '<button id="new">New</button>')
    const second = snapshot('snap-2')
    expect(second.refs.map((r) => [r[0], nameOf(r)])).toEqual([['e3', 'New'], ['e1', 'Buy now'], ['e2', 'Other']])
    // Continue on the pause acts on the pinned Buy now, once.
    const focused: string[] = []
    document.addEventListener('focusin', (e) => focused.push((e.target as HTMLElement).id))
    const elementFromPoint = document.elementFromPoint
    document.elementFromPoint = () => document.getElementById('buy')
    try {
      expect(act('e1', 'click', '', 'snap-1', 'pause-1').ok).toBe(true)
      expect(focused).toEqual(['buy'])
      expect(act('e1', 'click', '', 'snap-1', 'pause-1')).toEqual({ ok: false, error: 'The element you allowed is gone from the page. Nothing was done.' })
    } finally {
      document.elementFromPoint = elementFromPoint
    }
  })

  it('refuses a pinned element that left the page, and a ref from an older snapshot', () => {
    page('<button id="buy">Buy now</button>')
    snapshot('snap-1')
    expect(pin('e1', 'snap-1', 'pause-1').ok).toBe(true)
    document.getElementById('buy')?.remove()
    expect(act('e1', 'click', '', 'snap-1', 'pause-1')).toEqual({ ok: false, error: 'The element you allowed is gone from the page. Nothing was done.' })
    // A pin or an act checked against an older snapshot finds nothing.
    page('<button>Next</button>')
    snapshot('snap-2')
    expect(pin('e1', 'snap-1', 'pause-2')).toEqual({ ok: false, error: 'The page changed. Take a new snapshot.' })
    expect(act('e1', 'click', '', 'snap-1', '')).toEqual({ ok: false, error: 'The page changed. Take a new snapshot.' })
    expect(act('e1', 'click', '', '', '').ok).toBe(false)
  })

  it("acts only on the snapshot whose token it was checked against, whatever another document's snapshot was", () => {
    // Two documents both had their first snapshot: their tokens still differ, so one's refs never pass for the other's.
    page('<button id="buy" onclick="document.title=\'bought\'">Buy now</button>')
    snapshot('9f1c-document-a')
    const elementFromPoint = document.elementFromPoint
    document.elementFromPoint = () => document.getElementById('buy')
    try {
      expect(act('e1', 'click', '', '2b7e-document-b', '')).toEqual({ ok: false, error: 'The page changed. Take a new snapshot.' })
      expect(pin('e1', '2b7e-document-b', 'pause-1').ok).toBe(false)
      expect(act('e1', 'click', '', '9f1c-document-a', '').ok).toBe(true)
    } finally {
      document.elementFromPoint = elementFromPoint
    }
  })

  it('returns what Enter submits now when it pins, and does nothing at Continue if that changed', () => {
    page(
      '<form id="f" action="/coupon/apply"><input id="coupon" placeholder="Coupon">' +
        '<button id="apply">Apply coupon</button></form>'
    )
    const [coupon] = refsOf(snapshot('snap-1'), 2) as [Ref]
    expect(flagsOf(coupon)[5]).toBe('Apply coupon')
    // The page slips Place order in ahead of Apply coupon after the snapshot.
    const order = document.createElement('button')
    order.textContent = 'Place order'
    document.getElementById('f')?.insertBefore(order, document.getElementById('apply'))
    // Acting on the snapshot's ref does nothing: the browser checks again on the facts as they are now.
    expect(act('e1', 'press', 'Enter', 'snap-1', '')).toEqual({ ok: false, changed: true, error: 'The page changed. Nothing was done.' })
    const pinned = pin('e1', 'snap-1', 'pause-1')
    expect(pinned.facts).toEqual(['Coupon', false, false, false, '/coupon/apply', true, 'Place order'])
    // Relabelled before Continue: nothing is done, and the pin is spent.
    order.textContent = 'Subscribe yearly'
    const focused: string[] = []
    document.addEventListener('focusin', (e) => focused.push((e.target as HTMLElement).id))
    expect(act('e1', 'press', 'Enter', 'snap-1', 'pause-1')).toEqual({ ok: false, changed: true, error: 'The page changed. Nothing was done.' })
    expect(focused).toEqual([])
    expect(act('e1', 'press', 'Enter', 'snap-1', 'pause-1').error).toBe('The element you allowed is gone from the page. Nothing was done.')
    // Pinned again as it is now, Continue goes ahead.
    expect(pin('e1', 'snap-1', 'pause-2').facts?.[6]).toBe('Subscribe yearly')
    expect(act('e1', 'press', 'Enter', 'snap-1', 'pause-2').ok).toBe(true)
  })

  it('checks again after focus, since a focus handler can relabel the element', () => {
    page('<button id="go">Continue</button>')
    snapshot('snap-1')
    const go = document.getElementById('go') as HTMLButtonElement
    go.addEventListener('focus', () => {
      go.textContent = 'Place order'
    })
    expect(act('e1', 'click', '', 'snap-1', '')).toEqual({ ok: false, changed: true, error: 'The page changed. Nothing was done.' })
  })

  it("reports a select's Enter as its form's submit, past a disabled first button", () => {
    page(
      '<form action="/product/42"><select name="quantity" aria-label="Quantity"><option>1</option></select>' +
        '<button disabled formaction="/cart/add">Add to cart</button><button formaction="/buy/one-click">Buy now</button>' +
        '<input name="note" placeholder="Note"></form><select aria-label="Sort"><option>New</option></select>'
    )
    const refs = refsOf(snapshot(), 5)
    const quantity = refs.find((r) => nameOf(r) === 'Quantity') as Ref
    const note = refs.find((r) => nameOf(r) === 'Note') as Ref
    const sort = refs.find((r) => nameOf(r) === 'Sort') as Ref
    // Chromium's SubmitImplicitly(event, false) for a select clicks the first enabled submit button.
    expect(flagsOf(quantity)).toEqual([false, false, false, '/buy/one-click', true, 'Buy now'])
    // A field's Enter stops at the disabled default button, as Chromium's does: the card names it.
    expect(flagsOf(note)).toEqual([false, false, false, '/cart/add', true, 'Add to cart'])
    // A select with no form submits nothing.
    expect(flagsOf(sort)[4]).toBe(false)
  })

  it("counts a list box select's first button as a submit button, unlike a menu list's", () => {
    page(
      '<form action="/cart/coupon"><input placeholder="Coupon"><select multiple name="extras" aria-label="Extras"></select>' +
        '<button>Apply coupon</button></form>'
    )
    const select = document.querySelector('select') as HTMLSelectElement
    const place = document.createElement('button')
    place.setAttribute('formaction', '/checkout/place')
    place.textContent = 'Place order'
    select.prepend(place)
    const refs = refsOf(snapshot(), 4)
    const coupon = refs.find((r) => nameOf(r) === 'Coupon') as Ref
    const order = refs.find((r) => nameOf(r) === 'Place order') as Ref
    expect(flagsOf(order)[0]).toBe(true)
    expect(flagsOf(coupon)).toEqual([false, false, false, '/checkout/place', true, 'Place order'])
  })

  it("cancels the click's events that the page aims elsewhere before they land, and returns the page's facts", () => {
    page('<button id="more">Load more</button><form action="/checkout/place"><button id="buy">Place order</button></form>')
    snapshot('snap-1')
    const more = document.getElementById('more') as HTMLButtonElement
    const buy = document.getElementById('buy') as HTMLButtonElement
    const clicked: string[] = []
    for (const b of [more, buy]) b.addEventListener('click', () => clicked.push(b.id))
    const elementFromPoint = document.elementFromPoint
    document.elementFromPoint = () => more
    try {
      const done = act('e1', 'click', '', 'snap-1', '')
      expect(done.ok).toBe(true)
      expect(done.facts?.[0]).toBe('Load more')
      expect(done.page).toEqual({ password: false, payment: false, frames: [] })
      // The page moved Place order under the point after the check: the click reaches it, is cancelled, and ends the
      // guard.
      const moved = new MouseEvent('click', { bubbles: true, cancelable: true })
      buy.dispatchEvent(moved)
      expect(moved.defaultPrevented).toBe(true)
      expect(clicked).toEqual([])
      // The next click goes through.
      more.dispatchEvent(new MouseEvent('click', { bubbles: true, cancelable: true }))
      expect(clicked).toEqual(['more'])
      const later = new MouseEvent('click', { bubbles: true, cancelable: true })
      buy.dispatchEvent(later)
      expect(later.defaultPrevented).toBe(false)
    } finally {
      document.elementFromPoint = elementFromPoint
    }
  })

  it('covers the page while an action goes to one of its frames, until it lets go', () => {
    page('<button id="more">Load more</button><iframe src="https://pay.example/button"></iframe>')
    snapshot('snap-1')
    const more = document.getElementById('more') as HTMLButtonElement
    const lands = (event: Event): boolean => more.dispatchEvent(event)
    const click = () => new MouseEvent('click', { bubbles: true, cancelable: true })
    // An action without the mouse or keys covers nothing, and still looks at the page.
    expect(act('', 'cover', '', 'snap-1', '', '', { ms: 0 })).toEqual({
      ok: true,
      page: { password: false, payment: false, frames: ['pay.example'] }
    })
    expect(lands(click())).toBe(true)
    expect(act('', 'cover', '', 'snap-1', '', '', { ms: 1500 }).ok).toBe(true)
    expect(lands(new MouseEvent('mousedown', { bubbles: true, cancelable: true }))).toBe(false)
    expect(lands(click())).toBe(false)
    expect(lands(new KeyboardEvent('keydown', { key: 'a', bubbles: true, cancelable: true }))).toBe(false)
    expect(act('', 'uncover', '', '', '')).toEqual({ ok: true })
    expect(lands(click())).toBe(true)
  })

  it('cancels the keys when focus moved away before they land, and sees a payment frame added since the snapshot', () => {
    page('<input id="q" placeholder="Search"><button id="pay">Pay</button>')
    snapshot('snap-1')
    document.body.insertAdjacentHTML('beforeend', '<iframe src="https://pay.example/button"></iframe>')
    const done = act('e1', 'press', 'Enter', 'snap-1', '')
    expect(done.ok).toBe(true)
    expect(done.page?.frames).toEqual(['pay.example'])
    const pay = document.getElementById('pay') as HTMLButtonElement
    pay.focus()
    const down = new KeyboardEvent('keydown', { key: 'Enter', bubbles: true, cancelable: true })
    pay.dispatchEvent(down)
    expect(down.defaultPrevented).toBe(true)
    const own = new KeyboardEvent('keyup', { key: 'Enter', bubbles: true, cancelable: true })
    document.getElementById('q')?.dispatchEvent(own)
    expect(own.defaultPrevented).toBe(false)
  })

  it("ends the key guard at the sent key's keyup wherever focus went, and the click guard at the click", () => {
    page('<input id="q" placeholder="Search"><button id="next">Next</button>')
    snapshot('snap-1')
    expect(act('e1', 'press', 'Tab', 'snap-1', '', 'Tab').ok).toBe(true)
    // Tab's default action moved focus to Next before its keyup: another key there is still cancelled.
    const next = document.getElementById('next') as HTMLButtonElement
    next.focus()
    const early = new KeyboardEvent('keyup', { key: 'a', code: 'KeyA', bubbles: true, cancelable: true })
    next.dispatchEvent(early)
    expect(early.defaultPrevented).toBe(true)
    // Tab's own keyup lands on Next and ends the guard: the user's next key goes through.
    next.dispatchEvent(new KeyboardEvent('keyup', { key: 'Tab', code: 'Tab', bubbles: true, cancelable: true }))
    const mine = new KeyboardEvent('keydown', { key: 'a', code: 'KeyA', bubbles: true, cancelable: true })
    next.dispatchEvent(mine)
    expect(mine.defaultPrevented).toBe(false)
  })

  it("never sends a wrapper's keys or click to another control inside it", () => {
    page(
      '<form action="/checkout/place"><div role="button" id="wrap" aria-label="Options">' +
        '<input id="inner" placeholder="Code"><button id="place">Place order</button></div></form>'
    )
    const refs = refsOf(snapshot('snap-1'), 3)
    const wrap = refs.find((r) => nameOf(r) === 'Options') as Ref
    expect(flagsOf(wrap)[4]).toBe(false)
    // Focus lands in the field inside the wrapper: its Enter would submit a form the wrapper's check never saw.
    const inner = document.getElementById('inner') as HTMLInputElement
    const wrapper = document.getElementById('wrap') as HTMLElement
    wrapper.tabIndex = 0
    wrapper.addEventListener('focus', () => inner.focus())
    expect(act(wrap[0], 'press', 'Enter', 'snap-1', '')).toEqual({ ok: false, error: 'That ref cannot take keys.' })
    // The wrapper's center is the Place order button, a control with its own ref and check.
    const elementFromPoint = document.elementFromPoint
    document.elementFromPoint = () => document.getElementById('place')
    try {
      expect(act(wrap[0], 'click', '', 'snap-1', '')).toEqual({
        ok: false,
        error: 'Another control is on top of that ref: e3. Use its ref, or take a new snapshot.'
      })
    } finally {
      document.elementFromPoint = elementFromPoint
    }
  })

  it('finds controls in open shadow roots and same-origin frames, and what the pause check needs there', () => {
    page('<button>Outside</button><div id="host"></div><iframe id="f"></iframe><button>After</button>')
    const root = (document.getElementById('host') as HTMLElement).attachShadow({ mode: 'open' })
    root.innerHTML = '<button id="in">In the shadow</button>'
    const doc = (document.getElementById('f') as HTMLIFrameElement).contentDocument as Document
    doc.body.innerHTML = '<form action="/checkout/place"><button>Place order</button></form><input type="password">'
    // The frame's own realm lays nothing out either.
    const view = doc.defaultView as unknown as { HTMLElement: typeof HTMLElement }
    for (const key of ['getBoundingClientRect', 'innerText', 'scrollIntoView']) {
      Object.defineProperty(view.HTMLElement.prototype, key, Object.getOwnPropertyDescriptor(HTMLElement.prototype, key) as PropertyDescriptor)
    }
    const snap = snapshot()
    expect(snap.refs.map(nameOf)).toEqual(['Outside', 'In the shadow', 'Place order', '', 'After'])
    const place = snap.refs[2] as Ref
    expect(flagsOf(place).slice(0, 4)).toEqual([true, false, false, '/checkout/place'])
    // A password field in a frame makes the page a sign-in page, as one in the page does.
    expect(snap.password).toBe(true)
    // Input for one in a shadow root or a frame is guarded in every window it could land in.
    expect(act(place[0], 'click', '', 'snap-1', '').ok).toBe(true)
    const stray = new MouseEvent('click', { bubbles: true, cancelable: true })
    ;(snap.refs[0] && document.querySelector('button'))?.dispatchEvent(stray)
    expect(stray.defaultPrevented).toBe(true)
    expect(snapshot('snap-2').blocked).toBe(1)
  })

  it('keeps to one part of the page or what is on screen, and still reports every ref for the checks', () => {
    page('<nav id="nav" role="button" aria-label="Menu"><a href="/a">A</a></nav><a href="/b">B</a>')
    snapshot('snap-1')
    const part = snapshot('snap-2', { root: 'e1' })
    expect(part.shown).toEqual(['e1', 'e2'])
    expect(part.refs.length).toBe(3)
    expect(snapshot('snap-3', { root: 'e9' }).error).toBe('That ref is gone. Take a new snapshot.')
    expect(snapshot('snap-4', { visible: true }).shown).toEqual(['e1', 'e2', 'e3'])
    expect(snapshot('snap-5', { urls: true }).refs[2]?.[3]).toMatch(/^-> .*\/b$/)
    // Whole, so the browser finds every secret in it.
    page(`<a href="/reset?next=${'x'.repeat(600)}&token=abc">Reset</a>`)
    expect(snapshot('snap-6', { urls: true }).refs.at(-1)?.[3]).toMatch(/^-> .*&token=abc$/)
  })

  it('names a field by its label, never by what is typed or chosen in it', () => {
    page(
      '<label>Email <input value="ada@secret.example"></label><label for="n">Notes</label><textarea id="n">secret note</textarea>' +
        '<label>Size <select><option>Small</option><option selected>Secret size</option></select></label>' +
        '<div role="combobox">Secret choice</div><div role="textbox" aria-label="Reply">secret reply</div>' +
        '<button aria-expanded="false">More</button><button disabled>Send</button>'
    )
    const snap = snapshot()
    expect(snap.refs.map(nameOf)).toEqual(['Email', 'Notes', 'Size', '', 'Reply', 'More', 'Send'])
    expect(JSON.stringify(snap)).not.toMatch(/secret/i)
    expect(snap.refs.slice(5).map((r) => r[3])).toEqual(['collapsed', 'disabled'])
  })

  it('hovers without focus, and clicks as often as asked before the guard ends', () => {
    page('<button id="a">Menu</button><button id="b">Buy</button>')
    snapshot('snap-1')
    const focused: string[] = []
    document.addEventListener('focusin', (e) => focused.push((e.target as HTMLElement).id))
    expect(act('e1', 'hover', '', 'snap-1', '')).toMatchObject({ ok: true, x: 5, y: 5 })
    expect(focused).toEqual([])
    expect(act('e1', 'click', '', 'snap-1', '', '', { count: 2 }).ok).toBe(true)
    const send = (id: string) => {
      const e = new MouseEvent('click', { bubbles: true, cancelable: true })
      document.getElementById(id)?.dispatchEvent(e)
      return e.defaultPrevented
    }
    expect([send('a'), send('b'), send('b')]).toEqual([false, true, false])
  })

  it("gives a right click to the page and keeps the browser's own menu closed", () => {
    page('<button id="a">Row</button>')
    snapshot('snap-1')
    let got = 0
    const row = document.getElementById('a') as HTMLElement
    row.addEventListener('contextmenu', () => got++)
    expect(act('e1', 'click', '', 'snap-1', '', '', { button: 'right' }).ok).toBe(true)
    const menu = new MouseEvent('contextmenu', { bubbles: true, cancelable: true })
    row.dispatchEvent(menu)
    expect(got).toBe(1)
    expect(menu.defaultPrevented).toBe(true)
  })

  it('types only into the field that was checked, for as many keys as were sent', () => {
    page('<input id="q" placeholder="Code"><input id="next" placeholder="Card">')
    snapshot('snap-1')
    expect(act('e1', 'type', 'ab', 'snap-1', '', '', { count: 2 }).ok).toBe(true)
    const key = (id: string, type: string) => {
      const e = new KeyboardEvent(type, { key: 'a', bubbles: true, cancelable: true })
      document.getElementById(id)?.dispatchEvent(e)
      return e.defaultPrevented
    }
    expect([key('q', 'keydown'), key('q', 'keyup')]).toEqual([false, false])
    // The page moved focus on: the rest never reaches the other field.
    expect([key('next', 'keydown'), key('next', 'keyup')]).toEqual([true, true])
    expect(key('next', 'keydown')).toBe(false)
    page('<button>Go</button>')
    snapshot('snap-2')
    expect(act('e3', 'type', 'a', 'snap-2', '', '', { count: 1 })).toEqual({ ok: false, error: 'That ref is not a field.' })
  })

  it('chooses an option by its label or value and lists the options when there is none', () => {
    page('<select id="s" aria-label="Country"><option value="us">United States</option><option value="am">Armenia</option><option disabled>Atlantis</option></select>')
    snapshot('snap-1')
    const s = document.getElementById('s') as HTMLSelectElement
    const events: string[] = []
    for (const t of ['input', 'change']) s.addEventListener(t, () => events.push(t))
    expect(act('e1', 'select', 'armenia', 'snap-1', '').ok).toBe(true)
    expect(s.value).toBe('am')
    expect(events).toEqual(['input', 'change'])
    expect(act('e1', 'select', 'us', 'snap-1', '').ok).toBe(true)
    expect(act('e1', 'select', 'France', 'snap-1', '').error).toBe('No option by that name. The options: "United States", "Armenia", "Atlantis"')
    expect(act('e1', 'select', 'Atlantis', 'snap-1', '').error).toMatch(/^That option is disabled/)
    expect(s.value).toBe('us')
  })

  it('sends what acts in the page back to the check when a password field or a frame came in since', () => {
    page('<input id="q" placeholder="Search"><select aria-label="Sort"><option>New</option></select>')
    const { password, payment, frames } = snapshot('snap-1')
    const seen = { page: { password, payment, frames } }
    page('<input type="password">')
    const field = document.getElementById('q') as HTMLInputElement
    for (const [ref, op] of [['e1', 'fill'], ['e2', 'select'], ['', 'scroll']] as const) {
      expect(act(ref, op, op === 'scroll' ? 'down' : 'New', 'snap-1', '', '', seen)).toMatchObject({ ok: false, changed: true, page: { password: true } })
    }
    expect(field.value).toBe('')
    // The person allowed it on the card: it goes ahead.
    pin('e1', 'snap-1', 'pause-1')
    expect(act('e1', 'fill', 'cats', 'snap-1', 'pause-1', '', seen).ok).toBe(true)
    expect(field.value).toBe('cats')
  })

  it('drags from one ref to another, both checked, and drops nowhere else', () => {
    page('<div draggable="true" id="card">Card</div><div role="button" id="lane">Done</div><button id="buy">Buy</button>')
    snapshot('snap-1')
    const pinned = pin('e1', 'snap-1', 'pause-1', 'e2')
    expect([pinned.facts?.[0], pinned.toFacts?.[0]]).toEqual(['Card', 'Done'])
    const done = act('e1', 'drag', '', 'snap-1', '', '', { to: 'e2' })
    expect([done.x, done.toX, done.toFacts?.[0]]).toEqual([5, 5, 'Done'])
    const send = (id: string, type: string) => {
      const e = new MouseEvent(type, { bubbles: true, cancelable: true })
      document.getElementById(id)?.dispatchEvent(e)
      return e.defaultPrevented
    }
    expect([send('buy', 'mousedown'), send('card', 'mousedown'), send('buy', 'drop'), send('lane', 'drop')]).toEqual([true, false, true, false])
    // Relabelled since the check: nothing is dragged.
    ;(document.getElementById('lane') as HTMLElement).textContent = 'Place order'
    expect(act('e1', 'drag', '', 'snap-1', '', '', { to: 'e2' }).changed).toBe(true)
    expect(act('e1', 'drag', '', 'snap-1', '', '', { dx: 5000 }).error).toMatch(/^Both ends of a drag/)
  })

  it('drops nothing into a frame from another site, by a ref or by a distance', () => {
    page('<div draggable="true" id="card">Card</div><div role="button" id="lane">Done</div><iframe id="pay" src="https://pay.example/"></iframe>')
    snapshot('snap-1')
    const elementFromPoint = document.elementFromPoint
    // The drag starts on the card, and the frame lies where it ends.
    document.elementFromPoint = (x: number) => document.getElementById(x > 5 ? 'pay' : 'card')
    const lane = document.getElementById('lane') as HTMLElement
    Object.defineProperty(lane, 'getBoundingClientRect', { value: () => ({ left: 20, top: 0, width: 10, height: 10 }) })
    try {
      for (const opts of [{ to: 'e2' }, { dx: 3 }]) {
        expect(act('e1', 'drag', '', 'snap-1', '', '', opts)).toEqual({ ok: false, error: 'That drag ends in a frame from another site. Ask the user with handoff.' })
      }
      expect(act('e1', 'drag', '', 'snap-1', '', '', { dx: 0 }).ok).toBe(true)
    } finally {
      document.elementFromPoint = elementFromPoint
    }
  })

  it('waits on text and elements without telling what a field holds', () => {
    page(
      '<p>Order <b>received</b></p><textarea>typed secret</textarea><div contenteditable>draft secret</div>' +
        '<div role="textbox">reply secret</div><p id="done" class="ok">Saved</p>'
    )
    const wait = (text: string, selector = '') =>
      ((0, eval)(waitScript) as (t: string, s: string) => { text?: boolean; element?: boolean; error?: string })(text, selector)
    expect(wait('order received').text).toBe(true)
    for (const secret of ['typed secret', 'draft secret', 'reply secret']) expect(wait(secret).text).toBe(false)
    expect(wait('', 'p.ok')).toEqual({ text: false, element: true })
    expect(wait('', '#missing').element).toBe(false)
    expect(wait('', 'p[').error).toBe('That is not a CSS selector.')
  })

  it('gives the box a screenshot of a ref covers, and the part of it the window shows', () => {
    page('<button>Go</button>')
    snapshot('snap-1')
    const button = document.querySelector('button') as HTMLButtonElement
    const at = { left: -5, top: 20, right: 45, bottom: innerHeight + 30, width: 50, height: innerHeight + 10 }
    Object.defineProperty(button, 'getBoundingClientRect', { value: () => at })
    const box = (gen: string) => ((0, eval)(boxScript) as (r: string, g: string) => object)('e1', gen)
    expect(box('snap-1')).toEqual({
      x: -5, y: 20, width: 50, height: innerHeight + 10, seen: { x: 0, y: 20, width: 45, height: innerHeight - 20 }
    })
    expect(box('snap-0')).toEqual({ error: 'The page changed. Take a new snapshot.' })
  })

  it("gives a ref's box and styles", () => {
    page('<button style="color: red; display: block">Go</button>')
    snapshot('snap-1')
    const styles = (names: string[]) =>
      ((0, eval)(stylesScript) as (r: string, g: string, n: string[]) => { box: number[]; styles: [string, string][] })('e1', 'snap-1', names)
    expect(styles([]).box).toEqual([0, 0, 10, 10])
    expect(Object.fromEntries(styles([]).styles).display).toBe('block')
    expect(styles(['color', 'nonsense']).styles.map(([n]) => n)).toEqual(['color'])
  })
})
