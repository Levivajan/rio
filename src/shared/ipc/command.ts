// Contract for the command module. open, close, execute and copyUrl are seeded.
import type { LearnedPick } from '../command/rank'
import { MAX_INPUT, MAX_SUGGEST_QUERY } from '../command/limits'
import { MAX_SKILL_PROMPT, SKILL_IDS } from '../command/skills'
import { id, int, str, url, z } from '../schema'
import { commandResult } from './common'
import { defineCommand, out } from './define'

export const COMMAND_MODES = ['new-tab', 'edit-url', 'split-add', 'mini', 'ask'] as const
export type CommandMode = (typeof COMMAND_MODES)[number]

export interface IndexRow { key: string; kind: 'tab' | 'history'; url: string; title: string; tabId?: string; spaceId?: string; visitCount?: number; typedCount?: number; lastVisitAt?: number }
/** An action row: a palette command (`id` is its table id) or a provider's row (`providerId` and `token`). `exact`
 *  marks a row whose title or alias equals the query, which the bar puts first. */
export interface ActionRow { id: string; title: string; aliases?: string[]; subtitle?: string; providerId?: string; token?: string; accelerator?: string; exact?: boolean }

export const commandIpc = {
  'command.open': defineCommand({ input: z.object({ mode: z.enum(COMMAND_MODES) }).strict() }),
  'command.close': defineCommand({ input: z.object({ sessionId: id() }).strict(), allow: ['overlay'] }),
  /** `input` is what the user typed, not the row's text in the field: the browser learns the pick for it. */
  'command.execute': defineCommand({
    input: z.object({ sessionId: id(), result: commandResult(), disposition: z.enum(['default', 'new-tab', 'split']), input: str(MAX_INPUT) }).strict(),
    output: out<{ ok: boolean; error?: 'stale' | 'invalid' | 'blocked-url' }>(),
    allow: ['overlay']
  }),
  'command.syncIndex': defineCommand({
    input: z.object({ sinceRev: int(0, Number.MAX_SAFE_INTEGER) }).strict(),
    output: out<{ rev: number; full: boolean; upserts: IndexRow[]; deletes: string[]; learned?: LearnedPick[] }>(),
    allow: ['overlay']
  }),
  'command.actions': defineCommand({ input: z.object({ sessionId: id(), query: str(256) }).strict(), output: out<ActionRow[]>(), allow: ['overlay'] }),
  'command.suggest': defineCommand({
    input: z.object({ sessionId: id(), requestId: int(0, Number.MAX_SAFE_INTEGER), query: str(MAX_SUGGEST_QUERY) }).strict(),
    output: out<{ requestId: number; items: string[] }>(),
    allow: ['overlay']
  }),
  'command.deleteEntry': defineCommand({ input: z.object({ url: url() }).strict(), allow: ['overlay'] }),
  'command.copyUrl': defineCommand({
    input: z.object({ tabId: id().optional(), format: z.enum(['plain', 'markdown']).optional() }).strict(),
    output: out<{ copied: string | null }>()
  }),
  /** Skills (beta.skills): runs a skill on the session's target tab. `answer` is the on-device model's reply for short
   *  input; `handoff` carries the page text (or selection) for the bar to send to the Ask assistant in a new tab;
   *  `empty` when the page has no text (or nothing is selected); `off` with the switch off. */
  'command.runSkill': defineCommand({
    input: z.object({ sessionId: id(), skillId: z.enum(SKILL_IDS), prompt: str(MAX_SKILL_PROMPT) }).strict(),
    output: out<{ status: 'answer'; text: string } | { status: 'handoff'; text: string } | { status: 'empty' | 'off' | 'no-model' | 'failed' }>(),
    allow: ['overlay']
  }),
  /** Ask this page (beta.askOnPage): the find bar's question answered from the active page by the on-device model,
   *  with the page sentence it came from (`quote`, empty when none matched). `no-model` without a model, `failed` when
   *  this one question failed or timed out, `empty` for a page without text or a tab other than the row's. */
  'command.askPage': defineCommand({
    input: z.object({ question: str(MAX_SKILL_PROMPT) }).strict(),
    output: out<{ status: 'answer'; text: string; quote: string } | { status: 'no-model' | 'failed' | 'empty' | 'off' }>(),
    allow: ['overlay']
  }),
  /** Ask this page's "Show on page": finds `quote` on the active page and scrolls to it. */
  'command.showOnPage': defineCommand({ input: z.object({ quote: str(MAX_SKILL_PROMPT) }).strict(), allow: ['overlay'] })
} as const
