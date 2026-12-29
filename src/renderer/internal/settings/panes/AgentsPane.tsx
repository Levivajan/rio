// Agents (Settings > Agents): the switch, the agents on this Mac with Rio added or taken out
// after its exact change is shown, which spaces agents may use and which use them now, reading history, and what
// agents noted about sites. The browser finds the agents and makes the change; this page only names one and answers
// with the token of the change it showed, so a file that changed since is left alone.
import { useCallback, useEffect, useState } from 'react'
import type { IpcResult } from '../../../../shared/ipc'
import type { CluState } from '../../../../shared/state'
import { agentIcon, type AgentNote, type AgentSetupChange, type AgentSetupPlan, type AgentSetupRow } from '../../../../shared/state/agent'
import { clu } from '../../../common/clu'
import { Button, Card, Row, Toggle } from '../../../common/controls'
import { invoke } from '../../../common/invoke'
import { useCluState } from '../../../common/useCluState'
import { saveError } from '../../../settings-sections/data/parts/useSetting'
import { Heading, Intro, SwitchRow } from './parts'

type Agent = CluState['agent']
const NO_ALWAYS: Agent['alwaysAllowed'] = []
const NO_SESSIONS: Agent['sessions'] = []

/** Why the browser refused, in its own words when it gave any. */
async function ask<T>(call: Promise<IpcResult<T>>): Promise<{ value: T } | { problem: string }> {
  try {
    const r = await call
    if (r.ok) return { value: r.value }
    return { problem: r.error.reason || saveError(r.error.code, r.error.code === 'not-implemented') }
  } catch {
    return { problem: 'That didn’t work. Try again.' }
  }
}

/** What the row says of Rio there. An agent that keeps its servers in two files can have Rio in one of them. */
function stateHint({ state, files }: AgentSetupRow): string | undefined {
  if (state === 'added') return 'Rio is added.'
  if (state === 'other') return files.length > 1 ? 'Set up in part, or for another copy of Rio.' : 'Set up for another copy of Rio.'
  if (state === 'unreadable') return 'Rio can’t change this file safely. Add this to it yourself:'
  return undefined
}

/** One file's change as a diff: its path, the line it starts at, then the lines that go and the lines that come. */
function Change({ change }: { change: AgentSetupChange }) {
  const lines = (text: string) => (text ? text.replace(/\n$/, '').split('\n') : [])
  return (
    <figure className="clu-sw-diff" aria-label={change.path}>
      <figcaption>{change.made ? `${change.path}, a new file` : `${change.path}, line ${change.line}`}</figcaption>
      <pre>
        {lines(change.removed).map((line, i) => (
          <del key={`-${i}`}>{line || ' '}</del>
        ))}
        {lines(change.added).map((line, i) => (
          <ins key={`+${i}`}>{line || ' '}</ins>
        ))}
      </pre>
    </figure>
  )
}

