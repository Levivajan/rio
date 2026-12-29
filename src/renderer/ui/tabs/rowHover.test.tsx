import { act, cleanup, fireEvent, render } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { FOLDER_PEEK } from '../../../shared/tabs'
import { defaultSpaceState, defaultState, defaultTabState, defaultWindowState, type CluState, type FolderState, type OverlaySurfaceState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { folderPeekCancel } from './folderPeek'
import { hoverLeave } from './hoverCard'
import { rowHoverReset } from './rowHover'
import { SpaceTabs } from './SpaceTabs'

// A row keeps its hover while the pointer stays on it, through state publishes and a view's mouse leave.
const WIN = '00000000-0000-4000-8000-000000000001'
const SPACE = '00000000-0000-4000-8000-000000000002'
const PROFILE = '00000000-0000-4000-8000-000000000003'
const PROVIDERS = '00000000-0000-4000-8000-0000000000f1'
const OPEN = '00000000-0000-4000-8000-0000000000f2'
const IN_PROVIDERS = '00000000-0000-4000-8000-0000000000a1'
const IN_OPEN = '00000000-0000-4000-8000-0000000000a2'
const PINNED = '00000000-0000-4000-8000-0000000000a3'
const TODAY = '00000000-0000-4000-8000-0000000000a4'

const tab = (id: string, section: 'pinned' | 'today', title: string) => defaultTabState({ id, profileId: PROFILE, spaceId: SPACE, section, url: `https://example.com/${title}`, title })
const folder = (id: string, name: string, collapsed: boolean, children: string[]): FolderState => ({ id, spaceId: SPACE, name, icon: null, collapsed, children: children.map((c) => ({ kind: 'tab', id: c })) })

function state(rev: number): CluState {
  return {
    ...defaultState(),
    rev,
    spaces: {
      [SPACE]: {
        ...defaultSpaceState({ id: SPACE, name: 'Home', icon: { kind: 'letter' }, color: 'blue', profileId: PROFILE, ephemeral: false }),
        pinned: [{ kind: 'folder', id: PROVIDERS }, { kind: 'folder', id: OPEN }, { kind: 'tab', id: PINNED }],
        today: [TODAY]
      }
    },
    folders: { [PROVIDERS]: folder(PROVIDERS, 'Providers', true, [IN_PROVIDERS]), [OPEN]: folder(OPEN, 'Open', false, [IN_OPEN]) },
    tabs: { [IN_PROVIDERS]: tab(IN_PROVIDERS, 'pinned', 'a'), [IN_OPEN]: tab(IN_OPEN, 'pinned', 'b'), [PINNED]: tab(PINNED, 'pinned', 'c'), [TODAY]: tab(TODAY, 'today', 'd') },
    windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE }) }
  }
}

function mount() {
  const stub = stubClu({ 'folders.peek': () => null, 'tabs.hover': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  const view = render(
    <nav className="clu-sidebar">
      <SpaceTabs spaceId={SPACE} />
    </nav>
  )
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(1) }))
  const rows = () => [...view.container.querySelectorAll<HTMLElement>('.clu-row')]
  const folderRow = (id: string) => view.container.querySelector<HTMLElement>(`[data-folder-id="${id}"]`) as HTMLElement
  const calls = (name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)
  return { stub, rows, folderRow, calls }
}

/** The row's box, which jsdom does not lay out. */
function place(el: HTMLElement) {
  el.getBoundingClientRect = () => ({ x: 8, y: 100, left: 8, top: 100, right: 208, bottom: 138, width: 200, height: 38, toJSON: () => ({}) })
}

/** The pointer leaving `el` at x, y with nothing of the page under it (React's leave reads pointerout; jsdom has no
 *  PointerEvent, so a MouseEvent carries the point). */
function leave(el: HTMLElement, x: number, y: number) {
  act(() => {
    el.dispatchEvent(new MouseEvent('pointerout', { bubbles: true, clientX: x, clientY: y, relatedTarget: null }))
  })
}

beforeEach(() => vi.useFakeTimers())
afterEach(() => {
  rowHoverReset()
  folderPeekCancel()
  hoverLeave()
  vi.useRealTimers()
  cleanup()
})

