// The frame's still parts blend their text and fills with the swipe, like the background, so
// a dark space's light text is light as it arrives instead of flipping at the end.
import { afterEach, describe, expect, it } from 'vitest'
import { clearInk, inkFollower, mixToken, writeInk } from './swipeInk'

afterEach(() => {
  document.body.innerHTML = ''
})

/** A frame with a sidebar showing `shown` and a pane per space wearing its own tokens. */
function frame(shown: string, panes: Record<string, Record<string, string>>): HTMLElement {
  const el = document.createElement('div')
  el.className = 'clu-frame'
  const nav = document.createElement('nav')
  nav.className = 'clu-sidebar'
  nav.dataset.activeSpace = shown
  for (const [id, vars] of Object.entries(panes)) {
    const pane = document.createElement('div')
    pane.className = 'clu-space-panel'
    pane.dataset.spacePanel = id
    for (const [name, value] of Object.entries(vars)) pane.style.setProperty(name, value)
    nav.append(pane)
  }
  el.append(nav)
  document.body.append(el)
  return el
}

describe('mixToken', () => {
  it('mixes from the shown space to the target with the fraction', () => {
    expect(mixToken('#000000', '#ffffff', 0)).toBe('#000000')
    expect(mixToken('#000000', '#ffffff', 1)).toBe('#ffffff')
    expect(mixToken('rgb(0 0 0 / 57%)', 'rgb(255 255 255 / 55%)', 0.25)).toBe('color-mix(in srgb, rgb(0 0 0 / 57%) 75%, rgb(255 255 255 / 55%))')
    // The same value on both sides needs no mix.
    expect(mixToken('#123456', '#123456', 0.5)).toBe('#123456')
  })

  it('survives junk', () => {
    expect(mixToken('#000000', '#ffffff', Number.NaN)).toBe('#000000')
    expect(mixToken('#000000', '#ffffff', 7)).toBe('#ffffff')
    expect(mixToken('', '#ffffff', 0.5)).toBe('#ffffff')
  })
})

describe('inkFollower', () => {
  const light = { '--glyph': 'rgb(0 0 0 / 57%)', '--ink': '#1d1d1f' }
  const dark = { '--glyph': 'rgb(255 255 255 / 55%)', '--ink': '#f2f2f7' }

  it('blends the still parts from the shown space\'s pane to the target\'s, and lets go at the end', () => {
    const el = frame('a', { a: light, b: dark })
    const follow = inkFollower(el)
    follow({ targetSpaceId: 'b', fraction: 0.5 })
    expect(el.style.getPropertyValue('--glyph')).toBe('color-mix(in srgb, rgb(0 0 0 / 57%) 50%, rgb(255 255 255 / 55%))')
    expect(el.style.getPropertyValue('--ink')).toBe('color-mix(in srgb, #1d1d1f 50%, #f2f2f7)')
    // At the neighbour the still parts already wear its light text: nothing is left to flip when the switch lands.
    follow({ targetSpaceId: 'b', fraction: 1 })
    expect(el.style.getPropertyValue('--ink')).toBe('#f2f2f7')
    // The switch lands: the sidebar shows b and the settle carries on toward a with what is left.
    const nav = el.querySelector<HTMLElement>('.clu-sidebar')
    if (nav) nav.dataset.activeSpace = 'b'
    follow({ targetSpaceId: 'a', fraction: 0.2 })
    expect(el.style.getPropertyValue('--ink')).toBe('color-mix(in srgb, #f2f2f7 80%, #1d1d1f)')
    follow(null)
    expect(el.style.getPropertyValue('--ink')).toBe('')
    expect(el.style.getPropertyValue('--glyph')).toBe('')
  })

  it('waits for the neighbour\'s pane, and a blend toward the shown space is over', () => {
    const el = frame('a', { a: light })
    const follow = inkFollower(el)
    follow({ targetSpaceId: 'b', fraction: 0.1 })
    expect(el.style.getPropertyValue('--ink')).toBe('')
    follow({ targetSpaceId: 'a', fraction: 0.4 })
    expect(el.style.getPropertyValue('--ink')).toBe('')
  })

  it('writes and clears every token it has both sides of', () => {
    const el = document.createElement('div')
    writeInk(el, { '--ink': '#000000', '--label': '#111111' }, { '--ink': '#ffffff' }, 0.5)
    expect(el.style.getPropertyValue('--ink')).toBe('color-mix(in srgb, #000000 50%, #ffffff)')
    expect(el.style.getPropertyValue('--label')).toBe('')
    clearInk(el)
    expect(el.style.getPropertyValue('--ink')).toBe('')
  })
})