function SetupRow({ agent, blocked, reload }: { agent: AgentSetupRow; blocked: boolean; reload: () => Promise<void> }) {
  const [shown, setShown] = useState<{ add: boolean; plan: AgentSetupPlan } | null>(null)
  const [busy, setBusy] = useState(false)
  const [note, setNote] = useState<{ text: string; problem: boolean } | null>(null)
  const icon = agentIcon(agent.icon)

  const look = async (add: boolean) => {
    setBusy(true)
    setNote(null)
    const r = await ask(clu().agent.planSetup({ agentId: agent.id, add }))
    setBusy(false)
    if ('problem' in r) setNote({ text: r.problem, problem: true })
    else if (r.value.changes.length) setShown({ add, plan: r.value })
    else await reload()
  }
  const apply = async (add: boolean, token: string) => {
    setBusy(true)
    const r = await ask(clu().agent.applySetup({ agentId: agent.id, add, token }))
    setBusy(false)
    setShown(null)
    if ('problem' in r) setNote({ text: r.problem, problem: true })
    else {
      setNote(add ? { text: agent.after, problem: false } : null)
      await reload()
    }
  }

  return (
    <li className="clu-sw-agent" data-agent-app={agent.id} data-state={agent.state}>
      <Row
        label={
          <span className="clu-sw-tile-label">
            {icon ? <img className="clu-sw-agent-icon" src={icon} alt="" aria-hidden="true" /> : <span className="clu-sw-agent-icon" aria-hidden="true">{agent.name.slice(0, 1)}</span>}
            {agent.name}
          </span>
        }
        hint={stateHint(agent)}
      >
        {shown || agent.state === 'unreadable' ? null : (
          <span className="clu-sw-agent-buttons">
            {agent.state === 'added' ? null : (
              <Button disabled={busy || blocked} aria-label={agent.state === 'other' ? `Update Rio in ${agent.name}` : `Add Rio to ${agent.name}`} onClick={() => void look(true)}>
                {agent.state === 'other' ? 'Update…' : 'Add…'}
              </Button>
            )}
            {agent.state === 'absent' ? null : (
              <Button disabled={busy} aria-label={`Remove Rio from ${agent.name}`} onClick={() => void look(false)}>
                Remove…
              </Button>
            )}
          </span>
        )}
      </Row>
      {agent.state === 'unreadable' ? (
        <figure className="clu-sw-diff" aria-label={`Rio for ${agent.name}`}>
          <figcaption>{agent.files.join(', ')}</figcaption>
          <pre>{agent.manual}</pre>
        </figure>
      ) : null}
      {shown ? (
        <div role="group" aria-label={`Change for ${agent.name}`}>
          {shown.plan.changes.map((c) => (
            <Change key={c.path} change={c} />
          ))}
          <div className="clu-sw-agent-answer">
            <Button disabled={busy} onClick={() => setShown(null)}>Cancel</Button>
            <Button variant="primary" disabled={busy} onClick={() => void apply(shown.add, shown.plan.token)}>
              {shown.add ? 'Make This Change' : 'Remove Rio'}
            </Button>
          </div>
        </div>
      ) : null}
      {note ? (
        <p className={note.problem ? 'clu-settings-error' : 'clu-sw-agent-note'} role={note.problem ? 'alert' : 'status'}>
          {note.text}
        </p>
      ) : null}
    </li>
  )
}

function Setups() {
  const [found, setFound] = useState<{ agents: AgentSetupRow[]; problem: string | null } | null>(null)
  const reload = useCallback(async () => {
    const r = await ask(clu().agent.listSetups({}))
    setFound((was) => ('problem' in r ? { agents: was?.agents ?? [], problem: r.problem } : r.value))
  }, [])
  // Read again when the user comes back from an agent, which may have written its file since.
  useEffect(() => {
    void reload()
    const again = () => void reload()
    window.addEventListener('focus', again)
    return () => window.removeEventListener('focus', again)
  }, [reload])
  if (!found) return null
  return (
    <>
      <Heading>On this Mac</Heading>
      {found.problem ? <p className="clu-settings-error" role="alert">{found.problem}</p> : null}
      {found.agents.length ? (
        <ul className="clu-group clu-sw-agents" aria-label="Agents on this Mac">
          {found.agents.map((a) => (
            <SetupRow key={a.id} agent={a} blocked={found.problem !== null} reload={reload} />
          ))}
        </ul>
      ) : (
        <Card>
          <Row label="No agents found." hint="Any agent that can run an MCP server works: have it run “rio mcp”." />
        </Card>
      )}
    </>
  )
}

function SpaceRow({ id, name, allowed, hint }: { id: string; name: string; allowed: boolean; hint: string }) {
  /** On its way to the browser it shows at once; the state that follows, or the refusal, takes over. */
  const [pending, setPending] = useState<boolean | null>(null)
  const [error, setError] = useState<string | null>(null)
  const set = async (allow: boolean) => {
    setPending(allow)
    setError(null)
    const r = await ask(clu().agent.allowSpace({ spaceId: id, allow }))
    setPending(null)
    if ('problem' in r) setError(r.problem)
  }
  return (
    <Row role="listitem" label={name} hint={error ?? (hint || undefined)} hintRole={error ? 'alert' : undefined} data-space={id}>
      <Toggle label={`Agents may ask to use ${name}`} checked={pending ?? allowed} onChange={(next) => void set(next)} />
    </Row>
  )
}

