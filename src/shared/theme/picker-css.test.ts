// The theme editor's CSS: its opening waits for the menu to fade
// and the picked swatch wears no ring.
import { readFileSync } from 'node:fs'
import { resolve } from 'node:path'
import { describe, expect, it } from 'vitest'

const pickerCss = readFileSync(resolve(__dirname, '../../renderer/overlay/theme/picker.css'), 'utf8')

/** The declarations of the rule in picker.css whose selector is exactly `selector`. */
function cssRule(selector: string): string {
  const at = pickerCss.indexOf(`\n${selector} {`)
  return at < 0 ? '' : pickerCss.slice(at, pickerCss.indexOf('}', at))
}

describe('theme editor CSS', () => {
  it('From the space menu the spring and the fade start 290 ms after the menu closes; other ways open at once; Esc closes at once', () => {
    const open = cssRule('.clu-theme-picker')
    expect(open).toMatch(/transform 440ms linear\([^)]*\),/)
    expect(open).toMatch(/opacity 180ms linear\([^)]*\);/)
    // A Library card's button or a command has no menu to fade: no delay on the base rule.
    expect(open).not.toMatch(/\)\s+\d+ms[,;]/)
    expect(open).not.toContain('transition-delay')
    expect(cssRule('.clu-theme-picker[data-after-menu]')).toContain('transition-delay: 290ms, 290ms;')
    // The closing rule comes after it with the same specificity, so its shorthand resets the delay.
    expect(pickerCss.indexOf('\n.clu-theme-picker[data-closing] {')).toBeGreaterThan(pickerCss.indexOf('\n.clu-theme-picker[data-after-menu] {'))
    const closing = cssRule('.clu-theme-picker[data-closing]')
    expect(closing).toContain('transform 150ms')
    expect(closing).not.toMatch(/\)\s+\d+ms[,;]/)
  })

  it('The picked swatch wears no ring, only aria-pressed marks it', () => {
    expect(pickerCss).not.toMatch(/\.clu-tp-swatch\[aria-pressed/)
    expect(cssRule('.clu-tp-swatch')).toContain('box-shadow: inset 0 0 0 1px rgb(0 0 0 / 14%);')
  })
})
