// The approval sheet at the bottom of the sidebar: "<client> wants to use <Space>", Don't Allow / Allow, remembered
// for that program and space until Rio quits, and Always allow for a verified app
//. Above it, the pause card when an agent waits before a purchase, sign-in or bank: the active tab's, or
// else a background tab's with Show. Above both, one card per agent at work: what it does, on which tab, and Stop. All
// of it renders in the Library too; a hidden sidebar slides out for a request or a pause, never for work going on.
import { useEffect, useState } from 'react'
import { clu } from '../../common/clu'
import { useCluState, useWindowId } from '../../common/useCluState'
import { agentIcon } from '../../../shared/state/agent'
import type { AgentHold, AgentRequest, AgentWorking } from '../../../shared/state/agent'
import { rowView } from '../tabs/rowModel'
import { actionLine, fromLine, pauseLine, requestLine, useAgentHold, useAgentRequest, useAgentsWorking, usePausedTab, type ShownPause } from './useAgent'
import './agent.css'

export function AgentSheet({ reveal = false }: { reveal?: boolean }) {
  const request = useAgentRequest()
  const windowId = useWindowId() ?? ''
  const activeTabId = useCluState((s) => s.windows[windowId]?.activeTabId ?? null)
  const working = useAgentsWorking()
  const shown = usePausedTab(activeTabId)
  const hold = useAgentHold(shown?.tabId ?? null)
  const hidden = useCluState((s) => {
    const shell = s.windows[windowId]?.shell
    return !!shell && (shell.sidebar.hidden || shell.focusMode)
  })
  const asking = request?.id ?? (shown ? `${shown.tabId}:${shown.pauseId}` : null)
  useEffect(() => {
    if (reveal && hidden && asking) void clu().shell.setSidebarPeek({ open: true })
  }, [reveal, hidden, asking])
  return (
    <>
      {working.map((w) => (
        <WorkingCard key={w.sessionId} work={w} active={w.tabId === activeTabId} />
      ))}
      {hold && shown ? (
        <PauseCard key={`${shown.tabId}:${shown.pauseId}`} hold={hold} shown={shown} active={shown.tabId === activeTabId} />
      ) : null}
      {request ? (
        <div className="clu-agent-sheet" role="alertdialog" aria-label={requestLine(request)} data-agent="request">
          <div className="clu-agent-sheet-title">
            <AgentBadge client={request.client} icon={request.icon} />
            {requestLine(request)}
          </div>
          {request.from ? (
            <div className="clu-agent-sheet-line" data-agent="from" title={request.from.slice(0, 1000)}>
              From {fromLine(request.from)}
            </div>
          ) : null}
          {request.newCaller ? (
            <div className="clu-agent-sheet-line" data-agent="new">Not the {request.client} you allowed before.</div>
          ) : null}
          <div className="clu-agent-sheet-line">{grantLine(request)}</div>
          <div className="clu-agent-sheet-buttons">
            <button type="button" className="clu-agent-button" onClick={() => void clu().agent.decide({ requestId: request.id, allow: false })}>Don't Allow</button>
            {request.alwaysApp ? (
              <button type="button" className="clu-agent-button" data-agent="always" title={`Always allow ${request.alwaysApp}`} onClick={() => void clu().agent.decide({ requestId: request.id, allow: true, always: true })}>
                Always allow {request.alwaysApp}
              </button>
            ) : null}
            <button type="button" className="clu-agent-button" data-primary="true" onClick={() => void clu().agent.decide({ requestId: request.id, allow: true })}>Allow</button>
          </div>
        </div>
      ) : null}
    </>
  )
}

/** What Allow gives, and for how long when that is all the sheet offers. */
function grantLine(request: AgentRequest): string {
  // Visits aren't tied to spaces: a yes gives those of every space of the profile.
  if (request.kind === 'history') return `Titles and addresses of every page you visited in the profile of ${request.spaceName}, in all its spaces, until Rio quits.`
  return request.alwaysApp ? 'Read and click in this space.' : 'Read and click in this space until Rio quits.'
}

