// Browser settings density and header. The two settings WebUI
// patches carry the design's measured geometry as CSS; these tests read the CSS the patches add and check it lands
// on the measured numbers through Chromium 158's own box model (cr_nav_menu_item_style_lit.css, cr_toolbar.css).
import { readFileSync } from 'node:fs'
import { join, resolve } from 'node:path'
import { describe, expect, it } from 'vitest'

const PATCHES = join(resolve('.'), 'chromium', 'patches')

/** The lines a patch adds, without the leading +. */
function added(name) {
  return readFileSync(join(PATCHES, name), 'utf8')
    .split('\n')
    .filter((l) => l.startsWith('+') && !l.startsWith('+++'))
    .map((l) => l.slice(1))
    .join('\n')
}

/** The declarations of the one top-level rule (outside @media) whose selector is exactly `selector` in the added <style>. */
function rule(css, selector) {
  const style = css.match(/<style>([\s\S]*?)<\/style>/)
  expect(style, 'the patch adds a <style>').not.toBeNull()
  const top = style[1].replaceAll(/@media[^{]*\{(?:[^{}]*\{[^{}]*\})*[^{}]*\}/g, '')
  const blocks = [...top.matchAll(/([^{}]+)\{([^{}]*)\}/g)].filter((m) => m[1].trim() === selector)
  expect(blocks, selector).toHaveLength(1)
  return Object.fromEntries(
    blocks[0][2]
      .replaceAll(/\/\*[\s\S]*?\*\//g, '')
      .split(';')
      .map((d) => d.trim())
      .filter(Boolean)
      .map((d) => [d.slice(0, d.indexOf(':')).trim(), d.slice(d.indexOf(':') + 1).trim()])
  )
}

const px = (v) => {
  const calc = v.match(/^calc\(([\d.]+)px \/ ([\d.]+)\)$/)
  if (calc) return Number(calc[1]) / Number(calc[2])
  expect(v).toMatch(/^-?[\d.]+px$/)
  return Number.parseFloat(v)
}

describe('browser settings nav density', () => {
  const css = added('chrome-browser-resources-settings-settings_menu-settings_menu.html.ts.patch')
  const item = rule(css, '#menu .cr-nav-menu-item')
  const icon = rule(css, '#menu .cr-nav-menu-item cr-icon')

  it('rows sit on a 32 px pitch with 13 px labels', () => {
    const content = Math.max(px(item['line-height']), 20) // the 20 px icon is the tallest child
    expect(Math.max(px(item['min-height']), content + 2 * px(item['padding-block']))).toBe(32)
    expect(px(item['font-size'])).toBe(13)
  })

  it('puts the labels at x 51 and centers the icons at x 27', () => {
    // Chromium: margin-inline-start 1px, then padding, the 20 px icon and its margin.
    const iconLeft = 1 + px(item['padding-inline-start'])
    expect(iconLeft + 10).toBe(27)
    expect(iconLeft + 20 + px(icon['margin-inline-end'])).toBe(51)
  })

  it('keeps 14 px between groups', () => {
    expect(2 * px(rule(css, '#menu .menu-separator')['margin-block']) + 1).toBe(14)
  })

  it('outranks the static nav styles, which win ties as adopted sheets', () => {
    const selectors = [...css.match(/<style>([\s\S]*?)<\/style>/)[1].matchAll(/([^{}]+)\{/g)].map((m) => m[1].trim())
    expect(selectors.length).toBeGreaterThan(0)
    for (const sel of selectors) expect(sel).toMatch(/^(#menu |:host\(settings-menu\)$)/)
  })
})

describe('browser settings selected pill', () => {
  const css = added('chrome-browser-resources-settings-settings_menu-settings_menu.html.ts.patch')
  const selected = rule(css, '#menu .cr-nav-menu-item[selected]')

  it("is the design's light blue with dark text and icon, a fixed color and never the space's", () => {
    expect(selected.background).toBe('#8ab3f7')
    expect(selected.color).toBe('#1f1f1f')
    expect(selected['--iron-icon-fill-color']).toBe('#1f1f1f')
    for (const v of Object.values(selected)) expect(v).not.toMatch(/var\(|color-mix|accent/)
  })

  it('outranks the settings refresh, whose selected colors follow the theme', () => {
    // :host-context([settings-refresh-2026]) .cr-nav-menu-item is (0,3,0); the [selected] rule here is (1,2,0).
    expect(css).toMatch(/#menu \.cr-nav-menu-item\[selected\] \{/)
  })

  it('is flush at its start and round at its end in either direction, and a click leaves no focus ring', () => {
    const corners = rule(css, '#menu .cr-nav-menu-item,\n  #menu .cr-nav-menu-item:focus')
    // Logical corners: in right-to-left the pill is flush right and round at its left end.
    expect(corners['border-start-start-radius']).toBe('0')
    expect(corners['border-end-start-radius']).toBe('0')
    expect(corners['border-start-end-radius']).toBe('100px')
    expect(corners['border-end-end-radius']).toBe('100px')
    expect(css).not.toMatch(/border-radius:|border-(top|bottom)-(left|right)-radius/)
    expect(rule(css, '#menu .cr-nav-menu-item:focus:not(:focus-visible)').outline).toBe('none')
    expect(rule(css, '#menu .cr-nav-menu-item:focus-visible')['outline-color']).toBe('#1a73e8')
  })
})

describe('browser settings header', () => {
  const css = added('chrome-browser-resources-settings-settings_ui-settings_ui.html.ts.patch')
  const bar = rule(css, '#toolbar')
  const glyph = rule(css, '#toolbar > svg')

  it('is a 45 px bar with an 18 px title', () => {
    expect(px(bar['--cr-toolbar-height'])).toBe(45)
    expect(px(bar['min-height'])).toBe(45)
    expect(px(bar['font-size']) * 1.7).toBeCloseTo(18, 6) // cr-toolbar's h1 is font-size 170%
  })

  it('puts the first nav row at y 51 under the bar', () => {
    const nav = added('chrome-browser-resources-settings-settings_menu-settings_menu.html.ts.patch')
    expect(px(bar['min-height']) + px(rule(nav, ':host(settings-menu)')['padding-top'])).toBe(51)
  })

  it('has a 557 x 32 search field', () => {
    expect(px(bar['--cr-toolbar-field-width'])).toBe(557)
    expect(px(rule(css, '#toolbar:not([narrow])::part(search-field)').height)).toBe(32)
  })

  it('shows Rio’s mono line glyph over the nav icon column, the title at x 53.5', () => {
    expect(css).toMatch(/<svg slot="product-logo"[^>]*stroke="currentColor"/)
    expect(css).not.toMatch(/<img|chrome_logo|current-channel-logo/)
    const [start, end] = glyph['margin-inline'].split(/\s+/).map(px)
    // cr-toolbar's #leftSpacer pads 21px when wide; its h1 has margin-inline-start 6px.
    const left = 21 + start
    expect(left + px(glyph.width) / 2).toBe(26.75)
    expect(left + px(glyph.width) + end + 6).toBe(53.5)
    expect(px(glyph.height)).toBe(22)
    expect(css).toContain('#toolbar[narrow] > svg {\n    display: none;')
  })
})
