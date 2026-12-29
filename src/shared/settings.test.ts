// The Beta group's switches: 13 global booleans, off by default, junk read as off. The held ones
// read off even when stored on.
import { describe, expect, it } from 'vitest'
import { readSetting, settingDef } from './settings'

const BETA = ['agentControl', 'notchCommandBar', 'notchNowPlaying', 'spotlight', 'focusFilters', 'menuBarExtra', 'shortcuts', 'skills', 'shareToRio', 'peekReader', 'librarySearch', 'spacePrivacy', 'askOnPage']
const HELD = new Set(['notchNowPlaying', 'spotlight', 'focusFilters', 'skills', 'spacePrivacy', 'askOnPage', 'tidyPreview'])

describe('beta keys', () => {
  it.each(BETA)('beta.%s is a global boolean, off by default', (name) => {
    const key = `beta.${name}`
    expect(settingDef(key)?.scope).toBe('global')
    expect(settingDef(key)?.default).toBe(false)
    expect(readSetting(key, undefined)).toBe(false)
    expect(readSetting(key, true)).toBe(!HELD.has(name))
    expect(settingDef(key)?.held).toBe(HELD.has(name) ? true : undefined)
    expect(readSetting(key, 'yes')).toBe(false)
    expect(readSetting(key, 1)).toBe(false)
  })
  it('the Tidy Tabs preview is a held key: off, and off when stored on', () => {
    expect(settingDef('beta.tidyPreview')).toMatchObject({ scope: 'global', default: false, held: true })
    expect(readSetting('beta.tidyPreview', true)).toBe(false)
  })
})
