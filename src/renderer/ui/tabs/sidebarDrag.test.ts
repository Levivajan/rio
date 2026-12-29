import { afterEach, describe, expect, it, vi } from 'vitest'
import { dragBus, type DragEvent, type DragPhase } from '../../common/dragBus'
import type { DraggedNode, FlatRow } from './computeDrop'
import { bulkDropIndex, createSidebarDrag, HAPTIC_FRAME_MS, spaceIconTarget, SPRING_LOAD_MS, type DragEnv } from './sidebarDrag'

const S = 'space-home'
const OTHER = 'space-other'
const SIDEBAR = { x: 0, y: 0, width: 260, height: 800 }
const row = (id: string, index: number, y: number): FlatRow => ({ kind: 'tab', id, section: 'today', spaceId: S, level: 1, path: [{ id, parentId: null, index }], rect: { x: 0, y, width: 260, height: 34 } })
const ROWS = [row('t0', 0, 100), row('t1', 1, 134), row('t2', 2, 168)]
const R0 = { x: 0, y: 100, width: 260, height: 34 }
const ICON = { x: 200, y: 770, width: 24, height: 24 }
const t0: DraggedNode = { id: 't0', kind: 'tab', section: 'today', spaceId: S, parentId: null, index: 0 }

function harness() {
  let active = S
  const clock = { now: 1000 }
  const events: DragEvent[] = []
  const offs = (['start', 'move', 'outside', 'end', 'cancel'] as DragPhase[]).map((p) => dragBus.on(p, (e) => events.push(e)))
  const env: DragEnv = {
    rows: () => ROWS,
    sidebarRect: () => SIDEBAR,
    spaceAt: (x, y) => (x >= ICON.x && x < ICON.x + ICON.width && y >= ICON.y && y < ICON.y + ICON.height ? OTHER : null),
    activeSpaceId: () => active,
    pinnedCount: () => 4,
    move: vi.fn(),
    moveTabs: vi.fn(),
    haptic: vi.fn(),
    now: () => clock.now,
    switchSpace: vi.fn((id: string) => void (active = id)),
    expandFolder: vi.fn(),
    expandGroup: vi.fn(),
    emit: (e) => dragBus.emit(e),
    setTimer: (fn, ms) => setTimeout(fn, ms),
    clearTimer: (h) => clearTimeout(h as ReturnType<typeof setTimeout>)
  }
  const drag = createSidebarDrag(env)
  return { drag, env, clock, events, phases: () => events.map((e) => e.phase), off: () => offs.forEach((o) => o()) }
}

let h: ReturnType<typeof harness> | null = null
afterEach(() => {
  h?.off()
  h = null
  vi.useRealTimers()
})

