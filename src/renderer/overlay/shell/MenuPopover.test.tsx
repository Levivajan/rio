import { fireEvent, render } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import type { OverlaySurfaceState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { MenuPopover, popoverHeight, type PopoverEntry } from './MenuPopover'

const WIN = '00000000-0000-4000-8000-000000000001'
const ID = '00000000-0000-4000-8000-0000000000aa'

// The + menu as NewMenuItems (clu_menu_items.cc) sends it.
const PLUS: PopoverEntry[] = [
  { id: 'spaces.newSpace', label: 'New Space', enabled: true },
  { id: 'folders.new', label: 'New Folder', enabled: true },
  { separator: true },
  { id: 'canvas.new', label: 'New Canvas', enabled: false },
  { id: 'tweaks.open', label: 'New Site Tweak', enabled: false },
  { separator: true },
  { id: 'split.add', label: 'New Split', enabled: true, command: 'split.add' },
  { id: 'tabs.newTab', label: 'New Tab', enabled: true, command: 'commandbar.newTab' }
]

function mount() {
  const stub = stubClu({ 'overlay.respond': () => null, 'overlay.close': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  const instance = { instanceId: ID, surface: 'menu-popover', layer: 'menu', modality: 'modal', rect: { x: 200, y: 760, width: 28, height: 28 }, openedFrom: null, focus: true, slot: 0, props: { menu: 'new', items: PLUS } } as unknown as OverlaySurfaceState
  const view = render(<MenuPopover instance={instance} windowId={WIN} />)
  const row = (id: string) => view.container.querySelector<HTMLButtonElement>(`[data-id="${id}"]`) as HTMLButtonElement
  return { stub, view, row }
}

// The + menu shape; New Canvas and New Site Tweak are always dimmed.
describe('MenuPopover + menu', () => {
  it('draws the designed shape: icons on every row, New Canvas keeps its ⌃⇧E, two separators, 290 tall', () => {
    const { view, row } = mount()
    expect([...view.container.querySelectorAll('.clu-menu-popover-label')].map((l) => l.textContent)).toEqual(['New Space', 'New Folder', 'New Canvas', 'New Site Tweak', 'New Split', 'New Tab'])
    expect(view.container.querySelectorAll('.clu-menu-popover-icon svg')).toHaveLength(6)
    expect(view.container.querySelectorAll('[role="separator"]')).toHaveLength(2)
    expect(row('canvas.new').querySelector('.clu-menu-popover-keys')?.textContent).toBe('⌃ ⇧ E')
    expect(row('tweaks.open').querySelector('.clu-menu-popover-keys')).toBeNull()
    expect(popoverHeight(PLUS)).toBe(290)
  })

  it('never picks a dimmed row', () => {
    const { stub, row } = mount()
    for (const id of ['canvas.new', 'tweaks.open']) {
      expect(row(id).disabled).toBe(true)
      fireEvent.click(row(id))
    }
    expect(stub.calls.filter((c) => c.name === 'overlay.respond')).toHaveLength(0)
    fireEvent.click(row('tabs.newTab'))
    expect(stub.calls.filter((c) => c.name === 'overlay.respond').map((c) => (c.payload as { result: unknown }).result)).toEqual(['tabs.newTab'])
  })

  it('skips the dimmed rows on the arrow keys', () => {
    const { view, row } = mount()
    const panel = view.container.querySelector('.clu-menu-popover') as HTMLElement
    for (let i = 0; i < 3; i++) fireEvent.keyDown(panel, { key: 'ArrowDown' })
    expect(row('split.add').dataset.active).toBe('true')
  })

  it('names the lit row to assistive tech, which reads it while focus stays on the menu', () => {
    const { view, row } = mount()
    const panel = view.container.querySelector('.clu-menu-popover') as HTMLElement
    expect(panel).not.toHaveAttribute('aria-activedescendant')
    for (let i = 0; i < 3; i++) fireEvent.keyDown(panel, { key: 'ArrowDown' })
    expect(row('split.add').id).not.toBe('')
    expect(panel).toHaveAttribute('aria-activedescendant', row('split.add').id)
  })
})
