import { act, fireEvent, render } from '@testing-library/react'
import { describe, expect, it, vi } from 'vitest'
import { defaultState, defaultTabState, type OverlaySurfaceState } from '../../../shared/state'
import type { Json } from '../../../shared/types'
import { stubClu } from '../../../test-utils/stubClu'
import { mailLink, mailTime, TabHoverCard } from './TabHoverCard'

const card = (props: Record<string, unknown>) =>
  render(<TabHoverCard windowId="w" instance={{ instanceId: 'i', surface: 'tab-hover', layer: 'passive', modality: 'passive', focus: false, openedFrom: null, slot: 2, rect: { x: 0, y: 0, width: 255, height: 80 }, props: props as Json } as OverlaySurfaceState} />)

// A Gmail favorite's preview card says how much unread mail there is; junk counts read as none.
describe('TabHoverCard mail preview', () => {
  const item = (n: number) => ({ author: `Sender ${n}`, title: `Subject ${n}`, issued: `2026-11-10T1${n}:00:00Z`, url: `https://mail.google.com/mail?message_id=${n}` })
  const mail = (props: Record<string, unknown>) => card({ kind: 'mail', site: 'Gmail', title: 'Inbox', width: 255, height: 80, ...props })

  it('is the design card with no unread mail: two lines, the leaf on the second', () => {
    for (const mailSource of ['feed', 'title']) {
      const view = mail({ unread: 0, mailSource, mailItems: [] })
      const exhale = view.container.querySelector('.clu-mail-exhale')
      expect(exhale?.textContent).toBe('No unread emails, you can exhale!\u{1F343}')
      expect(exhale?.querySelector('br')).not.toBeNull()
      view.unmount()
    }
  })

  it('lists the newest unread messages from the feed, sender, subject and time, at most 5', () => {
    const view = mail({ unread: 40, mailSource: 'feed', mailItems: [1, 2, 3, 4, 5, 6].map(item) })
    expect(view.container.querySelector('.clu-mail-head')?.textContent).toBe('40 unread emails')
    const rows = [...view.container.querySelectorAll('.clu-mail-row')]
    expect(rows).toHaveLength(5)
    expect(rows[0]?.querySelector('.clu-mail-from')?.textContent).toBe('Sender 1')
    expect(rows[0]?.querySelector('.clu-mail-subject')?.textContent).toBe('Subject 1')
    expect(rows[0]?.querySelector('.clu-mail-time')?.textContent).not.toBe('')
    expect(view.container.textContent).not.toContain('No unread')
  })

  it('lays each row out as sender left, time right, subject below, and redraws in place when new mail arrives', () => {
    const instance = (unread: number, items: ReturnType<typeof item>[]) =>
      ({ instanceId: 'i', surface: 'tab-hover', layer: 'passive', modality: 'passive', focus: false, openedFrom: null, slot: 2, rect: { x: 0, y: 0, width: 255, height: 288 },
         props: { kind: 'mail', site: 'Gmail', title: 'Inbox (7) - ada@x.com - Gmail', width: 255, height: 288, unread, mailSource: 'feed', mailItems: items } as Json }) as OverlaySurfaceState
    const view = render(<TabHoverCard windowId="w" instance={instance(7, [7, 6, 5, 4, 3].map(item))} />)
    const head = view.container.querySelector('.clu-mail-head')
    expect(head?.textContent).toBe('7 unread emails')
    const first = view.container.querySelector('.clu-mail-row')
    const line = first?.querySelector('.clu-mail-line')
    expect([...(line?.children ?? [])].map((c) => c.className)).toEqual(['clu-mail-from', 'clu-mail-time'])
    expect(line?.nextElementSibling?.className).toBe('clu-mail-subject')
    view.rerender(<TabHoverCard windowId="w" instance={instance(8, [8, 7, 6, 5, 4].map(item))} />)
    expect(view.container.querySelector('.clu-mail-head')).toBe(head)
    expect(head?.textContent).toBe('8 unread emails')
    const rows = [...view.container.querySelectorAll('.clu-mail-row')]
    expect(rows).toHaveLength(5)
    expect(rows.map((r) => r.querySelector('.clu-mail-from')?.textContent)).toEqual(['Sender 8', 'Sender 7', 'Sender 6', 'Sender 5', 'Sender 4'])
    expect(rows[0]?.querySelector('.clu-mail-subject')?.textContent).toBe('Subject 8')
  })

  it('fills the count-only card in with the messages in place when the feed answers', () => {
    const instance = (props: Record<string, unknown>) =>
      ({ instanceId: 'i', surface: 'tab-hover', layer: 'passive', modality: 'passive', focus: false, openedFrom: null, slot: 2, rect: { x: 0, y: 0, width: 255, height: 80 },
         props: { kind: 'mail', site: 'Gmail', title: 'Inbox (2) - ada@x.com - Gmail', width: 255, height: 80, unread: 2, ...props } as Json }) as OverlaySurfaceState
    const view = render(<TabHoverCard windowId="w" instance={instance({ mailSource: 'title' })} />)
    const root = view.container.firstElementChild
    expect(root?.textContent).toBe('2 unread emails')
    expect(root?.getAttribute('data-source')).toBe('title')
    view.rerender(<TabHoverCard windowId="w" instance={instance({ mailSource: 'feed', height: 132, mailItems: [2, 1].map(item) })} />)
    // The same element, so the card's grow-in never plays again.
    expect(view.container.firstElementChild).toBe(root)
    expect(root?.getAttribute('data-source')).toBe('feed')
    expect(root?.querySelector('.clu-mail-head')?.textContent).toBe('2 unread emails')
    expect([...(root?.querySelectorAll('.clu-mail-from') ?? [])].map((e) => e.textContent)).toEqual(['Sender 2', 'Sender 1'])
  })

  it('turns a sleeping row\'s title pill into the message list when an ok answer reaches the open card', () => {
    const instance = (props: Record<string, unknown>) =>
      ({ instanceId: 'i', surface: 'tab-hover', layer: 'passive', modality: 'passive', focus: false, openedFrom: null, slot: 2, rect: { x: 0, y: 0, width: 255, height: 44 },
         props: { title: 'Inbox (2) - ada@x.com - Gmail', width: 255, height: 44, ...props } as Json }) as OverlaySurfaceState
    const view = render(<TabHoverCard windowId="w" instance={instance({ kind: 'title', unread: 0 })} />)
    expect(view.container.querySelector('.clu-hover-card')?.textContent).toBe('Inbox (2) - ada@x.com - Gmail')
    view.rerender(<TabHoverCard windowId="w" instance={instance({ kind: 'mail', site: 'Gmail', unread: 2, mailSource: 'feed', height: 132, mailItems: [2, 1].map(item) })} />)
    expect(view.container.querySelector('.clu-hover-card')).toBeNull()
    expect(view.container.querySelector('.clu-mail-head')?.textContent).toBe('2 unread emails')
    expect([...view.container.querySelectorAll('.clu-mail-from')].map((e) => e.textContent)).toEqual(['Sender 2', 'Sender 1'])
  })

  it('shows the count alone when the feed was unavailable (3 and 40 from the title)', () => {
    expect(mail({ unread: 3, mailSource: 'title' }).getByRole('tooltip').textContent).toBe('3 unread emails')
    expect(mail({ unread: 40, mailSource: 'title' }).getAllByRole('tooltip')[1]?.textContent).toBe('40 unread emails')
    expect(mail({ unread: 1, mailSource: 'title' }).getAllByRole('tooltip')[2]?.textContent).toBe('1 unread email')
  })

  it('never says "No unread emails" without a source that says so, and reads junk as no count', () => {
    for (const unread of [0, -4, Number.NaN, '7', null]) {
      const view = mail({ unread, mailSource: 'unknown' })
      expect(view.container.textContent).toBe('Open Gmail to check for unread email')
      view.unmount()
    }
    const junk = mail({ unread: 2, mailSource: 'feed', mailItems: ['x', null, { author: 7, title: ['t'] }] })
    expect(junk.container.querySelectorAll('.clu-mail-row')).toHaveLength(1)
    expect(junk.container.querySelector('.clu-mail-from')?.textContent).toBe('Unknown sender')
    expect(junk.container.querySelector('.clu-mail-subject')?.textContent).toBe('(no subject)')
  })

  it('shows the time of day for today and the date before it, nothing for junk', () => {
    const now = new Date('2026-11-10T22:00:00')
    expect(mailTime('2026-11-10T09:05:00', now)).toBe('9:05 AM')
    expect(mailTime('2026-11-08T09:05:00', now)).toBe('Nov 8')
    expect(mailTime('soon', now)).toBe('')
    expect(mailTime('', now)).toBe('')
  })

  // The card follows the system appearance, never the space's tint: a dark space in light mode keeps the
  // light card, and dark mode gets the dark one.
  it('follows the app appearance, not the root theme the space sets', () => {
    const stub = stubClu()
    window.clu = stub.clu
    document.documentElement.dataset.theme = 'dark'
    const light = mail({ unread: 2, mailSource: 'feed', mailItems: [1, 2].map(item) })
    expect(light.getByRole('dialog').getAttribute('data-appearance')).toBe('light')
    const base = defaultState()
    act(() => stub.push({ kind: 'snapshot', rev: 900, state: { ...base, rev: 900, app: { ...base.app, appearance: { ...base.app.appearance, mode: 'dark', resolved: 'dark' } } } }))
    expect(light.getByRole('dialog').getAttribute('data-appearance')).toBe('dark')
    light.unmount()
    const short = mail({ unread: 3, mailSource: 'title' })
    expect(short.getByRole('tooltip').getAttribute('data-appearance')).toBe('dark')
    short.unmount()
    act(() => stub.push({ kind: 'snapshot', rev: 901, state: { ...base, rev: 901 } }))
    delete document.documentElement.dataset.theme
  })

  it('keeps the title pill for other pages', () => {
    const view = card({ kind: 'title', title: 'Docs', width: 336, height: 44 })
    expect(view.container.querySelector('.clu-hover-card')?.textContent).toBe('Docs')
    expect(view.container.querySelector('.clu-mail-card')).toBeNull()
  })
})

