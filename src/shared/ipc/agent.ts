// Contract for the agent module (beta.agentControl): the sidebar's approval sheet, the URL
// pill's Stop, the sensitive-page pause and the Library's action log. Agents themselves never use this contract;
// they reach Rio through the rio command line tool over a Unix socket.
import { empty, id, str, z } from '../schema'
import type { AgentNote, AgentSetupPlan, AgentSetupRow } from '../state/agent'
import { defineCommand, out } from './define'

export const agentIpc = {
  // The approval sheet's Allow / Don't Allow for one request ("<client> wants to use <Space>"). `always` is Always allow,
  // which the browser takes only for a verified app.
  'agent.decide': defineCommand({ input: z.object({ requestId: id(), allow: z.boolean(), always: z.boolean().optional() }).strict(), allow: ['ui'] }),
  // Stop in the URL pill: the agent lets go of the tab and loses the tab's space for its session.
  'agent.stop': defineCommand({ input: z.object({ tabId: id() }).strict(), allow: ['ui'] }),
  // The sensitive-page pause: Continue lets the one held action run, Stop refuses it. `pauseId` is the pause the card
  // showed (agent.holds[tab].pauseId); a newer pause on the tab has another id, so this click never approves it.
  'agent.resume': defineCommand({ input: z.object({ tabId: id(), pauseId: id(), allow: z.boolean() }).strict(), allow: ['ui'] }),
  // The Library's Copy on one session's log; answers false for an unknown session.
  'agent.copyLog': defineCommand({ input: z.object({ sessionId: id() }).strict(), output: out<{ copied: boolean }>(), allow: ['ui'] }),
  'agent.clearLog': defineCommand({ input: empty(), allow: ['ui'] }),
  // Stop on the sidebar's card of what an agent does, and Settings' Remove on a session: it loses every space and tab.
  'agent.stopSession': defineCommand({ input: z.object({ sessionId: id() }).strict(), allow: ['ui', 'internal:settings'] }),
  // Settings' Remove on one always-allowed app of a space (agent.alwaysAllowed).
  'agent.removeAlways': defineCommand({ input: z.object({ teamId: str(10), bundleId: str(255), spaceId: id() }).strict(), allow: ['internal:settings'] }),
  // Settings > Agents: whether agents may use a space at all (spaces[id].privacy.allowAgents). Off ends what agents do there.
  'agent.allowSpace': defineCommand({ input: z.object({ spaceId: id(), allow: z.boolean() }).strict(), allow: ['internal:settings'] }),
  // The agents on this Mac and whether each has Rio.
  'agent.listSetups': defineCommand({ input: empty(), output: out<{ agents: AgentSetupRow[]; problem: string | null }>(), allow: ['internal:settings'] }),
  // The exact change adding Rio to an agent, or taking it out, would make; `token` stands for it in applySetup, which
  // makes that change or none.
  'agent.planSetup': defineCommand({ input: z.object({ agentId: str(40), add: z.boolean() }).strict(), output: out<AgentSetupPlan>(), allow: ['internal:settings'] }),
  'agent.applySetup': defineCommand({ input: z.object({ agentId: str(40), add: z.boolean(), token: str(64) }).strict(), allow: ['internal:settings'] }),
  // What agents noted about sites in this window's profile.
  'agent.listNotes': defineCommand({ input: empty(), output: out<{ notes: AgentNote[] }>(), allow: ['internal:settings'] }),
  'agent.deleteNote': defineCommand({ input: z.object({ site: str(260) }).strict(), allow: ['internal:settings'] })
} as const