/** What an agent does now: "Clicking" and the tab's title, Show for another tab, and Stop for the whole session. */
function WorkingCard({ work, active }: { work: AgentWorking; active: boolean }) {
  const { sessionId, tabId } = work
  const title = useCluState((s) => {
    const tab = tabId ? s.tabs[tabId] : undefined
    return tab ? rowView(tab).title : null
  })
  return (
    <div className="clu-agent-work" role="group" aria-label={`${work.client} is using Rio`} data-agent="working">
      <div className="clu-agent-work-row">
        <AgentBadge client={work.client} icon={work.icon} />
        <span className="clu-agent-work-name" title={work.client}>{work.client}</span>
        <button type="button" className="clu-agent-button" aria-label={`Stop ${work.client}`} onClick={() => void clu().agent.stopSession({ sessionId })}>Stop</button>
      </div>
      <div className="clu-agent-sheet-line" data-agent="doing">{work.text}</div>
      {title ? (
        <div className="clu-agent-work-row">
          <span className="clu-agent-work-tab" data-agent="working-tab" title={title}>{title}</span>
          {tabId && !active ? (
            <button type="button" className="clu-agent-button" aria-label={`Show ${title}`} onClick={() => void clu().tabs.activate({ tabId })}>Show</button>
          ) : null}
        </div>
      ) : null}
    </div>
  )
}

// Continue counts only once its card has shown this long: a click aimed at a card that just appeared in another's
// place answers nothing.
const CONTINUE_AFTER_MS = 500

/** The pause card: what the agent waits to do, and Stop and Continue for that one pause. */
function PauseCard({ hold, shown, active }: { hold: AgentHold; shown: ShownPause; active: boolean }) {
  const { tabId, pauseId } = shown
  const [since] = useState(() => Date.now())
  const handoff = hold.paused === 'handoff'
  const then = handoff ? 'Press Done when you have finished.' : 'It continues only when you allow it.'
  return (
    <div className="clu-agent-sheet" role="alertdialog" aria-label={handoff ? 'Agent needs you' : 'Agent paused'} data-agent="pause">
      <div className="clu-agent-sheet-title">{pauseLine(hold)}</div>
      {/* A handoff's words are the agent's, so they stand in quotes. */}
      {hold.target ? <div className="clu-agent-sheet-line" data-agent="target">{handoff ? `“${hold.target.slice(0, 400)}”` : actionLine(hold.target)}</div> : null}
      <div className="clu-agent-sheet-line">{active ? then : `In another tab. ${then}`}</div>
      <div className="clu-agent-sheet-buttons">
        {active ? null : (
          <button type="button" className="clu-agent-button" onClick={() => void clu().tabs.activate({ tabId })}>Show</button>
        )}
        <button type="button" className="clu-agent-button" onClick={() => void clu().agent.resume({ tabId, pauseId, allow: false })}>Stop</button>
        <button
          type="button"
          className="clu-agent-button"
          data-primary="true"
          onClick={() => {
            if (Date.now() - since >= CONTINUE_AFTER_MS) void clu().agent.resume({ tabId, pauseId, allow: true })
          }}
        >
          {handoff ? 'Done' : 'Continue'}
        </button>
      </div>
    </div>
  )
}

/** The agent's own app icon, as macOS shows an app asking for permission; its first letter when it has none. */
function AgentBadge({ client, icon }: { client: string; icon?: string }) {
  const src = agentIcon(icon)
  if (src) return <img className="clu-agent-icon" data-agent="icon" src={src} alt="" aria-hidden="true" />
  return <span className="clu-agent-badge" aria-hidden="true">{client.slice(0, 1).toUpperCase()}</span>
}

/** The agent's icon and name at the right end of a held row, "waiting" while it is paused there. */
export function AgentLabel({ tabId }: { tabId: string }) {
  const hold = useAgentHold(tabId)
  if (!hold) return null
  const icon = agentIcon(hold.icon)
  return (
    <span className="clu-agent-label" data-agent="label" data-paused={hold.paused ? 'true' : undefined}>
      {icon ? <img className="clu-agent-label-icon" src={icon} alt="" aria-hidden="true" /> : null}
      {hold.paused ? `${hold.client}, waiting` : hold.client}
    </span>
  )
}

/** Stop in the URL pill while an agent holds the active tab. */
export function AgentStop({ tabId }: { tabId: string | null }) {
  const hold = useAgentHold(tabId)
  if (!hold || !tabId) return null
  return (
    <button type="button" className="clu-agent-stop" data-agent="stop" onClick={() => void clu().agent.stop({ tabId })}>Stop</button>
  )
}
