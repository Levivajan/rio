import { act, fireEvent, render, screen } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { STOP_DELAY_MS } from '../../common/useSlowLoad'
import { NavButtons } from './NavButtons'
import { Toolbar } from './Toolbar'

const WIN = '00000000-0000-4000-8000-000000000001'
const A = '00000000-0000-4000-8000-00000000000a'
const B = '00000000-0000-4000-8000-00000000000b'

function mount(ui = <NavButtons />) {
  const stub = stubClu({ 'tabs.openMenu': () => ({ rename: null }) })
  window.clu = { ...stub.clu, windowId: WIN }
  render(ui)
  let rev = 0
  const push = (opts: { active?: string; loading?: boolean; hidden?: boolean; toolbar?: boolean; ignoreCache?: boolean }) => {
    const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
    win.activeTabId = opts.active ?? A
    win.shell.toolbar = !!opts.toolbar
    win.shell.sidebar.hidden = !!opts.hidden
    const tab = (id: string) => ({ ...defaultTabState({ id, profileId: WIN, spaceId: WIN, section: 'today', url: 'https://a.com/', title: 'A' }), loading: !!opts.loading, ignoreCache: !!opts.ignoreCache })
    rev += 1
    act(() => stub.push({ kind: 'snapshot', rev, state: { ...defaultState(), rev, windows: { [WIN]: win }, tabs: { [A]: tab(A), [B]: tab(B) } } }))
  }
  return { stub, push }
}
const reload = () => screen.queryByRole('button', { name: 'Reload' })
const stop = () => screen.queryByRole('button', { name: 'Stop' })
const wait = (ms: number) => act(() => vi.advanceTimersByTime(ms))

describe('reload and stop', () => {
  beforeEach(() => vi.useFakeTimers())
  afterEach(() => vi.useRealTimers())

  it('keeps reload through a fast load and shows stop once a load has run for half a second', () => {
    const { push } = mount()
    push({ loading: true })
    wait(STOP_DELAY_MS - 20)
    expect(reload()).not.toBeNull()
    push({ loading: false })
    wait(STOP_DELAY_MS)
    expect(stop()).toBeNull()
    push({ loading: true })
    wait(STOP_DELAY_MS)
    expect(stop()).not.toBeNull()
    expect(reload()).toBeNull()
    push({ loading: false })
    expect(stop()).toBeNull()
    expect(reload()).not.toBeNull()
  })

  it('says so, with two arrows, while the site reloads without the cache', () => {
    const { push } = mount()
    push({ ignoreCache: true })
    expect(reload()).toBeNull()
    expect(screen.getByRole('button', { name: 'Reload without cache' }).querySelector('svg')?.innerHTML).toContain('M14.24 5.97')
  })

  it('gives each tab its own half second', () => {
    const { push } = mount()
    push({ loading: true })
    wait(STOP_DELAY_MS)
    push({ loading: true, active: B })
    expect(stop()).toBeNull()
    wait(STOP_DELAY_MS)
    expect(stop()).not.toBeNull()
  })

  it('duplicates the tab on a Cmd+click or a middle-click, and lists the other reloads on a right-click', () => {
    const { stub, push } = mount()
    push({})
    const button = reload() as HTMLElement
    fireEvent.click(button, { metaKey: true })
    fireEvent(button, new MouseEvent('auxclick', { bubbles: true, button: 1 }))
    fireEvent.click(button, { metaKey: true, shiftKey: true })
    // The copy opens behind; Shift brings it to the front.
    expect(stub.calls.filter((c) => c.name === 'tabs.duplicate').map((c) => (c.payload as { background?: boolean }).background)).toEqual([true, true, false])
    expect(stub.calls.some((c) => c.name === 'nav.reload')).toBe(false)
    fireEvent.contextMenu(button)
    expect(stub.calls.find((c) => c.name === 'tabs.openMenu')?.payload).toMatchObject({ menu: 'reload' })
  })
})

describe('the toolbar with the sidebar hidden', () => {
  const buttons = () => [...document.querySelectorAll('[data-shell="toolbar-nav"] button')].map((b) => b.getAttribute('aria-label'))

  it('starts with the toggle, back, forward and reload, which the hidden row cannot show', () => {
    const { push } = mount(<Toolbar />)
    push({ toolbar: true })
    expect(buttons()).toEqual([])
    push({ toolbar: true, hidden: true })
    expect(buttons()).toEqual(['Show sidebar', 'Go back', 'Go forward', 'Reload'])
  })
})
