// Settings > Agents: an agent's file changes only after its exact change was shown, with the token of that change; and
// which agent may use which space, its notes on sites, and the reasons Rio gives when it won't.
import { act, fireEvent, render, screen, within } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { defaultSpaceState, defaultState, type CluState } from '../../../../shared/state'
import type { AgentSetupRow } from '../../../../shared/state/agent'
import { DEFAULT_SPACE_PRIVACY } from '../../../../shared/state/spaces'
import { stubClu } from '../../../../test-utils/stubClu'
import { AgentsPane } from './AgentsPane'

const HOME = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd'
const WORK = 'eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee'
const HIDDEN = 'ffffffff-ffff-4fff-8fff-ffffffffffff'
const PROFILE = 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa'
const SESSION = '00000000-0000-4000-8000-0000000000e1'

const row = (over: Partial<AgentSetupRow>): AgentSetupRow => ({ id: 'codex', name: 'Codex', state: 'absent', files: ['~/.codex/config.toml'], after: 'New Codex sessions can use Rio.', manual: '', icon: '', ...over })
const flush = () => act(async () => void (await new Promise((r) => setTimeout(r, 0))))

async function mount(opts: { agents?: AgentSetupRow[]; problem?: string | null; over?: Record<string, (p: unknown) => unknown>; agent?: Partial<CluState['agent']>; reject?: { verb: string; reason: string } } = {}) {
  let agents = opts.agents ?? [row({})]
  const stub = stubClu({
    'agent.listSetups': () => ({ agents, problem: opts.problem ?? null }),
    'agent.planSetup': () => ({ changes: [{ path: '~/.codex/config.toml', made: false, line: 7, removed: '', added: '[mcp_servers.rio]\ncommand = "/Applications/Rio.app/Contents/Helpers/rio"\n' }], token: 'abc' }),
    'agent.applySetup': (p) => {
      agents = agents.map((a) => ({ ...a, state: (p as { add: boolean }).add ? 'added' : 'absent' }))
      return null
    },
    'agent.allowSpace': () => null,
    'agent.stopSession': () => null,
    'agent.listNotes': () => ({ notes: [] }),
    'agent.deleteNote': () => null,
    ...opts.over
  })
  if (opts.reject) {
    const { verb, reason } = opts.reject
    ;(stub.clu.agent as unknown as Record<string, unknown>)[verb] = async () => ({ ok: false, error: { code: 'rejected', reason } })
  }
  window.clu = stub.clu
  const base = defaultState()
  const space = (id: string, name: string, ephemeral = false) => defaultSpaceState({ id, name, icon: { kind: 'letter' }, color: 'blue', profileId: PROFILE, ephemeral })
  render(<AgentsPane />)
  act(() =>
    stub.push({
      kind: 'snapshot',
      rev: 1,
      state: {
        ...base,
        rev: 1,
        spaceOrder: [HOME, WORK, HIDDEN],
        spaces: { [HOME]: space(HOME, 'Home'), [WORK]: { ...space(WORK, 'Work'), privacy: { ...DEFAULT_SPACE_PRIVACY, allowAgents: false } }, [HIDDEN]: space(HIDDEN, 'Private', true) },
        agent: { ...base.agent, ...opts.agent }
      }
    })
  )
  await flush()
  return stub
}
const payloads = (stub: { calls: { name: string; payload: unknown }[] }, name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)

