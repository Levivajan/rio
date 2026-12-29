import { act, fireEvent, render } from '@testing-library/react'
import { describe, expect, it, vi } from 'vitest'
import { defaultSpaceState, defaultState, defaultTabState, defaultWindowState, type TabState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { FavoritesGrid, ringColor } from './FavoritesGrid'

const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-000000000002'
const PROFILE = '00000000-0000-4000-8000-000000000003'
const A = '00000000-0000-4000-8000-00000000000a'
const B = '00000000-0000-4000-8000-00000000000b'

function mount(extra: Partial<TabState> = {}) {
  const stub = stubClu({ 'tabs.activate': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  const view = render(
    <div className="clu-sidebar">
      <FavoritesGrid />
    </div>
  )
  const tab = (id: string, title: string): TabState => ({ ...defaultTabState({ id, profileId: PROFILE, spaceId: null, section: 'favorite', url: 'https://example.com/', title }), ...extra })
  act(() =>
    stub.push({
      kind: 'snapshot',
      rev: 1,
      state: {
        ...defaultState(),
        rev: 1,
        windows: { [WIN]: { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE }), activeTabId: A } },
        spaces: { [SPACE]: defaultSpaceState({ id: SPACE, name: 'Home', icon: { kind: 'letter' }, color: 'blue', profileId: PROFILE, ephemeral: false }) },
        tabs: { [A]: tab(A, 'Mail'), [B]: tab(B, 'Calendar') },
        favorites: { [PROFILE]: [A, B] }
      }
    })
  )
  const tile = (id: string) => view.container.querySelector<HTMLElement>(`.clu-favorite[data-tab-id="${id}"]`) as HTMLElement
  return { stub, view, tile, activations: () => stub.calls.filter((c) => c.name === 'tabs.activate').map((c) => c.payload) }
}

// A favorite shows no title tooltip and no speaker badge, and a
// favorite selects on the press, as rows do.
describe('FavoritesGrid tiles', () => {
  it('select on the press, not again on the click, and not when already active', () => {
    const { tile, activations } = mount()
    fireEvent.pointerDown(tile(B), { button: 0 })
    expect(activations()).toEqual([{ tabId: B }])
    fireEvent.click(tile(B).querySelector('button') as HTMLElement, { detail: 1 })
    expect(activations()).toEqual([{ tabId: B }])
    fireEvent.pointerDown(tile(A), { button: 0 })
    expect(activations()).toEqual([{ tabId: B }])
  })

  it('a right or modified press selects nothing; Enter on the tile activates it', () => {
    const { tile, activations } = mount()
    fireEvent.pointerDown(tile(B), { button: 2 })
    fireEvent.pointerDown(tile(B), { button: 0, metaKey: true })
    expect(activations()).toEqual([])
    fireEvent.click(tile(B).querySelector('button') as HTMLElement, { detail: 0 })
    expect(activations()).toEqual([{ tabId: B }])
  })

  it('has no tooltip and no speaker badge, even when audible', () => {
    const { view, tile } = mount({ audible: true })
    fireEvent.pointerEnter(tile(B))
    expect(view.container.querySelector('.clu-tooltip-anchor, .clu-tooltip')).toBeNull()
    expect(view.container.querySelector('.clu-favorite-badge, [data-audio]')).toBeNull()
    expect(tile(B).querySelector('button')?.getAttribute('aria-label')).toBe('Calendar')
  })
})

// The selected tile's ring takes the site icon's color from the browser; junk falls back to the accent.
describe('FavoritesGrid ring color', () => {
  it('passes a #rrggbb icon color to the tile and ignores anything else', () => {
    const { tile } = mount({ iconColor: '#f9cb35' })
    expect(tile(A).getAttribute('data-active')).toBe('true')
    expect(tile(A).style.getPropertyValue('--favorite-ring')).toBe('#f9cb35')
    const base = defaultTabState({ id: A, profileId: PROFILE, spaceId: null, section: 'favorite', url: 'https://a.test/' })
    for (const junk of [null, '', 'red', '#fff', 'url(x)', '#f9cb35; background: red']) expect(ringColor({ ...base, iconColor: junk })).toBeNull()
  })

  it('leaves the accent for a monochrome icon color: white, black, gray, too pale or too dark', () => {
    const base = defaultTabState({ id: A, profileId: PROFILE, spaceId: null, section: 'favorite', url: 'https://a.test/' })
    // White (a white logo on clear, or a fully transparent bitmap), GitHub's black, a two-tone icon's gray, near-white
    // and near-black tints, and a washed-out gray-blue.
    for (const mono of ['#ffffff', '#000000', '#808080', '#494949', '#f6f0f2', '#1a0d0d', '#8a8f99']) expect(ringColor({ ...base, iconColor: mono }), mono).toBeNull()
    // Meet's gold, a brand blue and a deep red keep their color.
    for (const hue of ['#f9cb35', '#1a73e8', '#8b1a1a', '#F9CB35']) expect(ringColor({ ...base, iconColor: hue }), hue).toBe(hue)
    const { tile } = mount({ iconColor: '#ffffff' })
    expect(tile(A).style.getPropertyValue('--favorite-ring')).toBe('')
  })

  it('sets no ring color without an icon color, so the ring is the accent', () => {
    const { tile } = mount()
    expect(tile(A).style.getPropertyValue('--favorite-ring')).toBe('')
  })
})

// Show Unread Badge off (the favorite's menu) hides the dot; on, an unread count shows it.
describe('FavoritesGrid unread badge', () => {
  it('shows the dot for an unread count while the badge is on', () => {
    const on = mount({ title: '(3) Inbox' })
    expect(on.tile(A).querySelector('.clu-favorite-unread')).not.toBeNull()
  })

  // The dot is anchored to the tile's lower right corner (it keeps 10 pt from it on a 45 and a 59 pt tile), so the
  // dot is the tile button's own child, never the favicon's.
  it('anchors the dot to the tile corner, not the favicon', () => {
    const on = mount({ title: '(3) Inbox' })
    const dot = on.tile(A).querySelector('.clu-favorite-unread')
    expect(dot?.parentElement?.className).toBe('clu-favorite-tile')
    expect(on.tile(A).querySelector('.clu-favorite-icon .clu-favorite-unread')).toBeNull()
  })

  // Gmail dot: the dot and the card share one rule (gmailUnread), the newer of the fresh feed count and the live
  // page's own title count the browser publishes (titleUnread), never the row's title text, which an asleep or
  // off-pinned row keeps from an older page.
  const gmail = { url: 'https://mail.google.com/mail/u/0/#inbox', title: 'Inbox (3) - me@x.com - Gmail' }
  it('hides an asleep Gmail favorite\'s stored count', () => {
    const asleep = mount({ ...gmail, lifecycle: 'unloaded' })
    expect(asleep.tile(A).querySelector('.clu-favorite-unread')).toBeNull()
    expect(asleep.tile(A).dataset.unread).toBe('false')
  })

  it('shows a live Gmail page\'s title count', () => {
    const live = mount({ ...gmail, lifecycle: 'live', titleUnread: 3, titleAt: 1 })
    expect(live.tile(A).querySelector('.clu-favorite-unread')).not.toBeNull()
    expect(live.tile(A).dataset.unread).toBe('true')
  })

  it.each(['unloaded', 'hibernated', 'live'] as const)('lights a %s Gmail favorite from the feed\'s count', (lifecycle) => {
    const unread = mount({ ...gmail, title: 'Gmail', lifecycle, mailUnread: 5, mailAt: 1 })
    expect(unread.tile(A).dataset.unread).toBe('true')
    expect(unread.tile(A).querySelector('.clu-favorite-unread')).not.toBeNull()
  })

  it.each(['unloaded', 'hibernated', 'live'] as const)('darkens a %s Gmail favorite whose feed has no unread mail', (lifecycle) => {
    expect(mount({ ...gmail, lifecycle, mailUnread: 0, mailAt: 1 }).tile(A).dataset.unread).toBe('false')
  })

  it('darkens a live Gmail favorite whose title says 0 after the feed said 1', () => {
    expect(mount({ ...gmail, lifecycle: 'live', title: 'Inbox - me@x.com - Gmail', mailUnread: 1, mailAt: 1, titleUnread: 0, titleAt: 2 }).tile(A).dataset.unread).toBe('false')
  })

  it('lights a live Gmail favorite whose title says 1 after the feed said 0', () => {
    expect(mount({ ...gmail, lifecycle: 'live', title: 'Inbox (1) - me@x.com - Gmail', mailUnread: 0, mailAt: 1, titleUnread: 1, titleAt: 2 }).tile(A).dataset.unread).toBe('true')
  })

  it('keeps a live Gmail favorite dark when the feed said 0 after the title said 1', () => {
    expect(mount({ ...gmail, lifecycle: 'live', title: 'Inbox (1) - me@x.com - Gmail', mailUnread: 0, mailAt: 2, titleUnread: 1, titleAt: 1 }).tile(A).dataset.unread).toBe('false')
  })

  it('lights a Gmail favorite from the live title count while its stored title has none (off its pinned URL)', () => {
    expect(mount({ ...gmail, lifecycle: 'live', title: 'Inbox - me@x.com - Gmail', titleUnread: 4, titleAt: 1 }).tile(A).dataset.unread).toBe('true')
  })

  it('darkens a Gmail favorite whose live title has no count while its stored title says 4 (off its pinned URL)', () => {
    expect(mount({ ...gmail, lifecycle: 'live', title: 'Inbox (4) - me@x.com - Gmail', titleUnread: 0, titleAt: 1 }).tile(A).dataset.unread).toBe('false')
  })

  it('darkens an asleep Gmail favorite once its feed count is dropped as stale', () => {
    expect(mount({ ...gmail, lifecycle: 'unloaded', mailUnread: null }).tile(A).dataset.unread).toBe('false')
  })

  it('shows no feed count with the badge off', () => {
    expect(mount({ ...gmail, lifecycle: 'unloaded', mailUnread: 5, unreadBadge: false }).tile(A).dataset.unread).toBe('false')
  })

  it('hides it once the badge is off', () => {
    const off = mount({ title: '(3) Inbox', unreadBadge: false })
    expect(off.tile(A).querySelector('.clu-favorite-unread')).toBeNull()
    expect(off.tile(A).dataset.unread).toBe('false')
  })
})

// A preview favorite asks for its card 230 ms into a hover, on the sidebar under the tile; other
// favorites ask for nothing, and leaving the tile hides it.
describe('FavoritesGrid mail preview', () => {
  it('asks for the card after 230 ms on a Gmail tile only', () => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount({ url: 'https://mail.google.com/mail/u/0/#inbox' })
      tile(A).getBoundingClientRect = () => ({ x: 8, y: 90, width: 60.5, height: 47, top: 90, left: 8, right: 68.5, bottom: 137, toJSON: () => null })
      ;(tile(A).parentElement as HTMLElement).getBoundingClientRect = () => ({ x: 8, y: 90, width: 197, height: 47, top: 90, left: 8, right: 205, bottom: 137, toJSON: () => null })
      const hovers = () => stub.calls.filter((c) => c.name === 'tabs.hover').map((c) => c.payload)
      fireEvent.pointerEnter(tile(A))
      vi.advanceTimersByTime(229)
      expect(hovers()).toEqual([])
      vi.advanceTimersByTime(1)
      // Gmail's card hangs from the tile's lower right corner, 3.5 over it.
      expect(hovers()).toEqual([{ tabId: A, anchor: { x: Math.round(68.5 - 3.5 - 11), y: Math.round(137 - 3.5 - 12), width: 0, height: 0 } }])
      // The card closes 75 ms after the pointer leaves, time to cross onto it.
      fireEvent.pointerLeave(tile(A))
      vi.advanceTimersByTime(74)
      expect(hovers()).toHaveLength(1)
      vi.advanceTimersByTime(1)
      expect(hovers().at(-1)).toEqual({ tabId: null })
    } finally {
      vi.useRealTimers()
    }
  })

  // The hold before Gmail's card closes. Coming back to the tile keeps the card as it is; a press closes it
  // at once; once the hold ran out the frame lets go, and the card itself (tabs.hover held) decides.
  it('holds Gmail\'s card 75 ms after the pointer leaves the tile, and a return or a press ends the hold', () => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount({ url: 'https://mail.google.com/mail/u/0/#inbox' })
      const hovers = () => stub.calls.filter((c) => c.name === 'tabs.hover').map((c) => (c.payload as { tabId: string | null }).tabId)
      fireEvent.pointerEnter(tile(A))
      vi.advanceTimersByTime(230)
      fireEvent.pointerLeave(tile(A))
      vi.advanceTimersByTime(50)
      fireEvent.pointerEnter(tile(A))
      vi.advanceTimersByTime(1000)
      // The return asks for the card again (it may have faded after the pointer crossed it) and nothing closes it.
      expect(hovers()).toEqual([A, A])
      fireEvent.pointerLeave(tile(A))
      vi.advanceTimersByTime(30)
      fireEvent.pointerDown(tile(A))
      expect(hovers()).toEqual([A, A, null])
      vi.advanceTimersByTime(1000)
      expect(hovers()).toEqual([A, A, null])
    } finally {
      vi.useRealTimers()
    }
  })

  // A Calendar tile's live card takes no pointer, so it closes as the pointer leaves.
  it('closes a Calendar tile\'s card at once on leave', () => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount({ url: 'https://calendar.google.com/calendar/u/0/r' })
      const hovers = () => stub.calls.filter((c) => c.name === 'tabs.hover').map((c) => (c.payload as { tabId: string | null }).tabId)
      fireEvent.pointerEnter(tile(A))
      vi.advanceTimersByTime(230)
      fireEvent.pointerLeave(tile(A))
      expect(hovers()).toEqual([A, null])
    } finally {
      vi.useRealTimers()
    }
  })

  // The second column's card hangs at the first column's place, on the sidebar under its own tile.
  it("hangs a later column's Gmail card inside the sidebar, under its tile", () => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount({ url: 'https://mail.google.com/mail/u/1/#inbox' })
      tile(A).getBoundingClientRect = () => ({ x: 8, y: 90, width: 60.5, height: 47, top: 90, left: 8, right: 68.5, bottom: 137, toJSON: () => null })
      tile(B).getBoundingClientRect = () => ({ x: 76.5, y: 90, width: 60.5, height: 47, top: 90, left: 76.5, right: 137, bottom: 137, toJSON: () => null })
      fireEvent.pointerEnter(tile(B))
      vi.advanceTimersByTime(230)
      expect(stub.calls.filter((c) => c.name === 'tabs.hover').map((c) => c.payload)).toEqual([{ tabId: B, anchor: { x: Math.round(68.5 - 3.5 - 11), y: Math.round(137 - 3.5 - 12), width: 0, height: 0 } }])
      fireEvent.pointerLeave(tile(B))
      vi.advanceTimersByTime(75)
      expect(stub.calls.filter((c) => c.name === 'tabs.hover').at(-1)?.payload).toEqual({ tabId: null })
    } finally {
      vi.useRealTimers()
    }
  })

  // A Calendar tile hangs its live card on the sidebar under the tile, as Gmail's does, never beside the
  // sidebar out over the page.
  it.each([
    ['Calendar', 'https://calendar.google.com/calendar/u/0/r']
  ])("hangs a %s tile's card on the sidebar under its tile", (_name, url) => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount({ url })
      tile(A).getBoundingClientRect = () => ({ x: 8, y: 90, width: 60.5, height: 47, top: 90, left: 8, right: 68.5, bottom: 137, toJSON: () => null })
      tile(B).getBoundingClientRect = () => ({ x: 76.5, y: 90, width: 60.5, height: 47, top: 90, left: 76.5, right: 137, bottom: 137, toJSON: () => null })
      ;(tile(A).parentElement as HTMLElement).getBoundingClientRect = () => ({ x: 8, y: 90, width: 197, height: 47, top: 90, left: 8, right: 205, bottom: 137, toJSON: () => null })
      fireEvent.pointerEnter(tile(B))
      vi.advanceTimersByTime(230)
      expect(stub.calls.filter((c) => c.name === 'tabs.hover').map((c) => c.payload)).toEqual([{ tabId: B, anchor: { x: Math.round(68.5 - 3.5 - 11), y: Math.round(137 - 3.5 - 12), width: 0, height: 0 } }])
      fireEvent.pointerLeave(tile(B))
      expect(stub.calls.filter((c) => c.name === 'tabs.hover').at(-1)?.payload).toEqual({ tabId: null })
    } finally {
      vi.useRealTimers()
    }
  })

  // Entering the next tile closes the first one's card at once; the next card waits its own 230 ms.
  it('closes the previous tile\'s card as the pointer reaches the next one', () => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount({ url: 'https://mail.google.com/mail/u/0/#inbox' })
      const hovers = () => stub.calls.filter((c) => c.name === 'tabs.hover').map((c) => (c.payload as { tabId: string | null }).tabId)
      fireEvent.pointerEnter(tile(A))
      vi.advanceTimersByTime(230)
      expect(hovers()).toEqual([A])
      fireEvent.pointerEnter(tile(B))
      expect(hovers()).toEqual([A, null])
      vi.advanceTimersByTime(230)
      expect(hovers()).toEqual([A, null, B])
    } finally {
      vi.useRealTimers()
    }
  })

  // A Calendar page whose account cannot be read has no live card, so its tile shows
  // nothing on hover, as its row does (livePreviewUrl), never a title card pinned at the tile's corner. A
  // Meet tile has no card at all.
  it.each([
    ['Calendar with disagreeing accounts', 'https://calendar.google.com/calendar/u/0/r?authuser=1'],
    ['Workspace Calendar', 'https://calendar.google.com/calendar/a/example.com/r'],
    ['Meet', 'https://meet.google.com/?authuser=1'],
    ['Meet with disagreeing accounts', 'https://meet.google.com/u/0/?authuser=2']
  ])('asks for nothing on a %s tile', (_name, url) => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount({ url })
      fireEvent.pointerEnter(tile(A))
      vi.advanceTimersByTime(2000)
      fireEvent.pointerLeave(tile(A))
      expect(stub.calls.some((c) => c.name === 'tabs.hover')).toBe(false)
    } finally {
      vi.useRealTimers()
    }
  })

  it('asks for nothing on another site', () => {
    vi.useFakeTimers()
    try {
      const { stub, tile } = mount()
      fireEvent.pointerEnter(tile(A))
      vi.advanceTimersByTime(2000)
      expect(stub.calls.some((c) => c.name === 'tabs.hover')).toBe(false)
    } finally {
      vi.useRealTimers()
    }
  })
})
