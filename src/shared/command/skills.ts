// Skills in the command bar (beta.skills): "/" in the command bar lists saved prompts that run on
// the page or the selection. The browser answers short input with Apple's on-device model (rio-ai skill); longer
// input, or a Mac without the model, goes to the user's Ask assistant in a new tab with the page text attached.
import type { Json } from '../types'
import { MAX_SEARCH_QUERY } from '../search/engines'

/** The beta switches this module reads. Off unless stored as true. */
export const BETA_SKILLS = 'beta.skills'
export const BETA_ASK_ON_PAGE = 'beta.askOnPage'
export type BetaSwitch = typeof BETA_SKILLS | typeof BETA_ASK_ON_PAGE

export function betaOn(global: Readonly<Record<string, Json | undefined>> | undefined, key: BetaSwitch): boolean {
  return global?.[key] === true
}

export const SKILL_IDS = ['summarize', 'extract', 'translate', 'checklist', 'custom'] as const
export type SkillId = (typeof SKILL_IDS)[number]
/** What a skill reads from the page: its text, or the user's selection. */
export type SkillSource = 'page' | 'selection'
/** The longest prompt a New Skill row sends. */
export const MAX_SKILL_PROMPT = 500
/** The longest page text handed to an assistant in its URL, after the prompt. */
const MAX_HANDOFF = MAX_SEARCH_QUERY - MAX_SKILL_PROMPT - 8

export interface Skill {
  id: Exclude<SkillId, 'custom'>
  title: string
  /** A one-character glyph drawn in the row's icon slot. */
  glyph: string
  source: SkillSource
  prompt: string
}

export const SKILLS: readonly Skill[] = [
  { id: 'summarize', title: 'Summarize page', glyph: '≡', source: 'page', prompt: 'Summarize this page in three short bullet points.' },
  { id: 'extract', title: 'Extract emails and names', glyph: '@', source: 'page', prompt: 'List every person name and email address on this page, one per line.' },
  { id: 'translate', title: 'Translate selection', glyph: '⇄', source: 'selection', prompt: 'Translate this text into English. If it is English, translate it into Spanish.' },
  { id: 'checklist', title: 'Turn into a checklist', glyph: '✓', source: 'page', prompt: 'Turn this page into a short checklist of the steps or tasks it describes.' }
]

/** The text after a leading "/", or null when the input does not start with one. */
export function skillQuery(typed: string): string | null {
  const t = typed.trimStart()
  return t.startsWith('/') ? t.slice(1).trim() : null
}

/** The skills whose title has a word starting with `query` (any case), in list order; all of them for "". */
export function matchSkills(query: string): Skill[] {
  const q = query.toLowerCase()
  if (!q) return [...SKILLS]
  return SKILLS.filter((s) => s.title.toLowerCase().startsWith(q) || s.title.toLowerCase().split(/\s+/).some((w) => w.startsWith(q)))
}

export function skillById(id: unknown): Skill | null {
  return SKILLS.find((s) => s.id === id) ?? null
}

/** A New Skill row's prompt: what was typed after the slash, on one line, cut to MAX_SKILL_PROMPT. Null when empty. */
export function customPrompt(query: string): string | null {
  const p = query.replace(/\s+/g, ' ').trim().slice(0, MAX_SKILL_PROMPT)
  return p ? p : null
}

/** The question an assistant gets when the browser hands a skill over: the prompt, then the page text cut so the
 *  ask URL stays under the search length cap. */
export function handoffText(prompt: string, text: string): string {
  const body = text.replace(/\s+/g, ' ').trim().slice(0, MAX_HANDOFF)
  return body ? `${prompt}\n\n${body}` : prompt
}
