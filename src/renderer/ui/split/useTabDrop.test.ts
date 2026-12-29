import { act, renderHook } from '@testing-library/react'
import { beforeEach, describe, expect, it } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState, type CluState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { dragBus } from '../../common/dragBus'
import { setStateMirrorForTest, stateMirror } from '../../common/store'
import { canSplit, useTabDrop } from './useTabDrop'

const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-0000000000aa'
const PROFILE = '00000000-0000-4000-8000-0000000000bb'
const [A, B, C, FAV] = ['a', 'b', 'c', 'd'].map((x) => `00000000-0000-4000-8000-00000000000${x}`) as [string, string, string, string]
const page = { x: 200, y: 0, width: 1000, height: 800 }

function world(activeTabId: string, split: boolean): CluState {
  const w = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE })
  const tab = (id: string, section: 'today' | 'favorite' = 'today') => defaultTabState({ id, profileId: PROFILE, spaceId: section === 'favorite' ? null : SPACE, section, url: 'https://example.com/', title: id })
  const pane = (tabId: string, x: number) => ({ tabId, rect: { x, y: 0, width: 495, height: 800 }, bar: { x, y: 0, width: 495, height: 0 } })
  return {
    ...defaultState(),
    rev: 1,
    tabs: { [A]: tab(A), [B]: tab(B), [C]: tab(C), [FAV]: tab(FAV, 'favorite') },
    windows: {
      [WIN]: {
        ...w,
        activeTabId,
        shell: { ...w.shell, layout: { ...w.shell.layout, pageRect: page } },
        splitView: split ? { splitId: SPACE, panes: [pane(A, 200), pane(B, 705)], dividers: [] } : null
      }
    }
  }
}

function mount(state: CluState) {
  const stub = stubClu({ 'tabs.activate': () => null, 'split.dragState': () => null, 'split.dropTab': () => ({ splitId: SPACE }) })
  window.clu = stub.clu
  setStateMirrorForTest(null)
  stateMirror()
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
  renderHook(() => useTabDrop(WIN))
  const names = (name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)
  const emit = (phase: 'start' | 'move' | 'outside' | 'end' | 'cancel', tabId: string, x: number, y: number, shownTabId: string | null) =>
    dragBus.emit({ phase, x, y, tabId, tabIds: [tabId], shownTabId })
  return { names, emit, stub }
}

// The press has already switched to the dragged tab, so its own page was the only drop target.
describe('useTabDrop', () => {
  let flush: () => Promise<void>
  beforeEach(() => {
    flush = () => act(async () => void (await Promise.resolve()))
  })

  it('shows the tab from before the press again over the page and splits with it', async () => {
    const { names, emit } = mount(world(B, false))
    emit('start', B, 50, 300, A)
    expect(names('tabs.activate')).toEqual([])
    emit('outside', B, 1190, 400, A)
    expect(names('tabs.activate')).toEqual([{ tabId: A }])
    // The hover waits for the browser to show A: before that it has no pane to draw over.
    expect(names('split.dragState')).toEqual([{ phase: 'start', tabId: B }])
    await flush()
    await flush()
    expect(names('split.dragState')).toContainEqual({ phase: 'hover', tabId: B, targetTabId: A, edge: 'right' })
    emit('end', B, 1190, 400, A)
    expect(names('split.dropTab')).toEqual([{ tabId: B, targetTabId: A, edge: 'right' }])
    expect(names('tabs.activate')).toEqual([{ tabId: A }])
  })

  it('goes back to the dragged tab when the drag leaves the page or drops nothing', () => {
    const { names, emit } = mount(world(B, false))
    emit('start', B, 50, 300, A)
    emit('outside', B, 700, 400, A)
    emit('move', B, 50, 400, A)
    expect(names('tabs.activate')).toEqual([{ tabId: A }, { tabId: B }])
    emit('outside', B, 700, 400, A)
    emit('end', B, 700, 400, A)
    expect(names('tabs.activate')).toEqual([{ tabId: A }, { tabId: B }, { tabId: A }, { tabId: B }])
    expect(names('split.dropTab')).toEqual([])
  })

  it('aims at the panes of a split on screen without switching tabs', () => {
    const { names, emit } = mount(world(A, true))
    emit('start', C, 50, 300, A)
    emit('outside', C, 1190, 400, A)
    emit('end', C, 1190, 400, A)
    expect(names('tabs.activate')).toEqual([])
    expect(names('split.dropTab')).toEqual([{ tabId: C, targetTabId: B, edge: 'right' }])
  })

  it('offers no split for a favorite, dragged or on screen', () => {
    const dragged = mount(world(FAV, false))
    dragged.emit('start', FAV, 50, 300, A)
    dragged.emit('end', FAV, 1190, 400, A)
    expect(dragged.names('split.dragState')).toEqual([])
    const s = world(B, false)
    expect(canSplit(s, WIN, FAV)).toBe(false)
    expect(canSplit(s, WIN, A)).toBe(true)
    expect(canSplit(s, WIN, null)).toBe(false)
  })
})
