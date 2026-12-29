// Let agents use Rio (beta.agentControl): what the sidebar shows of an agent. With the switch off nothing shows.
import { useState } from 'react'
import type { AgentHold, AgentRequest, AgentWorking } from '../../../shared/state/agent'
import { useCluState } from '../../common/useCluState'

export const AGENT_SETTING = 'beta.agentControl'

export function useAgentOn(): boolean {
  return useCluState((s) => s.settings.global[AGENT_SETTING] === true)
}

/** The hold on a tab: the ring, the agent's name on the row and Stop in the URL pill. */
export function useAgentHold(tabId: string | null): AgentHold | null {
  const on = useAgentOn()
  return useCluState((s) => (on && tabId ? (s.agent?.holds[tabId] ?? null) : null))
}

/** The pause a card shows: its tab and that pause's own id, which agent.resume answers. */
export interface ShownPause {
  tabId: string
  pauseId: string
}

/**
 * The pause whose card shows: the one it first showed, until that pause is answered or gone, so a pause on another
 * tab never takes the card's place under the user's cursor. Then the active tab's pause, else the first paused tab
 * the window sees.
 */
export function usePausedTab(activeTabId: string | null): ShownPause | null {
  const on = useAgentOn()
  const holds = useCluState((s) => (on ? s.agent?.holds : undefined))
  const [shown, setShown] = useState<ShownPause | null>(null)
  const pauseOf = (tabId: string): ShownPause | null => {
    const hold = holds?.[tabId]
    return hold?.paused && hold.pauseId ? { tabId, pauseId: hold.pauseId } : null
  }
  const kept = shown && pauseOf(shown.tabId)?.pauseId === shown.pauseId ? shown : null
  const next = kept ?? (activeTabId ? pauseOf(activeTabId) : null) ?? Object.keys(holds ?? {}).map(pauseOf).find((p) => p) ?? null
  if (next?.tabId !== shown?.tabId || next?.pauseId !== shown?.pauseId) setShown(next)
  return next
}

export function useAgentRequest(): AgentRequest | null {
  const on = useAgentOn()
  return useCluState((s) => (on ? (s.agent?.request ?? null) : null))
}

const NOBODY: AgentWorking[] = []

/** The agents at work, for their cards. One that waits for a click has the pause card instead. */
export function useAgentsWorking(): AgentWorking[] {
  const on = useAgentOn()
  const working = useCluState((s) => (on ? (s.agent?.working ?? NOBODY) : NOBODY))
  return working.filter((w) => !w.paused)
}

/** The request sheet's title: a space, or the user's history, which is the whole profile's (AgentSheet's grantLine). */
export function requestLine(request: AgentRequest): string {
  return request.kind === 'history' ? `${request.client} wants to search your history` : `${request.client} wants to use ${request.spaceName}`
}

const PAUSE_TEXT = { purchase: 'a purchase', 'sign-in': 'a sign-in', bank: 'a banking page', upload: 'adding files', download: 'a download' } as const

/** The pause card's line: "Claude Code paused before a purchase.", or "Claude Code needs you." when it asks the user. */
export function pauseLine(hold: AgentHold): string {
  if (hold.paused === 'handoff') return `${hold.client} needs you.`
  return hold.paused ? `${hold.client} paused before ${PAUSE_TEXT[hold.paused]}.` : ''
}

/** The action the card approves: 'Wants to click "Place order" (e4) on shop.example.' */
export function actionLine(target: string): string {
  return `Wants to ${target.slice(0, 400)}.`
}

// Long enough for the program's folder and its name, short enough for three lines at the sidebar's narrowest.
const FROM_MAX = 56

/**
 * Where the asking program runs, cut in the middle so its own name at the end stays:
 * "/Library/Developer/Com…/Python.app/Contents/MacOS/Python". The sheet keeps the full path as a tooltip.
 */
export function fromLine(from: string, max = FROM_MAX): string {
  if (from.length <= max) return from
  const tail = Math.ceil((max - 1) * 0.6)
  return `${from.slice(0, max - 1 - tail)}…${from.slice(-tail)}`
}