/** Which agent may use which space: each space with who is in it, then the lasting permissions and the agents at work. */
function Access() {
  const order = useCluState((s) => s.spaceOrder)
  const spaces = useCluState((s) => s.spaces)
  const always = useCluState((s) => s.agent?.alwaysAllowed ?? NO_ALWAYS)
  const sessions = useCluState((s) => s.agent?.sessions ?? NO_SESSIONS)
  const [error, setError] = useState<string | null>(null)
  const spaceName = (id: string) => spaces[id]?.name ?? 'Unknown space'
  const now = sessions.filter((s) => s.endedAt === null)
  // Private spaces are out of agents' reach, so there is nothing to choose.
  const ids = [...order, ...Object.keys(spaces).filter((id) => !order.includes(id))].filter((id) => spaces[id] && !spaces[id].ephemeral)
  const names = (list: string[]) => [...new Set(list)].join(', ')
  const hint = (id: string) =>
    [
      names(always.filter((a) => a.spaceId === id).map((a) => a.name)).replace(/.+/, 'Always: $&.'),
      names(now.filter((s) => s.spaces?.includes(id)).map((s) => s.client)).replace(/.+/, 'Now: $&.')
    ].filter(Boolean).join(' ')
  const sorted = [...always].sort((a, b) => spaceName(a.spaceId).localeCompare(spaceName(b.spaceId)) || a.name.localeCompare(b.name))
  const run = async (call: Promise<IpcResult<void>>) => {
    setError(null)
    const r = await invoke(call)
    if (!r.ok) setError(saveError(r.code, r.disabled))
  }
  return (
    <>
      <Heading>Spaces agents may ask to use</Heading>
      <div className="clu-group" role="list" aria-label="Spaces agents may ask to use">
        {ids.map((id) => (
          <SpaceRow key={id} id={id} name={spaceName(id)} allowed={spaces[id]?.privacy?.allowAgents !== false} hint={hint(id)} />
        ))}
      </div>
      {sorted.length ? (
        <>
          <Heading>Always allowed</Heading>
          <div className="clu-group" role="list" aria-label="Always allowed">
            {sorted.map((row) => (
              <Row key={`${row.teamId}/${row.bundleId}/${row.spaceId}`} role="listitem" label={row.name} hint={spaceName(row.spaceId)} data-always-app={row.bundleId}>
                <Button aria-label={`Remove ${row.name} from ${spaceName(row.spaceId)}`} onClick={() => void run(clu().agent.removeAlways({ teamId: row.teamId, bundleId: row.bundleId, spaceId: row.spaceId }))}>Remove</Button>
              </Row>
            ))}
          </div>
        </>
      ) : null}
      {now.length ? (
        <>
          <Heading>Connected now</Heading>
          <div className="clu-group" role="list" aria-label="Connected now">
            {now.map((s) => (
              <Row key={s.id} role="listitem" label={s.client} hint={names((s.spaces ?? []).map(spaceName)) || 'No space yet'}>
                <Button aria-label={`Stop ${s.client}`} onClick={() => void run(clu().agent.stopSession({ sessionId: s.id }))}>Stop</Button>
              </Row>
            ))}
          </div>
        </>
      ) : null}
      {error ? <p className="clu-settings-error" role="alert">{error}</p> : null}
    </>
  )
}

function Notes() {
  const [notes, setNotes] = useState<AgentNote[]>([])
  const [error, setError] = useState<string | null>(null)
  const reload = useCallback(async () => {
    const r = await invoke(clu().agent.listNotes({}))
    if (r.ok) setNotes(r.value.notes)
  }, [])
  useEffect(() => void reload(), [reload])
  if (!notes.length) return null
  const remove = async (site: string) => {
    setError(null)
    const r = await invoke(clu().agent.deleteNote({ site }))
    if (r.ok) await reload()
    else setError(saveError(r.code, r.disabled))
  }
  return (
    <>
      <Heading>What agents noted about sites</Heading>
      <div className="clu-group" role="list" aria-label="What agents noted about sites">
        {notes.map((n) => (
          <Row key={n.site} role="listitem" label={n.site} hint={<span className="clu-sw-agent-words">{n.text}</span>}>
            <Button aria-label={`Delete the note about ${n.site}`} onClick={() => void remove(n.site)}>Delete</Button>
          </Row>
        ))}
      </div>
      {error ? <p className="clu-settings-error" role="alert">{error}</p> : null}
    </>
  )
}

export function AgentsPane() {
  return (
    <>
      <Intro>Agents work in Rio’s tabs beside you. Each asks before it uses a space, waits for you before a purchase, a sign-in or a banking page, and stops when you press Stop.</Intro>
      <Card>
        <SwitchRow settingKey="beta.agentControl" label="Let agents use Rio" />
        <SwitchRow settingKey="beta.agentHistory" label="Let agents ask to search history" note="Each agent still asks. A yes gives the history of the whole profile, with all its spaces, until Rio quits. No agent can read it while one of those spaces keeps agents out." />
      </Card>
      <Setups />
      <Access />
      <Notes />
    </>
  )
}