// A Calendar row's card is Rio's own day view of the events the browser sends; it never shows a page or a
// snapshot.
describe('TabHoverCard day view', () => {
  const props = { kind: 'preview', site: 'Google Calendar', title: 'Calendar', width: 256, height: 273 }
  const events = [
    { start: 0, end: 1440, title: 'Team offsite', allDay: true },
    { start: 720, end: 780, title: 'Executive sync', allDay: false },
    { start: 720, end: 750, title: 'Review', allDay: false },
    { start: 870, end: 885, title: '', allDay: false }
  ]
  it("lists today's meetings with their time and title over the hour rows and the now line", () => {
    vi.useFakeTimers({ now: new Date(2026, 10, 19, 11, 36), toFake: ['Date', 'setInterval', 'clearInterval'] })
    const view = card({ ...props, events, image: 'data:image/jpeg;base64,AAAA' })
    const box = view.getByRole('tooltip')
    expect(box.getAttribute('aria-label')).toBe('Google Calendar preview')
    expect(box.classList.contains('clu-live-card')).toBe(true)
    expect(view.container.querySelector('img')).toBeNull()
    expect([...view.container.querySelectorAll('.clu-day-hour')].map((h) => h.textContent)).toEqual(['11 AM', '12 PM', '1 PM', '2 PM', '3 PM', '4 PM'])
    const chips = [...view.container.querySelectorAll('.clu-day-chip')]
    expect(chips.map((c) => c.textContent)).toEqual(['Executive sync12 \u2013 1pm', 'Review, 12pm', '(No title), 2:30pm'])
    expect((chips[0] as HTMLElement).style.top).toBe('62.5px')
    expect(chips[1]?.hasAttribute('data-one-line')).toBe(true)
    expect((view.container.querySelector('.clu-day-now') as HTMLElement).style.top).toBe(`${20.5 + (36 * 42) / 60}px`)
    expect(view.container.querySelector('.clu-day-band')?.textContent).toBe('Team offsite')
    expect(view.container.querySelector('.clu-day-nothing')).toBeNull()
    // The now line moves with the clock.
    act(() => { vi.advanceTimersByTime(60_000) })
    expect((view.container.querySelector('.clu-day-now') as HTMLElement).style.top).toBe(`${20.5 + (37 * 42) / 60}px`)
    view.unmount()
    vi.useRealTimers()
  })

  it('says when nothing is left today, and treats junk events as none', () => {
    vi.useFakeTimers({ now: new Date(2026, 10, 15, 23, 28), toFake: ['Date'] })
    for (const junk of [[], undefined, 'events', [{ start: 'x' }, null]]) {
      const view = card({ ...props, events: junk })
      expect(view.container.querySelectorAll('.clu-day-chip')).toHaveLength(0)
      expect(view.getByRole('status').textContent).toBe('Nothing else today')
      expect(view.container.querySelector('.clu-day-hour')?.textContent).toBe('6 PM')
      view.unmount()
    }
    vi.useRealTimers()
  })
})

