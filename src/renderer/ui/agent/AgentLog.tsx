// The Library's agent log (beta.agentControl): one section per agent session this run, newest first, each action on
// a line with its outcome, and Copy for the whole session. Nothing shows with the switch off or before an agent calls.
import type { AgentSession } from '../../../shared/state/agent'
import { clu } from '../../common/clu'
import { useCluState } from '../../common/useCluState'
import { useAgentOn } from './useAgent'
import './agent.css'

const EMPTY: AgentSession[] = []

/** "5:42 PM" for an action's time. */
export function logTime(at: number): string {
  return new Date(at).toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' })
}

export function AgentLog() {
  const on = useAgentOn()
  const sessions = useCluState((s) => (on ? (s.agent?.sessions ?? EMPTY) : EMPTY))
  if (sessions.length === 0) return null
  return (
    <>
      {sessions.map((session) => (
        <section key={session.id} className="clu-archive-day clu-agent-log" aria-label={`${session.client} actions`} data-agent="log">
          <h3 className="clu-section-label clu-agent-log-head">
            <span>
              {session.client}
              {session.endedAt === null ? ', now' : ''}
            </span>
            <button type="button" className="clu-agent-log-copy" onClick={() => void clu().agent.copyLog({ sessionId: session.id })}>
              Copy
            </button>
          </h3>
          <ul className="clu-agent-log-rows">
            {session.log.length === 0 ? <li className="clu-agent-log-row">No actions yet</li> : null}
            {session.log.map((e, i) => (
              <li key={i} className="clu-agent-log-row">
                <span className="clu-agent-log-time">{logTime(e.at)}</span>
                <span className="clu-agent-log-text">
                  {e.action}
                  {e.target ? ` ${e.target}` : ''}, {e.outcome}
                </span>
              </li>
            ))}
          </ul>
        </section>
      ))}
    </>
  )
}
