// The space bar's active look follows a swipe.
import { afterEach, describe, expect, it } from 'vitest'
import { setSwipeBlend } from '../theme/swipeBlend'
import { inkIcons } from './SpaceSwitcher'

afterEach(() => setSwipeBlend(null))

describe('inkIcons', () => {
  it('passes the active look to the neighbour with the strip and gives it back at rest', () => {
    const row = document.createElement('div')
    for (const id of ['a', 'b', 'c']) {
      const icon = document.createElement('button')
      icon.className = 'clu-space-icon'
      icon.dataset.spaceId = id
      icon.setAttribute('aria-pressed', String(id === 'a'))
      row.append(icon)
    }
    const ink = () => [...row.children].map((el) => (el as HTMLElement).style.getPropertyValue('--swipe-ink'))
    setSwipeBlend({ targetSpaceId: 'b', fraction: 0.25 })
    inkIcons(row)
    expect(ink()).toEqual(['0.75', '0.25', ''])
    setSwipeBlend(null)
    inkIcons(row)
    expect(ink()).toEqual(['', '', ''])
    expect(row.querySelector('[data-ink]')).toBeNull()
  })
})