// A Calendar row whose live page can never show gets the title pill with the row's icon, never the live
// card's bare frame.
describe('TabHoverCard plain card', () => {
  const TAB = '00000000-0000-4000-8000-0000000000c7'
  const props = { kind: 'title', icon: true, tabId: TAB, title: 'Google Calendar - Sunday, November 15, 2026', width: 336, height: 44 }
  it("shows the row's icon and title, and no frame", () => {
    const stub = stubClu()
    window.clu = stub.clu
    const base = defaultState()
    const tab = { ...defaultTabState({ id: TAB, profileId: 'p', spaceId: null, section: 'pinned', url: 'https://calendar.google.com/calendar/u/0/r' }), favicon: 'chrome://favicon2/?cluIcon=d15' }
    const view = card(props)
    act(() => stub.push({ kind: 'snapshot', rev: 950, state: { ...base, rev: 950, tabs: { [TAB]: tab } } }))
    const pill = view.getByRole('tooltip')
    expect(pill.classList.contains('clu-hover-card-plain')).toBe(true)
    expect(pill.textContent).toBe(props.title)
    expect(pill.querySelector('img')?.getAttribute('src')).toBe('chrome://favicon2/?cluIcon=d15')
    expect(view.container.querySelector('.clu-live-card')).toBeNull()
    view.unmount()
    // An icon that fails to load, or no row in state, gets the letter tile.
    act(() => stub.push({ kind: 'snapshot', rev: 951, state: { ...base, rev: 951 } }))
    const bare = card(props)
    expect(bare.container.querySelector('.clu-letter-tile')?.textContent).toBe('G')
    expect(bare.getByRole('tooltip').textContent).toBe(`G${props.title}`)
    bare.unmount()
    // Without the flag it is the plain title pill, as before.
    const pill2 = card({ ...props, icon: 'yes' })
    expect(pill2.container.querySelector('.clu-hover-card-plain')).toBeNull()
    expect(pill2.container.querySelector('.clu-hover-card')?.textContent).toBe(props.title)
  })

  // A first hover opens plain while the day page gets ready; the browser then sends the day view `grown`, which
  // replaces the pill in place with no grow.
  it('turns into the day view in place, never growing in', () => {
    const view = card(props)
    expect(view.container.querySelector('.clu-hover-card-plain')).not.toBeNull()
    const day = { kind: 'preview', site: 'Google Calendar', tabId: TAB, title: props.title, width: 256, height: 273, events: [] }
    view.rerender(<TabHoverCard windowId="w" instance={{ instanceId: 'i', surface: 'tab-hover', layer: 'passive', modality: 'passive', focus: false, openedFrom: null, slot: 2, rect: { x: 0, y: 0, width: 256, height: 273 }, props: { ...day, grown: true } as Json } as OverlaySurfaceState} />)
    expect(view.container.querySelector('.clu-live-card')?.hasAttribute('data-grown')).toBe(true)
    expect(view.container.querySelector('.clu-hover-card-plain')).toBeNull()
    expect(view.container.querySelectorAll('[role="tooltip"]')).toHaveLength(1)
    view.unmount()
    // A day view that opens as one grows in as before; only a real true counts.
    for (const grown of [undefined, 'yes', 1]) {
      const opened = card({ ...day, grown })
      expect(opened.container.querySelector('.clu-live-card')?.hasAttribute('data-grown')).toBe(false)
      opened.unmount()
    }
  })
})

