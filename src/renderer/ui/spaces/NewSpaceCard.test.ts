import { act, renderHook } from '@testing-library/react'
import { afterEach, describe, expect, it, vi } from 'vitest'
import { defaultState, type CluState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { CARD_MS, noteSpaces, useNewSpaceCard } from './NewSpaceCard'

describe('noteSpaces', () => {
  it('marks the spaces of the first render as old, a later one with the time it joined, and keeps gone ones', () => {
    const seen = new Map<string, number>()
    noteSpaces(seen, ['a', 'b'], 100, true)
    expect(seen.get('a')).toBe(-Infinity)
    noteSpaces(seen, ['a', 'c', 'b'], 500, false)
    expect(seen.get('c')).toBe(500)
    // A later patch keeps the first time it was seen.
    noteSpaces(seen, ['a', 'c', 'b'], 900, false)
    expect(seen.get('c')).toBe(500)
    // A space that leaves the list and comes back is not new.
    noteSpaces(seen, ['a', 'c'], 1000, false)
    noteSpaces(seen, ['a', 'c', 'b'], 1100, false)
    expect(seen.get('b')).toBe(-Infinity)
  })

  it('marks several spaces joining at once as old: a profile\'s list arriving, not Create Space', () => {
    const seen = new Map<string, number>()
    noteSpaces(seen, ['tmp'], 100, true)
    noteSpaces(seen, ['tmp', 'home', 'work'], 500, false)
    expect(seen.get('home')).toBe(-Infinity)
    expect(seen.get('work')).toBe(-Infinity)
  })
})

describe('useNewSpaceCard', () => {
  afterEach(() => vi.useRealTimers())

  function setup() {
    const stub = stubClu()
    window.clu = stub.clu
    let rev = 0
    const push = (order: string[]) =>
      act(() => stub.push({ kind: 'snapshot', rev: ++rev, state: { ...defaultState(), rev, spaceOrder: order } as CluState }))
    return push
  }

  it('treats the spaces of the first snapshot as old, though the frame first renders before it', () => {
    vi.useFakeTimers()
    const push = setup()
    const { result, rerender } = renderHook(({ active }) => useNewSpaceCard(active), { initialProps: { active: 'home' } })
    push(['home', 'work'])
    rerender({ active: 'work' })
    expect(result.current).toBe(false)
  })

  it('shows the card for a just-made space for a second only', () => {
    vi.useFakeTimers()
    const push = setup()
    const { result, rerender } = renderHook(({ active }) => useNewSpaceCard(active), { initialProps: { active: 'home' } })
    push(['home'])
    push(['home', 'work'])
    rerender({ active: 'work' })
    expect(result.current).toBe(true)
    act(() => vi.advanceTimersByTime(CARD_MS))
    expect(result.current).toBe(false)
  })

  it('ends the card when the window leaves the new space within the second, so coming back draws the space', () => {
    vi.useFakeTimers()
    const push = setup()
    const { result, rerender } = renderHook(({ active }) => useNewSpaceCard(active), { initialProps: { active: 'home' } })
    push(['home'])
    push(['home', 'work'])
    rerender({ active: 'work' })
    expect(result.current).toBe(true)
    // Ctrl+1 at once, then Ctrl+2 (or a swipe) long after.
    rerender({ active: 'home' })
    act(() => vi.advanceTimersByTime(CARD_MS * 5))
    rerender({ active: 'work' })
    expect(result.current).toBe(false)
  })
})
