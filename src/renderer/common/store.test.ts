import { describe, expect, it, vi } from 'vitest'
import { defaultState, type CluState, type StateMessage } from '../../shared/state'
import { createStateMirror } from './store'

const ID = '66666666-6666-4666-8666-666666666666'
const patch = (rev: number, value: number): StateMessage => ({
  kind: 'patch',
  rev,
  ops: [{ op: 'set', path: ['historyRevision'], value }]
})

describe('state mirror', () => {
  it('applies a snapshot, then patches in order', () => {
    const m = createStateMirror(async () => null)
    m.receive({ kind: 'snapshot', rev: 3, state: { ...defaultState(), rev: 3 } })
    m.receive({ kind: 'patch', rev: 4, ops: [{ op: 'set', path: ['historyRevision'], value: 7 }] })
    expect(m.get().historyRevision).toBe(7)
    expect(m.get().rev).toBe(4)
  })
  it('refetches with state.get on a rev gap', async () => {
    const fresh = { ...defaultState(), rev: 10, archiveRevision: 5 }
    const refetch = vi.fn(async () => fresh)
    const m = createStateMirror(refetch)
    m.receive({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1 } })
    m.receive({ kind: 'patch', rev: 5, ops: [{ op: 'set', path: ['tabs', ID], value: {} }] })
    await vi.waitFor(() => expect(m.get().archiveRevision).toBe(5))
    expect(refetch).toHaveBeenCalledTimes(1)
    expect(m.get().tabs[ID]).toBeUndefined()
  })
  it('replays the patches that came during a refetch when its reply is older', async () => {
    let reply: (s: CluState) => void = () => {}
    const m = createStateMirror(() => new Promise((resolve) => (reply = resolve)))
    m.receive({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1 } })
    m.receive(patch(4, 40))
    m.receive(patch(6, 60))
    m.receive(patch(5, 50))
    reply({ ...defaultState(), rev: 4, historyRevision: 40 })
    await vi.waitFor(() => expect(m.get().rev).toBe(6))
    expect(m.get().historyRevision).toBe(60)
    // The mirror follows on without another refetch.
    m.receive(patch(7, 70))
    expect(m.get().historyRevision).toBe(70)
  })
  it('asks once more when a refetch fails, and again at the next patch', async () => {
    const refetch = vi
      .fn<() => Promise<CluState | null>>()
      .mockRejectedValueOnce(new Error('gone'))
      .mockResolvedValueOnce(null)
      .mockResolvedValue({ ...defaultState(), rev: 8, historyRevision: 80 })
    const m = createStateMirror(refetch)
    m.receive({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1 } })
    m.receive(patch(5, 50))
    await vi.waitFor(() => expect(refetch).toHaveBeenCalledTimes(2))
    await Promise.resolve()
    expect(m.get().rev).toBe(1)
    await vi.waitFor(() => {
      m.receive(patch(8, 80))
      expect(m.get().historyRevision).toBe(80)
    })
    expect(refetch).toHaveBeenCalledTimes(3)
  })
  it('says so when the patches close the gap although the refetch failed', async () => {
    const m = createStateMirror(async () => null)
    m.receive({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1 } })
    const seen: number[] = []
    m.subscribe(() => seen.push(m.get().rev))
    m.receive(patch(3, 30))
    m.receive(patch(2, 20))
    await vi.waitFor(() => expect(m.get().rev).toBe(3))
    expect(seen).toEqual([3])
  })
})