describe('sidebar drag', () => {
  it('a 3 px move stays a press; 4 px starts the drag with start then move', () => {
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(53, 110)
    expect(h.drag.get().dragging).toBe(false)
    expect(h.drag.release(53, 110)).toBe(false)
    expect(h.events).toEqual([])
    expect(h.env.move).not.toHaveBeenCalled()

    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(50, 114)
    expect(h.drag.get()).toMatchObject({ dragging: true, grabX: 50, grabY: 10 })
    expect(h.phases()).toEqual(['start', 'move'])
    expect(h.events[0]).toMatchObject({ tabId: 't0', tabIds: ['t0'], x: 50, y: 114 })
  })

  it('leaving the sidebar emits outside with the tab id and pointer position and shows no drop; a release there moves nothing', () => {
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(50, 160)
    expect(h.drag.get().drop?.target).toEqual({ section: 'today', spaceId: S, index: 1 })
    h.drag.move(400, 300)
    h.drag.move(640, 320)
    expect(h.events.filter((e) => e.phase === 'outside')).toEqual([
      { phase: 'outside', x: 400, y: 300, tabId: 't0', tabIds: ['t0'] },
      { phase: 'outside', x: 640, y: 320, tabId: 't0', tabIds: ['t0'] }
    ])
    expect(h.drag.get().drop).toBeNull()
    expect(h.drag.release(640, 320)).toBe(true)
    expect(h.env.move).not.toHaveBeenCalled()
    expect(h.phases().at(-1)).toBe('end')
    expect(h.events.at(-1)).toMatchObject({ x: 640, y: 320, tabId: 't0' })
  })

  it('Esc (cancel) emits cancel, moves nothing and ends the drag', () => {
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(50, 190)
    h.drag.cancel()
    expect(h.phases()).toEqual(['start', 'move', 'cancel'])
    expect(h.events.at(-1)).toMatchObject({ phase: 'cancel', tabId: 't0', x: 50, y: 190 })
    expect(h.drag.get().dragging).toBe(false)
    expect(h.drag.release(50, 190)).toBe(false)
    expect(h.env.move).not.toHaveBeenCalled()
  })

  it('a release inside the sidebar moves to the computed target', () => {
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(50, 190)
    h.drag.release(50, 195)
    expect(h.env.move).toHaveBeenCalledWith('t0', { section: 'today', spaceId: S, index: 2 }, false)
  })

  it('resting 500 ms on another space icon switches the sidebar; leaving earlier does not', () => {
    vi.useFakeTimers()
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(205, 775)
    expect(h.drag.get().spaceHover).toBe(OTHER)
    vi.advanceTimersByTime(SPRING_LOAD_MS - 50)
    h.drag.move(50, 150)
    vi.advanceTimersByTime(SPRING_LOAD_MS)
    expect(h.env.switchSpace).not.toHaveBeenCalled()
    h.drag.move(206, 776)
    h.drag.move(207, 777)
    vi.advanceTimersByTime(SPRING_LOAD_MS)
    expect(h.env.switchSpace).toHaveBeenCalledWith(OTHER)
    expect(h.env.switchSpace).toHaveBeenCalledTimes(1)
  })

  it('a release on a space icon puts a Today row at the top of Today and anchored rows at the end of pinned', () => {
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(205, 775)
    h.drag.release(205, 775)
    expect(h.env.move).toHaveBeenCalledWith('t0', { section: 'today', spaceId: OTHER, index: 0 }, true)
    expect(spaceIconTarget({ ...t0, section: 'pinned' }, OTHER, 4)).toEqual({ section: 'pinned', spaceId: OTHER, parentId: null, index: 4 })
    expect(spaceIconTarget({ ...t0, section: 'favorite', spaceId: null }, OTHER, 0)).toEqual({ section: 'pinned', spaceId: OTHER, parentId: null, index: 0 })
    expect(spaceIconTarget({ ...t0, kind: 'folder', section: 'pinned' }, OTHER, 2)).toEqual({ section: 'pinned', spaceId: OTHER, parentId: null, index: 2 })
  })

  it('resting 500 ms in the middle of a collapsed folder expands it', () => {
    vi.useFakeTimers()
    h = harness()
    const folder: FlatRow = { kind: 'folder', id: 'F', section: 'pinned', spaceId: S, level: 1, path: [{ id: 'F', parentId: null, index: 0 }], rect: { x: 0, y: 40, width: 260, height: 34 }, expanded: false, childCount: 2 }
    h.env.rows = () => [folder, ...ROWS]
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(50, 57)
    expect(h.drag.get().drop?.target).toEqual({ section: 'pinned', spaceId: S, parentId: 'F', index: 2 })
    vi.advanceTimersByTime(SPRING_LOAD_MS)
    expect(h.env.expandFolder).toHaveBeenCalledWith('F')
  })

  it('a press on a selected row carries every selected id on the bus and drops them together', () => {
    h = harness()
    h.drag.press(t0, ['t0', 't2'], 50, 110, R0)
    h.drag.move(50, 190)
    expect(h.events[0]).toMatchObject({ phase: 'start', tabId: 't0', tabIds: ['t0', 't2'] })
    h.drag.release(50, 195)
    expect(h.env.moveTabs).toHaveBeenCalledWith(['t0', 't2'], 't0', { section: 'today', spaceId: S, index: 2 }, false)
    expect(h.env.move).not.toHaveBeenCalled()
  })

  it('ticks the trackpad once each time the drop enters a new slot, never for a no-op or the same slot again', () => {
    const run = harness()
    h = run
    const ticks = () => vi.mocked(run.env.haptic).mock.calls.length
    const at = (y: number) => {
      run.clock.now += 20
      run.drag.move(50, y)
    }
    h.drag.press(t0, ['t0'], 50, 110, R0)
    // Over its own row and before t1: the row stays where it is.
    at(114)
    at(125)
    at(140)
    expect(h.drag.get().drop).toBeNull()
    expect(ticks()).toBe(0)
    // After t1 is slot 1; before t2 is the same slot.
    at(160)
    expect(ticks()).toBe(1)
    at(162)
    at(170)
    expect(h.drag.get().drop?.target).toEqual({ section: 'today', spaceId: S, index: 1 })
    expect(ticks()).toBe(1)
    at(190)
    expect(ticks()).toBe(2)
    at(160)
    expect(ticks()).toBe(3)
    // Back over its own place and out again: a new slot ticks again.
    at(114)
    at(160)
    expect(ticks()).toBe(4)
    // The drop lands where the last tick was, so it does not tick again.
    h.drag.release(50, 161)
    expect(ticks()).toBe(4)
    expect(h.env.move).toHaveBeenCalledWith('t0', { section: 'today', spaceId: S, index: 1 }, false)
  })

  it('ticks at most once a frame; a drop on the slot that skipped its tick ticks then', () => {
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(50, 160)
    h.clock.now += HAPTIC_FRAME_MS - 1
    h.drag.move(50, 190)
    expect(h.drag.get().drop?.target).toEqual({ section: 'today', spaceId: S, index: 2 })
    expect(h.env.haptic).toHaveBeenCalledTimes(1)
    // Still inside that frame: the drop does not tick either.
    h.drag.release(50, 190)
    expect(h.env.move).toHaveBeenLastCalledWith('t0', { section: 'today', spaceId: S, index: 2 }, false)

    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.clock.now += HAPTIC_FRAME_MS
    h.drag.move(50, 160)
    h.clock.now += 1
    h.drag.move(50, 190)
    h.clock.now += HAPTIC_FRAME_MS
    h.drag.release(50, 191)
    expect(h.env.haptic).toHaveBeenCalledTimes(2)
    expect(h.env.move).toHaveBeenLastCalledWith('t0', { section: 'today', spaceId: S, index: 2 }, true)
  })

  it('a slot the frame cap skipped ticks once the frame has passed if the drop stays in it', () => {
    vi.useFakeTimers()
    h = harness()
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.drag.move(50, 160)
    h.clock.now += 8
    h.drag.move(50, 190)
    expect(h.env.haptic).toHaveBeenCalledTimes(1)
    h.clock.now += HAPTIC_FRAME_MS - 8
    vi.advanceTimersByTime(HAPTIC_FRAME_MS - 8)
    expect(h.env.haptic).toHaveBeenCalledTimes(2)
    // It counts as ticked, so the drop on it does not tick again.
    h.drag.release(50, 191)
    expect(h.env.move).toHaveBeenLastCalledWith('t0', { section: 'today', spaceId: S, index: 2 }, false)

    // Moved on before the frame passed: the skipped slot never ticks late.
    h.drag.press(t0, ['t0'], 50, 110, R0)
    h.clock.now += HAPTIC_FRAME_MS
    h.drag.move(50, 160)
    h.clock.now += 4
    h.drag.move(50, 190)
    h.clock.now += 4
    h.drag.move(50, 114)
    vi.advanceTimersByTime(HAPTIC_FRAME_MS)
    expect(h.env.haptic).toHaveBeenCalledTimes(3)
    h.drag.cancel()
  })

  it('a favorite tile drag ticks for each new tile slot', () => {
    h = harness()
    const tile = (id: string, index: number, x: number): FlatRow => ({ kind: 'favorite', id, index, rect: { x, y: 20, width: 60, height: 40 } })
    h.env.rows = () => [tile('f0', 0, 0), tile('f1', 1, 60), tile('f2', 2, 120), ...ROWS]
    const f0: DraggedNode = { id: 'f0', kind: 'tab', section: 'favorite', spaceId: null, parentId: null, index: 0 }
    h.drag.press(f0, ['f0'], 30, 40, { x: 0, y: 20, width: 60, height: 40 })
    h.drag.move(30, 45)
    h.drag.move(70, 40)
    expect(h.env.haptic).not.toHaveBeenCalled()
    h.clock.now += HAPTIC_FRAME_MS
    h.drag.move(110, 40)
    expect(h.drag.get().drop?.target).toEqual({ section: 'favorite', index: 1 })
    h.clock.now += HAPTIC_FRAME_MS
    h.drag.move(170, 40)
    expect(h.drag.get().drop?.target).toEqual({ section: 'favorite', index: 2 })
    // Into Today: a new section is a new slot.
    h.clock.now += HAPTIC_FRAME_MS
    h.drag.move(50, 110)
    expect(h.drag.get().drop?.target).toEqual({ section: 'today', spaceId: S, index: 0 })
    expect(h.env.haptic).toHaveBeenCalledTimes(3)
  })
})

