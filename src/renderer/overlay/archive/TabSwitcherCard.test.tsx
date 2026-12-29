import { fireEvent, render } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import type { OverlaySurfaceState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { TabSwitcher } from './TabSwitcher'

const WIN = '00000000-0000-4000-8000-000000000001'
const A = '11111111-1111-4111-8111-111111111111'
const B = '22222222-2222-4222-8222-222222222222'

function renderSwitcher(cards: unknown[] = [{ tabId: A, title: 'A', host: 'a.test' }, { tabId: B, title: 'B', host: 'b.test' }]) {
  const stub = stubClu()
  window.clu = stub.clu
  const instance = {
    instanceId: '77777777-7777-4777-8777-777777777777',
    surface: 'tab-switcher',
    layer: 'passive',
    modality: 'passive',
    rect: null,
    openedFrom: null,
    focus: false,
    slot: 1,
    props: { cards, selected: 1 }
  } as unknown as OverlaySurfaceState
  const view = render(<TabSwitcher instance={instance} windowId={WIN} />)
  const card = (id: string) => view.container.querySelector(`[data-tab-id="${id}"]`) as HTMLElement
  const commits = () => stub.calls.filter((c) => c.name === 'switcher.respond').map((c) => c.payload)
  return { card, commits }
}

describe('TabSwitcher cards', () => {
  it('commits the card the primary button releases on, with Control held as the hand holds it', () => {
    const { card, commits } = renderSwitcher()
    fireEvent.pointerDown(card(A), { button: 0, ctrlKey: true })
    fireEvent.pointerUp(card(A), { button: 0, ctrlKey: true })
    expect(commits()).toEqual([{ action: 'commit', tabId: A }])
    fireEvent.pointerUp(card(B), { button: 0 })
    expect(commits()).toEqual([{ action: 'commit', tabId: A }, { action: 'commit', tabId: B }])
  })

  it('the pointer selects the card it moves over, not the one it rests on', () => {
    const { card, commits: sent } = renderSwitcher()
    // jsdom has no PointerEvent coordinates of its own; a MouseEvent of the pointer type carries them.
    const move = (id: string, x: number) => fireEvent(card(id), new MouseEvent('pointermove', { bubbles: true, screenX: x, screenY: 10 }))
    move(A, 50)
    move(A, 50)
    expect(sent()).toEqual([])
    move(A, 52)
    expect(sent()).toEqual([{ action: 'point', tabId: A }])
    // The selected card asks for nothing.
    move(B, 200)
    expect(sent()).toHaveLength(1)
  })

  it('a split is one card that shows its panes and names them', () => {
    const pane = (tabId: string, title: string, share: number) => ({ tabId, title, host: '', share })
    const { card } = renderSwitcher([{ tabId: A, title: 'A', host: 'a.test', dir: 'row', panes: [pane(A, 'Left', 0.7), pane(B, 'Right', 0.3)] }])
    expect(card(A).getAttribute('aria-label')).toBe('Left, Right')
    const previews = [...card(A).querySelectorAll<HTMLElement>('.clu-switcher-split > .clu-switcher-preview')]
    expect(previews.map((p) => p.style.flexGrow)).toEqual(['0.7', '0.3'])
    expect(card(A).querySelector('.clu-switcher-title')).toBeNull()
  })

  it('ignores the other buttons and keeps the context menu away', () => {
    const { card, commits } = renderSwitcher()
    fireEvent.pointerUp(card(A), { button: 2 })
    expect(commits()).toEqual([])
    expect(fireEvent.contextMenu(card(A))).toBe(false)
  })
})