// The title pill fades out over 90 ms while the browser keeps it marked closing; it runs once.
describe('TabHoverCard fade out', () => {
  it('marks only a closing title pill, and only for a real true', () => {
    const open = card({ kind: 'title', title: 'Docs', width: 336, height: 44 })
    expect(open.container.querySelector('.clu-hover-card')?.hasAttribute('data-closing')).toBe(false)
    open.unmount()
    for (const closing of ['true', 1, null]) {
      const view = card({ kind: 'title', title: 'Docs', width: 336, height: 44, closing })
      expect(view.container.querySelector('.clu-hover-card')?.hasAttribute('data-closing')).toBe(false)
      view.unmount()
    }
    const closing = card({ kind: 'title', title: 'Docs', width: 336, height: 44, closing: true })
    expect(closing.container.querySelector('.clu-hover-card')?.getAttribute('data-closing')).toBe('true')
  })

  it('keeps the closing pill the same element through a re-render, so its fade never restarts', () => {
    const props = { kind: 'title', title: 'Docs', width: 336, height: 44, closing: true }
    const instance = { instanceId: 'i', surface: 'tab-hover', layer: 'passive', modality: 'passive', focus: false, openedFrom: null, slot: 2, rect: { x: 0, y: 0, width: 255, height: 80 } }
    const view = render(<TabHoverCard windowId="w" instance={{ ...instance, props } as OverlaySurfaceState} />)
    const el = view.container.querySelector('.clu-hover-card')
    view.rerender(<TabHoverCard windowId="w" instance={{ ...instance, props: { ...props } } as OverlaySurfaceState} />)
    expect(view.container.querySelector('.clu-hover-card')).toBe(el)
  })
})