describe('bulkDropIndex', () => {
  const L = ['a', 'b', 'c', 'd', 'e']
  it('keeps the row the pressed one would land before, counted without every moved tab', () => {
    // b pressed, b and d selected; the slot before e (index 3 without b) is index 2 without b and d.
    expect(bulkDropIndex(L, 'b', ['b', 'd'], 3)).toBe(2)
    // The slot before d skips d, which moves too, and lands before e.
    expect(bulkDropIndex(L, 'b', ['b', 'd'], 2)).toBe(2)
    expect(bulkDropIndex(L, 'b', ['b', 'd'], 0)).toBe(0)
    expect(bulkDropIndex(L, 'b', ['b', 'd'], 4)).toBe(3)
  })
  it('counts another list as it is, and an index past the end appends', () => {
    expect(bulkDropIndex(['x', 'y'], 'b', ['b', 'd'], 1)).toBe(1)
    expect(bulkDropIndex([], 'b', ['b', 'd'], 0)).toBe(0)
    expect(bulkDropIndex(['x'], 'b', ['b'], 9)).toBe(1)
  })
})

describe('tab groups', () => {
  it('expands a collapsed group after 500 ms over its header', () => {
    vi.useFakeTimers()
    h = harness()
    const span = { id: 'g', first: 1, count: 2 }
    h.env.rows = () => [row('t0', 0, 100), { kind: 'group', id: 'g', section: 'today', spaceId: S, level: 1, path: [{ id: 't1', parentId: null, index: 1 }], rect: { x: 0, y: 134, width: 260, height: 34 }, expanded: false, group: span }]
    h.drag.press(t0, ['t0'], 10, 110, R0)
    h.drag.move(10, 151)
    vi.advanceTimersByTime(SPRING_LOAD_MS)
    expect(h.env.expandGroup).toHaveBeenCalledWith('g')
    expect(h.env.expandFolder).not.toHaveBeenCalled()
  })

  it('puts a Today group dropped on a space icon at the top of its Today', () => {
    expect(spaceIconTarget({ ...t0, id: 'g', kind: 'group', count: 3 }, OTHER, 4)).toEqual({ section: 'today', spaceId: OTHER, index: 0 })
  })
})
