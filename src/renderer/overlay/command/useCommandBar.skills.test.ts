// Skills in the command bar (beta.skills) in the bar's state.
import { act, renderHook, waitFor } from '@testing-library/react'
import { describe, expect, it, vi } from 'vitest'
import type { Json } from '../../../shared/types'
import { NEW_SKILL_KEY, skillRows } from './skills'
import { barState, callsOf, installBar, SESSION, WIN } from './testing'
import { useCommandBar, type KeyLike } from './useCommandBar'

const key = (k: string, mods: Partial<KeyLike> = {}) => ({ key: k, preventDefault: vi.fn(), ...mods })
const typed = { insertedAtEnd: true, composing: false }

function setup(global: Record<string, Json>, skill: (payload: unknown) => unknown = () => ({ status: 'answer', text: 'Three points.' })) {
  const stub = installBar({ skill })
  const hook = renderHook(() => useCommandBar(WIN))
  const state = barState()
  state.settings.global = { ...state.settings.global, ...global }
  stub.push(state)
  return { ...stub, bar: () => hook.result.current }
}

describe('skillRows', () => {
  it('lists the skills and New Skill after a slash, and nothing without one or with the switch off', () => {
    expect(skillRows('/', true, 'Claude')?.map((r) => r.title)).toEqual(['Summarize page', 'Extract emails and names', 'Translate selection', 'Turn into a checklist', 'New Skill…'])
    expect(skillRows('/sum', true, 'Claude')?.map((r) => r.key)).toEqual(['skill:summarize', NEW_SKILL_KEY])
    expect(skillRows('summarize', true, 'Claude')).toBeNull()
    expect(skillRows('/', false, 'Claude')).toBeNull()
  })

  it('offers to run typed text that names no skill', () => {
    const rows = skillRows('/list the prices', true, 'ChatGPT') ?? []
    expect(rows).toHaveLength(1)
    expect(rows[0]).toMatchObject({ key: NEW_SKILL_KEY, title: 'Run “list the prices”', skill: { id: 'custom', prompt: 'list the prices' } })
  })
})

describe('useCommandBar: skills', () => {
  it('shows nothing new with beta.skills off: a slash is plain text', () => {
    const { bar } = setup({})
    act(() => bar().input('/', typed))
    expect(bar().rows.some((r) => r.group === 'skills')).toBe(false)
  })

  it('runs a skill on the page and shows the on-device answer in the bar; Esc goes back to the list', async () => {
    const { bar, calls } = setup({ 'beta.skills': true })
    act(() => bar().input('/', typed))
    expect(bar().rows.every((r) => r.group === 'skills')).toBe(true)
    act(() => bar().keyDown(key('Enter')))
    expect(callsOf(calls, 'command.runSkill').at(-1)).toMatchObject({ sessionId: SESSION, skillId: 'summarize' })
    await waitFor(() => expect(bar().skillAnswer).toMatchObject({ title: 'Summarize page', text: 'Three points.', busy: false }))
    act(() => bar().keyDown(key('Escape')))
    expect(bar().skillAnswer).toBeNull()
    expect(bar().closing).toBe(false)
  })

  it('offers a long page to the Ask assistant and sends it only on Return', async () => {
    const { bar, calls } = setup({ 'beta.skills': true, 'ai.askAssistant': 'claude' }, () => ({ status: 'handoff', text: 'Ana Silva ana@example.test' }))
    act(() => bar().input('/extract', typed))
    act(() => bar().run(0))
    await waitFor(() => expect(bar().skillAnswer?.text).toMatch(/too long to read on this Mac\. Press Return to send its text to Claude/))
    expect(callsOf(calls, 'command.execute')).toHaveLength(0)
    act(() => bar().keyDown(key('Enter')))
    expect(callsOf(calls, 'command.execute')).toHaveLength(1)
    const sent = callsOf(calls, 'command.execute')[0] as { result: { kind: string; url: string }; disposition: string }
    expect(sent.disposition).toBe('new-tab')
    expect(sent.result.kind).toBe('navigate')
    const q = new URL(sent.result.url).searchParams.get('q') ?? ''
    expect(q.startsWith('List every person name and email address on this page, one per line.\n\n')).toBe(true)
    expect(q).toContain('ana@example.test')
    expect(bar().skillAnswer).toBeNull()
  })

  it('never hands off without the model: the bar says the model is missing, or that this run failed', async () => {
    let status = 'no-model'
    const { bar, calls } = setup({ 'beta.skills': true }, () => ({ status }))
    act(() => bar().input('/sum', typed))
    act(() => bar().run(0))
    await waitFor(() => expect(bar().skillAnswer?.text).toMatch(/Apple Intelligence/))
    status = 'failed'
    act(() => bar().run(0))
    await waitFor(() => expect(bar().skillAnswer?.text).toMatch(/Couldn’t answer/))
    expect(callsOf(calls, 'command.execute')).toHaveLength(0)
  })

  it('drops a reply that comes back after Esc or typing, and ignores Return while reading', async () => {
    let answer: (v: unknown) => void = () => undefined
    const { bar, calls } = setup({ 'beta.skills': true }, () => new Promise((resolve) => (answer = resolve)))
    act(() => bar().input('/extract', typed))
    act(() => bar().run(0))
    expect(bar().skillAnswer?.busy).toBe(true)
    act(() => bar().keyDown(key('Enter')))
    expect(callsOf(calls, 'command.runSkill')).toHaveLength(1)
    act(() => bar().keyDown(key('Escape')))
    expect(bar().skillAnswer).toBeNull()
    await act(async () => answer({ status: 'handoff', text: 'Ana Silva ana@example.test' }))
    expect(bar().skillAnswer).toBeNull()
    act(() => bar().run(0))
    act(() => bar().input('/extract n', typed))
    await act(async () => answer({ status: 'answer', text: 'Ana Silva' }))
    expect(bar().skillAnswer).toBeNull()
    expect(callsOf(calls, 'command.execute')).toHaveLength(0)
  })

  it('says so when there is nothing to read, and explains New Skill without a prompt', async () => {
    const { bar, calls } = setup({ 'beta.skills': true }, () => ({ status: 'empty' }))
    act(() => bar().input('/translate', typed))
    act(() => bar().run(0))
    await waitFor(() => expect(bar().skillAnswer?.text).toBe('Select some text on the page first.'))
    act(() => bar().input('/', typed))
    expect(bar().skillAnswer).toBeNull()
    const at = bar().rows.findIndex((r) => r.key === NEW_SKILL_KEY)
    const before = callsOf(calls, 'command.runSkill').length
    act(() => bar().run(at))
    expect(bar().skillAnswer?.text).toMatch(/after the slash/)
    expect(callsOf(calls, 'command.runSkill')).toHaveLength(before)
  })
})
