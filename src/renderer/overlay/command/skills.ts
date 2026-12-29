// The command bar's skills provider (beta.skills): "/" lists the saved prompts of
// src/shared/command/skills.ts, then a New Skill row that runs what was typed after the slash as a one-off prompt.
// useCommandBar registers it; running a row calls command.runSkill.
import { customPrompt, matchSkills, skillQuery, type SkillId } from '../../../shared/command/skills'
import type { BarRow } from './useCommandBar'

/** The New Skill row's key. */
export const NEW_SKILL_KEY = 'skill:custom'

/** The rows for `typed`, or null when the skills do not take this input (switched off, or no leading slash). `via` is
 *  the Ask assistant's name, which answers when the page is too long for the on-device model. */
export function skillRows(typed: string, on: boolean, via: string): BarRow[] | null {
  if (!on) return null
  const query = skillQuery(typed)
  if (query === null) return null
  const rows: BarRow[] = matchSkills(query).map((s) => ({
    key: `skill:${s.id}`,
    group: 'skills',
    result: { kind: 'action', actionId: `skill:${s.id}` },
    title: s.title,
    url: '',
    titleRanges: [],
    urlRanges: [],
    skill: { id: s.id, glyph: s.glyph, prompt: s.prompt, via }
  }))
  const prompt = customPrompt(query)
  rows.push({
    key: NEW_SKILL_KEY,
    group: 'skills',
    result: { kind: 'action', actionId: NEW_SKILL_KEY },
    // With text after the slash and no skill of that name, the row runs that text on the page.
    title: prompt && rows.length === 0 ? `Run “${prompt}”` : 'New Skill…',
    url: '',
    titleRanges: [],
    urlRanges: [],
    skill: { id: 'custom' satisfies SkillId, glyph: '+', prompt: prompt ?? '', via }
  })
  return rows
}