// Gmail's message list is usable: it holds itself open while the pointer is on it, and a click on a message
// opens it in the row's own tab (tabs.openMail); only Gmail links open.
describe('TabHoverCard mail list pointer', () => {
  const TAB = '00000000-0000-4000-8000-00000000000a'
  const items = [
    { author: 'A', title: 'One', issued: '', url: 'https://mail.google.com/mail?account_id=x&message_id=1&view=conv&extsrc=atom' },
    { author: 'B', title: 'Two', issued: '', url: 'javascript:alert(1)' },
    { author: 'C', title: 'Three', issued: '', url: 'https://mail.google.com.evil.test/x' }
  ]
  const mount = (props: Record<string, unknown> = {}) => {
    const stub = stubClu({ 'tabs.hover': () => null, 'tabs.openMail': () => null })
    window.clu = { ...stub.clu, windowId: 'w' }
    const view = card({ kind: 'mail', site: 'Gmail', title: 'Inbox', width: 255, height: 200, unread: 3, mailSource: 'feed', mailItems: items, tabId: TAB, ...props })
    const of = (name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)
    return { view, of }
  }

  it('holds the card while the pointer is on it and lets go as it leaves', () => {
    const { view, of } = mount()
    const list = view.container.querySelector('.clu-mail-list') as HTMLElement
    fireEvent.pointerEnter(list)
    fireEvent.pointerLeave(list)
    expect(of('tabs.hover')).toEqual([{ tabId: TAB, held: true }, { tabId: TAB, held: false }])
  })

  it('opens a clicked message in the row\'s own tab, and only a Gmail link', () => {
    const { view, of } = mount()
    const rows = view.container.querySelectorAll<HTMLElement>('.clu-mail-row')
    expect([...rows].map((r) => r.dataset.link ?? null)).toEqual(['true', null, null])
    rows.forEach((r) => fireEvent.click(r))
    expect(of('tabs.openMail')).toEqual([{ tabId: TAB, url: items[0]?.url }])
  })

  it('sends nothing without the row it belongs to', () => {
    const { view, of } = mount({ tabId: 42 })
    fireEvent.pointerEnter(view.container.querySelector('.clu-mail-list') as HTMLElement)
    view.container.querySelectorAll<HTMLElement>('.clu-mail-row').forEach((r) => fireEvent.click(r))
    expect(of('tabs.hover')).toEqual([])
    expect(of('tabs.openMail')).toEqual([])
  })

  it('reads a link as Gmail\'s only for https://mail.google.com', () => {
    expect(mailLink('https://mail.google.com/mail/u/1/#inbox/abc')).toBe('https://mail.google.com/mail/u/1/#inbox/abc')
    expect(mailLink('http://mail.google.com/')).toBeNull()
    expect(mailLink('https://mail.google.com.evil.test/')).toBeNull()
    expect(mailLink('not a url')).toBeNull()
    expect(mailLink('')).toBeNull()
  })
})
