// A Blank Window (window.newBlank): its sidebar lists its own tabs and nothing of the profile's spaces.
import { act, render } from '@testing-library/react'
import { afterEach, beforeEach, expect, it, vi } from 'vitest'
import { defaultSpaceState, defaultState, defaultTabState, defaultWindowState, type CluState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { setStateMirrorForTest, stateMirror } from '../../common/store'
import { App } from '../App'

const WIN = '00000000-0000-4000-8000-000000000001'
const OWN = '00000000-0000-4000-8000-000000000002'
const P1 = '00000000-0000-4000-8000-000000000011'
const TAB = '00000000-0000-4000-8000-00000000000a'

// What the browser publishes for one (clu_state_builder.cc): one unsaved space, on the profile it came from.
function state(blank: boolean): CluState {
  return {
    ...defaultState(),
    rev: 1,
    windows: { [WIN]: { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: OWN }), blank, activeTabId: TAB } },
    spaceOrder: [OWN],
    spaces: { [OWN]: { ...defaultSpaceState({ id: OWN, name: 'Blank Window', icon: { kind: 'letter' }, color: 'slate', profileId: P1, ephemeral: blank }), today: [TAB] } },
    tabs: { [TAB]: defaultTabState({ id: TAB, profileId: P1, spaceId: OWN, section: 'today', url: 'https://example.com/', title: 'Example' }) },
    favorites: { [P1]: [] }
  }
}

function mount(blank: boolean) {
  const stub = stubClu()
  window.clu = { ...stub.clu, windowId: WIN }
  setStateMirrorForTest(null)
  stateMirror()
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(blank) }))
  return render(<App />).container
}

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', class { observe() {} unobserve() {} disconnect() {} })
})
afterEach(() => {
  vi.unstubAllGlobals()
})

it('names itself and lists its tabs, with no favorites, switcher, Clear or private mark', () => {
  const root = mount(true)
  expect(root.querySelector('.clu-sidebar')?.getAttribute('data-mode')).toBe('blank')
  expect(root.querySelector('[data-space-header]')?.textContent).toBe('Blank Window')
  expect(root.querySelector('[data-space-header]')?.getAttribute('data-private')).toBeNull()
  expect(root.querySelector(`[data-tab-id="${TAB}"]`)).not.toBeNull()
  expect(root.querySelector('.clu-favorites')).toBeNull()
  expect(root.querySelector('[data-clear-today]')).toBeNull()
  expect(root.querySelector('.clu-space-switcher')).toBeNull()
})

it('an ordinary window with the same tab keeps Clear and the switcher', () => {
  const root = mount(false)
  expect(root.querySelector('.clu-sidebar')?.getAttribute('data-mode')).toBe('main')
  expect(root.querySelector('[data-clear-today]')).not.toBeNull()
  expect(root.querySelector('.clu-space-switcher')).not.toBeNull()
})
