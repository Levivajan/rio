// Settings ▸ Advanced ▸ Sidebar: what a closed folder still shows of its tabs.
import { act, cleanup, render } from '@testing-library/react'
import { afterEach, describe, expect, it } from 'vitest'
import { defaultSpaceState, defaultState, defaultTabState, defaultWindowState, type CluState } from '../../../shared/state'
import { FOLDER_LOADED_TABS_KEY, FOLDER_SITE_ICONS_KEY } from '../../../shared/tabs'
import { stubClu } from '../../../test-utils/stubClu'
import { SpaceTabs } from './SpaceTabs'

const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-000000000002'
const OUTER = '00000000-0000-4000-8000-0000000000f1'
const INNER = '00000000-0000-4000-8000-0000000000f2'
const tid = (n: number) => `00000000-0000-4000-8000-0000000001${String(n).padStart(2, '0')}`

/** A closed folder with tabs 1, 2 (in a subfolder) and 3; 2 and 3 are loaded, 4 sits in Today. */
function mount(settings: Record<string, boolean>, activeTabId: string) {
  const stub = stubClu({})
  window.clu = { ...stub.clu, windowId: WIN }
  const view = render(<SpaceTabs spaceId={SPACE} dragEnabled={false} />)
  const state: CluState = { ...defaultState(), rev: 1 }
  Object.assign(state.settings.global, settings)
  for (const n of [1, 2, 3, 4]) {
    state.tabs[tid(n)] = { ...defaultTabState({ id: tid(n), profileId: SPACE, spaceId: SPACE, section: n === 4 ? 'today' : 'pinned', url: `https://${n}.example/` }), lifecycle: n === 1 ? 'hibernated' : 'live', favicon: `data:image/png;base64,${n}` }
  }
  state.folders = {
    [OUTER]: { id: OUTER, spaceId: SPACE, name: 'Work', icon: null, collapsed: true, children: [{ kind: 'tab', id: tid(1) }, { kind: 'folder', id: INNER }, { kind: 'tab', id: tid(3) }] },
    [INNER]: { id: INNER, spaceId: SPACE, name: 'Inner', icon: null, collapsed: false, children: [{ kind: 'tab', id: tid(2) }] }
  }
  state.spaces = { [SPACE]: { ...defaultSpaceState({ id: SPACE, name: 'S', icon: { kind: 'letter' }, color: 'blue', profileId: SPACE, ephemeral: false }), pinned: [{ kind: 'folder', id: OUTER }], today: [tid(4)] } }
  state.windows = { [WIN]: { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE }), activeTabId } }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
  const rows = [...view.container.querySelectorAll<HTMLElement>('[data-tab-id]')].map((r) => [Number(r.dataset.tabId?.slice(-2)), r.getAttribute('aria-level')])
  const icons = [...view.container.querySelectorAll<HTMLImageElement>('.clu-folder-icons img')].map((i) => i.src.slice(-1))
  return { rows, icons }
}

afterEach(cleanup)

describe('a closed folder', () => {
  it('shows only the active tab, and no icons, as it comes', () => {
    expect(mount({}, tid(1))).toEqual({ rows: [[1, '2'], [4, '1']], icons: [] })
  })

  it('lists its loaded tabs, a subfolder’s too', () => {
    expect(mount({ [FOLDER_LOADED_TABS_KEY]: true }, tid(4)).rows).toEqual([[2, '2'], [3, '2'], [4, '1']])
  })

  it('keeps the active tab in its place among them', () => {
    expect(mount({ [FOLDER_LOADED_TABS_KEY]: true }, tid(1)).rows).toEqual([[1, '2'], [2, '2'], [3, '2'], [4, '1']])
  })

  it('ends its row in its first sites’ icons', () => {
    expect(mount({ [FOLDER_SITE_ICONS_KEY]: true }, tid(4))).toEqual({ rows: [[4, '1']], icons: ['1', '2', '3'] })
  })
})
