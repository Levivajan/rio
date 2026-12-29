// Ask this page (beta.askOnPage): the row under the find bar asks, answers and shows the sentence on the page.
import { act, fireEvent, render, screen, waitFor } from '@testing-library/react'
import { afterEach, describe, expect, it } from 'vitest'
import type { OverlaySurfaceState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { AskPage, ASK_ROW_WIDTH } from './AskPage'

const instance = (props: unknown): OverlaySurfaceState =>
  ({ instanceId: '00000000-0000-4000-8000-0000000000e1', surface: 'ask-page', layer: 'passive', modality: 'passive', focus: false, slot: 2, openedFrom: null, rect: { x: 700, y: 54, width: 330, height: 150 }, props }) as unknown as OverlaySurfaceState

function setup(answer: unknown, props: unknown = { question: 'can I get a refund on annual' }) {
  const stub = stubClu({ 'command.askPage': () => answer, 'command.showOnPage': () => null, 'overlay.close': () => null })
  window.clu = { ...stub.clu, layer: 'passive', slot: 2 }
  const view = render(<AskPage instance={instance(props)} windowId="00000000-0000-4000-8000-000000000001" />)
  const rerender = (next: unknown) => view.rerender(<AskPage instance={instance(next)} windowId="00000000-0000-4000-8000-000000000001" />)
  return Object.assign(stub.calls, { rerender })
}

afterEach(() => {
  document.body.innerHTML = ''
})

describe('AskPage', () => {
  it('fills its passive view without taking focus from the find bar, and offers the question', () => {
    setup({ status: 'answer', text: 'Yes.', quote: '' })
    const card = screen.getByRole('dialog', { name: 'Ask this page' })
    expect(card.style.left).toBe('0px')
    expect(card.style.top).toBe('0px')
    expect(card.style.width).toBe(`${ASK_ROW_WIDTH}px`)
    expect(card.contains(document.activeElement)).toBe(false)
    expect(card.textContent).toContain('can I get a refund on annual')
  })

  it('asks when Return in the find bar bumps go, and says so when the question failed', async () => {
    const calls = setup({ status: 'failed' })
    expect(calls.some((c) => c.name === 'command.askPage')).toBe(false)
    act(() => calls.rerender({ question: 'can I get a refund on annual', go: 1 }))
    expect(calls.filter((c) => c.name === 'command.askPage')).toHaveLength(1)
    await waitFor(() => expect(screen.getByRole('status').textContent).toContain('Couldn’t answer this one.'))
    expect(calls.some((c) => c.name === 'overlay.close')).toBe(false)
  })

  it('asks on Return, answers, and Show on page finds the quote and closes', async () => {
    const calls = setup({ status: 'answer', text: 'Yes, pro rata within 30 days.', quote: 'refunded pro rata within 30 days' })
    fireEvent.keyDown(screen.getByRole('dialog'), { key: 'Enter' })
    expect(calls.find((c) => c.name === 'command.askPage')?.payload).toEqual({ question: 'can I get a refund on annual' })
    await waitFor(() => expect(screen.getByRole('status').textContent).toContain('Yes, pro rata within 30 days.'))
    act(() => screen.getByRole('button', { name: 'Show on page ↓' }).click())
    expect(calls.find((c) => c.name === 'command.showOnPage')?.payload).toEqual({ quote: 'refunded pro rata within 30 days' })
    expect(calls.some((c) => c.name === 'overlay.close')).toBe(true)
  })

  it('closes without a model, and renders nothing for a junk question', async () => {
    const calls = setup({ status: 'no-model' })
    act(() => screen.getByRole('button').click())
    await waitFor(() => expect(calls.some((c) => c.name === 'overlay.close')).toBe(true))
    document.body.innerHTML = ''
    setup({ status: 'no-model' }, { question: 42 })
    expect(screen.queryByRole('dialog')).toBeNull()
  })
})