describe('sidebar rows across state publishes', () => {
  it('keeps the same row nodes for folders, tabs in folders, pinned and Today rows through title, favicon and name patches', () => {
    const { stub, rows, folderRow } = mount()
    const before = rows()
    expect(before.length).toBeGreaterThanOrEqual(5)
    expect(folderRow(PROVIDERS)).toBeTruthy()
    act(() =>
      stub.push({
        kind: 'patch',
        rev: 2,
        ops: [
          { op: 'set', path: ['tabs', IN_OPEN, 'title'], value: 'Renamed page' },
          { op: 'set', path: ['tabs', PINNED, 'favicon'], value: 'https://example.com/favicon.ico' },
          { op: 'set', path: ['tabs', TODAY, 'loading'], value: true },
          { op: 'set', path: ['folders', PROVIDERS, 'name'], value: 'Providers 2' }
        ]
      })
    )
    act(() => stub.push({ kind: 'patch', rev: 3, ops: [{ op: 'set', path: ['windows', WIN, 'activeTabId'], value: PINNED }] }))
    const after = rows()
    expect(after).toHaveLength(before.length)
    after.forEach((el, i) => expect(el).toBe(before[i]))
    expect(folderRow(PROVIDERS).textContent).toContain('Providers 2')
  })
})

describe('row hover held while the pointer stays on the row', () => {
  it('keeps a collapsed folder hovered with its popover open through a leave whose point is still on the row', () => {
    const { folderRow, calls } = mount()
    const row = folderRow(PROVIDERS)
    place(row)
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    vi.advanceTimersByTime(FOLDER_PEEK.delayMs)
    expect(calls('folders.peek')).toEqual([expect.objectContaining({ folderId: PROVIDERS, rect: expect.any(Object) })])
    // The view lost the pointer (a native widget took it) with the pointer still at x 60, y 118.
    leave(row, 60, 118)
    vi.advanceTimersByTime(FOLDER_PEEK.closeMs * 4)
    expect(row.hasAttribute('data-hover-held')).toBe(true)
    expect(calls('folders.peek')).toHaveLength(1)
    // A publish re-renders the row; the hold stays on the same node.
    act(() => undefined)
    expect(folderRow(PROVIDERS)).toBe(row)
    // Back on the row: the hold ends with no close.
    fireEvent.pointerOver(row, { clientX: 61, clientY: 118 })
    fireEvent.pointerEnter(row, { clientX: 61, clientY: 118 })
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    vi.advanceTimersByTime(FOLDER_PEEK.closeMs * 4)
    expect(calls('folders.peek').some((p) => (p as { folderId: unknown }).folderId === null)).toBe(false)
  })

  it('closes the held folder popover once the pointer moves onto something else', () => {
    const { folderRow, calls, rows } = mount()
    const row = folderRow(PROVIDERS)
    place(row)
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    vi.advanceTimersByTime(FOLDER_PEEK.delayMs)
    leave(row, 60, 118)
    const other = rows().find((r) => r !== row) as HTMLElement
    fireEvent.pointerMove(other, { clientX: 60, clientY: 170 })
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    vi.advanceTimersByTime(FOLDER_PEEK.closeMs)
    expect(calls('folders.peek').at(-1)).toEqual({ folderId: null })
  })

  it('lets a real leave (the point off the row) go at once', () => {
    const { folderRow, calls } = mount()
    const row = folderRow(PROVIDERS)
    place(row)
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    vi.advanceTimersByTime(FOLDER_PEEK.delayMs)
    leave(row, 60, 150)
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    vi.advanceTimersByTime(FOLDER_PEEK.closeMs)
    expect(calls('folders.peek').at(-1)).toEqual({ folderId: null })
  })

  it('lets a held row go with its leave when the window goes out of sight or loses focus, so no card opens', () => {
    const { rows, calls } = mount()
    const row = rows().filter((r) => r.classList.contains('clu-tab-row')).at(-1) as HTMLElement
    place(row)
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    leave(row, 60, 118)
    expect(row.hasAttribute('data-hover-held')).toBe(true)
    // A cross-profile switch covers this window with another profile's window.
    act(() => {
      window.dispatchEvent(new Event('blur'))
    })
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    vi.advanceTimersByTime(3000)
    expect(calls('tabs.hover').some((p) => (p as { tabId: unknown }).tabId !== null)).toBe(false)

    // A leave inside the row while the window is out of sight is a real leave.
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    const visibility = vi.spyOn(document, 'visibilityState', 'get').mockReturnValue('hidden')
    leave(row, 60, 118)
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    visibility.mockRestore()
    vi.advanceTimersByTime(3000)
    expect(calls('tabs.hover').some((p) => (p as { tabId: unknown }).tabId !== null)).toBe(false)
  })

  it('holds a tab row in a folder, a pinned row and a Today row the same way, and drops the hold on a press', () => {
    const { rows } = mount()
    const tabRows = rows().filter((r) => r.classList.contains('clu-tab-row'))
    expect(tabRows.length).toBeGreaterThanOrEqual(3)
    for (const row of tabRows) {
      place(row)
      fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
      leave(row, 60, 118)
      expect(row.hasAttribute('data-hover-held')).toBe(true)
      fireEvent.pointerDown(row, { button: 2 })
      expect(row.hasAttribute('data-hover-held')).toBe(false)
    }
  })

  const surface = (surface: string, layer: OverlaySurfaceState['layer'], props: Record<string, unknown> = {}): OverlaySurfaceState => ({
    instanceId: `00000000-0000-4000-8000-0000000000${surface.length.toString().padStart(2, '0')}`,
    surface,
    layer,
    modality: layer === 'passive' ? 'passive' : 'modal',
    rect: null,
    openedFrom: null,
    focus: layer !== 'passive',
    slot: layer === 'passive' ? 0 : null,
    props
  } as OverlaySurfaceState)
  const show = (stub: ReturnType<typeof mount>['stub'], rev: number, list: OverlaySurfaceState[]) =>
    act(() => stub.push({ kind: 'patch', rev, ops: [{ op: 'set', path: ['windows', WIN, 'overlay', 'surfaces'], value: list }] }))

  it('ends the hold with the row\'s leave when the command bar opens over the window', () => {
    const { stub, rows, calls } = mount()
    const row = rows().find((r) => r.classList.contains('clu-tab-row')) as HTMLElement
    place(row)
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    vi.advanceTimersByTime(2000)
    leave(row, 60, 118)
    expect(row.hasAttribute('data-hover-held')).toBe(true)
    show(stub, 2, [surface('command', 'top')])
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    expect(calls('tabs.hover').at(-1)).toEqual({ tabId: null })
    // Closed again with the pointer over the page: nothing holds.
    show(stub, 3, [])
    expect(rows().some((r) => r.hasAttribute('data-hover-held'))).toBe(false)
  })

  it('treats an in-row leave as a real leave while the command bar or Gmail\'s message card takes the pointer', () => {
    const { stub, rows } = mount()
    const row = rows().find((r) => r.classList.contains('clu-tab-row')) as HTMLElement
    place(row)
    show(stub, 2, [surface('command', 'top')])
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    leave(row, 60, 118)
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    show(stub, 3, [surface('tab-hover', 'passive', { kind: 'mail', mailItems: [{ author: 'a', title: 't', issued: '', url: 'https://mail.example.com/' }] })])
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    leave(row, 60, 118)
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    // A title card takes no clicks: the row still holds under it.
    show(stub, 4, [surface('tab-hover', 'passive', { kind: 'title' })])
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    leave(row, 60, 118)
    expect(row.hasAttribute('data-hover-held')).toBe(true)
  })

  it('keeps the hold through the folder popover and ends it when the popover closes', () => {
    const { stub, folderRow, calls } = mount()
    const row = folderRow(PROVIDERS)
    place(row)
    fireEvent.pointerEnter(row, { clientX: 60, clientY: 118 })
    vi.advanceTimersByTime(FOLDER_PEEK.delayMs)
    show(stub, 2, [surface('folder-peek', 'passive', { folderId: PROVIDERS })])
    leave(row, 60, 118)
    expect(row.hasAttribute('data-hover-held')).toBe(true)
    show(stub, 3, [surface('folder-peek', 'passive', { folderId: PROVIDERS })])
    expect(row.hasAttribute('data-hover-held')).toBe(true)
    show(stub, 4, [])
    expect(row.hasAttribute('data-hover-held')).toBe(false)
    vi.advanceTimersByTime(FOLDER_PEEK.closeMs)
    expect(calls('folders.peek').at(-1)).toEqual({ folderId: null })
  })
})
