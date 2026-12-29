import { describe, expect, it } from 'vitest'
import { MAX_SEARCH_QUERY } from '../search/engines'
import { betaOn, BETA_SKILLS, customPrompt, handoffText, matchSkills, MAX_SKILL_PROMPT, skillById, skillQuery, SKILLS } from './skills'

describe('skills', () => {
  it('is off unless the switch is stored as true', () => {
    expect(betaOn(undefined, BETA_SKILLS)).toBe(false)
    expect(betaOn({}, BETA_SKILLS)).toBe(false)
    expect(betaOn({ [BETA_SKILLS]: 'yes' }, BETA_SKILLS)).toBe(false)
    expect(betaOn({ [BETA_SKILLS]: true }, BETA_SKILLS)).toBe(true)
  })

  it('reads the query after a leading slash only', () => {
    expect(skillQuery('/')).toBe('')
    expect(skillQuery('  /sum ')).toBe('sum')
    expect(skillQuery('a/b')).toBeNull()
    expect(skillQuery('')).toBeNull()
  })

  it('matches titles at a word start', () => {
    expect(matchSkills('').map((s) => s.id)).toEqual(SKILLS.map((s) => s.id))
    expect(matchSkills('SUM').map((s) => s.id)).toEqual(['summarize'])
    expect(matchSkills('check').map((s) => s.id)).toEqual(['checklist'])
    expect(matchSkills('ummar')).toEqual([])
  })

  it('finds skills by id and refuses junk', () => {
    expect(skillById('translate')?.source).toBe('selection')
    expect(skillById('custom')).toBeNull()
    expect(skillById(42)).toBeNull()
  })

  it('cleans a typed prompt', () => {
    expect(customPrompt('   ')).toBeNull()
    expect(customPrompt(' list \n the  prices ')).toBe('list the prices')
    expect(customPrompt('x'.repeat(MAX_SKILL_PROMPT + 50))?.length).toBe(MAX_SKILL_PROMPT)
  })

  it('keeps a handed-over question under the search cap', () => {
    expect(handoffText('Summarize.', '')).toBe('Summarize.')
    const long = handoffText('x'.repeat(MAX_SKILL_PROMPT), 'word '.repeat(5000))
    expect(long.length).toBeLessThanOrEqual(MAX_SEARCH_QUERY)
    expect(long.startsWith('x'.repeat(MAX_SKILL_PROMPT) + '\n\n')).toBe(true)
  })
})
