import { act, cleanup, fireEvent, render } from '@testing-library/react'
import { afterEach, describe, expect, it } from 'vitest'
import { createFakeHost } from '../../common/bridge/fake'
import { FAKE_GROUPS } from '../../common/bridge/fake-groups'
import { FAKE } from '../../common/bridge/fake-seed'
import { stubClu } from '../../../test-utils/stubClu'
import { SpaceTabs } from './SpaceTabs'

function mount(patch: (s: ReturnType<ReturnType<typeof createFakeHost>['state']>) => void = () => undefined) {
  const state = structuredClone(createFakeHost(undefined, { groups: true }).state())
  patch(state)
  const stub = stubClu({ 'groups.update': () => null, 'groups.close': () => null, 'tabs.openMenu': () => ({ rename: null }) })
  window.clu = { ...stub.clu, windowId: FAKE.window }
  const view = render(
    <nav className="clu-sidebar">
      <SpaceTabs spaceId={FAKE.spaces.home} />
    </nav>
  )
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...state, rev: 1 } }))
  const q = (sel: string) => view.container.querySelector<HTMLElement>(sel)
  const calls = (name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)
  return { q, calls }
}

afterEach(cleanup)

const { trip, spec } = FAKE_GROUPS

describe('GroupRow', () => {
  it('draws an open group over its rows, one level in, and a closed one alone', () => {
    const { q } = mount()
    expect(q(`[data-group-id="${trip}"]`)?.getAttribute('aria-expanded')).toBe('true')
    expect(q(`[data-tab-id="${FAKE.tab(21)}"]`)?.getAttribute('aria-level')).toBe('2')
    expect(q(`[data-tab-id="${FAKE.tab(21)}"]`)?.dataset.inGroup).toBe('mid')
    expect(q(`[data-tab-id="${FAKE.tab(22)}"]`)?.dataset.inGroup).toBe('last')
    expect(q(`[data-tab-id="${FAKE.tab(20)}"]`)?.getAttribute('aria-level')).toBe('1')
    expect(q(`[data-group-id="${spec}"] .clu-group-count`)?.textContent).toBe('2')
    expect(q(`[data-tab-id="${FAKE.tab(10)}"]`)).toBeNull()
  })

  it('shows the active tab of a closed group', () => {
    const { q } = mount((s) => {
      const w = s.windows[FAKE.window]
      if (w) w.activeTabId = FAKE.tab(11)
    })
    expect(q(`[data-tab-id="${FAKE.tab(11)}"]`)).not.toBeNull()
    expect(q(`[data-tab-id="${FAKE.tab(10)}"]`)).toBeNull()
  })

  it('toggles on a click, closes with its button and opens its menu', () => {
    const { q, calls } = mount()
    const header = q(`[data-group-id="${trip}"]`)
    if (!header) throw new Error('no header')
    fireEvent.click(header, { detail: 1 })
    expect(calls('groups.update')).toEqual([{ groupId: trip, collapsed: true }])
    fireEvent.click(header.querySelector('[data-close="group"]') as HTMLElement, { detail: 1 })
    expect(calls('groups.close')).toEqual([{ groupId: trip }])
    fireEvent.contextMenu(header, { clientX: 5, clientY: 6 })
    expect(calls('tabs.openMenu')[0]).toMatchObject({ menu: 'group', nodeId: trip })
  })

  it('marks a tab with its container, and nothing for one that is gone', () => {
    const { q } = mount((s) => {
      const t = s.tabs[FAKE.tab(20)]
      if (t) t.containerId = '00000000-0000-4000-8000-0007000000ff'
    })
    expect(q(`[data-tab-id="${FAKE.tab(22)}"] [data-container]`)?.getAttribute('aria-label')).toBe('In container Work')
    expect(q(`[data-tab-id="${FAKE.tab(20)}"] [data-container]`)).toBeNull()
    expect(q(`[data-tab-id="${FAKE.tab(21)}"] [data-container]`)).toBeNull()
  })
})
