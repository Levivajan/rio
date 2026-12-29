import { describe, expect, it } from 'vitest'
import { readSwitcherProps } from './TabSwitcher'

describe('readSwitcherProps', () => {
  it('drops junk cards and images that are not data or favicon URLs', () => {
    const r = readSwitcherProps({
      cards: [
        { tabId: 'a', title: 'A', host: 'a.test', favicon: 'clu://favicon/abc', thumb: 'data:image/jpeg;base64,xx' },
        { tabId: '', title: 'no id' },
        null,
        'junk',
        { tabId: 'b', title: 42, favicon: 'javascript:alert(1)', thumb: 'https://evil.test/x.png' }
      ],
      selected: 1
    })
    expect(r.cards).toEqual([
      { tabId: 'a', title: 'A', host: 'a.test', favicon: 'clu://favicon/abc', thumb: 'data:image/jpeg;base64,xx', panes: [], dir: 'row' },
      { tabId: 'b', title: '', host: '', favicon: null, thumb: null, panes: [], dir: 'row' }
    ])
    expect(r.selected).toBe(1)
  })

  it("shows Chromium's favicon2 icons the browser sends", () => {
    const favicon = 'chrome://favicon2/?size=16&scaleFactor=2x&pageUrl=https%3A%2F%2Fa.test%2F&allowGoogleServerFallback=0'
    const r = readSwitcherProps({ cards: [{ tabId: 'a', title: 'A', host: 'a.test', favicon, thumb: null }], selected: 0 })
    expect(r.cards[0]?.favicon).toBe(favicon)
  })

  it("takes a page preview larger than an icon may be, and none over the browser's own limit", () => {
    const card = (chars: number) => readSwitcherProps({ cards: [{ tabId: 'a', thumb: `data:image/jpeg;base64,${'x'.repeat(chars)}` }] }).cards[0]
    expect(card(200 * 1024)?.thumb).not.toBeNull()
    expect(card(400 * 1024)?.thumb).toBeNull()
  })

  it("reads a split's panes: junk panes go, a bad share is even, and one pane left is no split", () => {
    const pane = (tabId: string, share: unknown) => ({ tabId, title: tabId, host: '', share })
    const [split, single] = readSwitcherProps({
      cards: [
        { tabId: 'a', dir: 'col', panes: [pane('a', 0.3), null, pane('b', 7)] },
        { tabId: 'c', dir: 'sideways', panes: [pane('c', 0.5), { title: 'no id' }] }
      ]
    }).cards
    expect(split).toMatchObject({ dir: 'col', panes: [{ tabId: 'a', share: 0.3 }, { tabId: 'b', share: 0.5 }] })
    expect(single).toMatchObject({ dir: 'row', panes: [] })
  })

  it('reads missing or bad props as no cards and no selection', () => {
    expect(readSwitcherProps(null)).toEqual({ cards: [], selected: -1 })
    expect(readSwitcherProps({ cards: 'x', selected: 1.5 })).toEqual({ cards: [], selected: -1 })
  })
})