describe('AgentsPane', () => {
  it('shows the exact change first, and makes it only on the second click, with its token', async () => {
    const stub = await mount()
    fireEvent.click(screen.getByRole('button', { name: 'Add Rio to Codex' }))
    await flush()
    expect(payloads(stub, 'agent.applySetup')).toEqual([])
    const change = screen.getByRole('figure', { name: '~/.codex/config.toml' })
    expect(within(change).getByText('~/.codex/config.toml, line 7')).toBeInTheDocument()
    expect([...change.querySelectorAll('ins')].map((e) => e.textContent)).toEqual(['[mcp_servers.rio]', 'command = "/Applications/Rio.app/Contents/Helpers/rio"'])
    expect(change.querySelector('del')).toBeNull()
    fireEvent.click(screen.getByRole('button', { name: 'Make This Change' }))
    await flush()
    expect(payloads(stub, 'agent.applySetup')).toEqual([{ agentId: 'codex', add: true, token: 'abc' }])
    expect(screen.getByRole('status')).toHaveTextContent('New Codex sessions can use Rio.')
    expect(screen.getByRole('button', { name: 'Remove Rio from Codex' })).toBeInTheDocument()
    expect(screen.queryByRole('button', { name: 'Add Rio to Codex' })).toBeNull()
  })

  it('Cancel changes nothing', async () => {
    const stub = await mount()
    fireEvent.click(screen.getByRole('button', { name: 'Add Rio to Codex' }))
    await flush()
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }))
    expect(screen.queryByRole('figure')).toBeNull()
    expect(payloads(stub, 'agent.applySetup')).toEqual([])
  })

  it('takes Rio out the same way', async () => {
    const stub = await mount({ agents: [row({ state: 'added' })], over: { 'agent.planSetup': () => ({ changes: [{ path: '~/.codex/config.toml', made: false, line: 7, removed: '[mcp_servers.rio]\n', added: '' }], token: 'def' }) } })
    fireEvent.click(screen.getByRole('button', { name: 'Remove Rio from Codex' }))
    await flush()
    expect(document.querySelector('del')?.textContent).toBe('[mcp_servers.rio]')
    fireEvent.click(screen.getByRole('button', { name: 'Remove Rio' }))
    await flush()
    expect(payloads(stub, 'agent.planSetup')).toEqual([{ agentId: 'codex', add: false }])
    expect(payloads(stub, 'agent.applySetup')).toEqual([{ agentId: 'codex', add: false, token: 'def' }])
    expect(screen.getByRole('button', { name: 'Add Rio to Codex' })).toBeInTheDocument()
  })

  it('says why when the file changed since it was shown', async () => {
    await mount({ reject: { verb: 'applySetup', reason: 'The file changed since you looked. Look again.' } })
    fireEvent.click(screen.getByRole('button', { name: 'Add Rio to Codex' }))
    await flush()
    fireEvent.click(screen.getByRole('button', { name: 'Make This Change' }))
    await flush()
    expect(screen.getByRole('alert')).toHaveTextContent('The file changed since you looked. Look again.')
    expect(screen.getByRole('button', { name: 'Add Rio to Codex' })).toBeInTheDocument()
  })

  it('offers no button for a file it leaves alone, and shows what to add by hand', async () => {
    await mount({ agents: [row({ state: 'unreadable', manual: '[mcp_servers.rio]\n' })] })
    expect(screen.queryByRole('button', { name: /Rio (to|from|in) Codex/ })).toBeNull()
    expect(within(screen.getByRole('figure', { name: 'Rio for Codex' })).getByText('[mcp_servers.rio]')).toBeInTheDocument()
  })

  it('names an older copy, and holds Add back where Rio runs from a disk image', async () => {
    await mount({ agents: [row({ state: 'other' })], problem: 'Move Rio to your Applications folder first.' })
    expect(screen.getByRole('alert')).toHaveTextContent('Move Rio to your Applications folder first.')
    expect(screen.getByRole('button', { name: 'Update Rio in Codex' })).toBeDisabled()
    expect(screen.getByRole('button', { name: 'Remove Rio from Codex' })).toBeEnabled()
    expect(screen.getByText('Set up for another copy of Rio.')).toBeInTheDocument()
  })

  it('says so when only one of an agent\'s two files has Rio', async () => {
    await mount({ agents: [row({ id: 'conductor', name: 'Conductor', state: 'other', files: ['~/.claude.json', '~/.codex/config.toml'] })] })
    expect(screen.getByText('Set up in part, or for another copy of Rio.')).toBeInTheDocument()
  })

  it('shows who may use which space, with a switch per space and no private one', async () => {
    const stub = await mount({
      agent: {
        alwaysAllowed: [{ teamId: 'Q6L2SF6YDW', bundleId: 'com.anthropic.claudefordesktop', name: 'Claude', spaceId: HOME }],
        sessions: [
          { id: SESSION, client: 'Codex', startedAt: 1, endedAt: null, spaces: [HOME], log: [] },
          { id: HIDDEN, client: 'Cursor', startedAt: 1, endedAt: 2, spaces: [], log: [] }
        ]
      }
    })
    const list = screen.getByRole('list', { name: 'Spaces agents may ask to use' })
    expect(within(list).getAllByRole('listitem').map((r) => r.textContent)).toEqual(['HomeAlways: Claude. Now: Codex.', 'Work'])
    expect(within(list).getAllByRole('switch').map((s) => s.getAttribute('aria-checked'))).toEqual(['true', 'false'])
    fireEvent.click(within(list).getByRole('switch', { name: 'Agents may ask to use Home' }))
    await flush()
    expect(payloads(stub, 'agent.allowSpace')).toEqual([{ spaceId: HOME, allow: false }])
    const now = screen.getByRole('list', { name: 'Connected now' })
    expect(within(now).getAllByRole('listitem').map((r) => r.textContent)).toEqual(['CodexHomeStop'])
    fireEvent.click(within(now).getByRole('button', { name: 'Stop Codex' }))
    await flush()
    expect(payloads(stub, 'agent.stopSession')).toEqual([{ sessionId: SESSION }])
  })

  it('lists what agents noted, as text, and deletes one', async () => {
    let notes = [{ site: 'docs.example', text: '<b>Search</b> opens with a slash', at: 1 }]
    const stub = await mount({ over: { 'agent.listNotes': () => ({ notes }), 'agent.deleteNote': () => ((notes = []), null) } })
    expect(screen.getByText('<b>Search</b> opens with a slash')).toBeInTheDocument()
    fireEvent.click(screen.getByRole('button', { name: 'Delete the note about docs.example' }))
    await flush()
    expect(payloads(stub, 'agent.deleteNote')).toEqual([{ site: 'docs.example' }])
    expect(screen.queryByRole('heading', { name: 'What agents noted about sites' })).toBeNull()
  })

  it('keeps history behind its own switch, off', async () => {
    await mount()
    expect(screen.getByRole('switch', { name: 'Let agents ask to search history' })).toHaveAttribute('aria-checked', 'false')
    expect(screen.getByText(/the history of the whole profile, with all its spaces/)).toBeInTheDocument()
  })
})
