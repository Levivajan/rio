import { fireEvent, render } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import type { ActionButton } from '../../../shared/state/extensions'
import { SIDEBAR_MIN, SIDEBAR_WIDTH } from '../../../shared/shell/layout'
import { stubClu } from '../../../test-utils/stubClu'
import { actionLabel, PinnedActions, pinsThatFit } from './PinnedActions'

const A = 'a'.repeat(32)
const B = 'b'.repeat(32)
const ANCHOR = { x: 0, y: 0, width: 0, height: 0 }
const action = (over: Partial<ActionButton> = {}): ActionButton => ({ id: A, name: 'Notes', title: 'Notes', icon: 'data:image/png;base64,AA==', badge: '', enabled: true, pinned: true, ...over })

function mount(actions: ActionButton[]) {
  const stub = stubClu({ 'extensions.runAction': () => null, 'extensions.openActionMenu': () => null })
  window.clu = stub.clu
  const { container } = render(<PinnedActions actions={actions} />)
  return { container, stub, button: (id = A) => container.querySelector(`[data-action="${id}"]`) as HTMLElement }
}

describe('PinnedActions', () => {
  it('is absent with nothing pinned', () => {
    expect(mount([]).container.querySelector('[data-pinned-actions]')).toBeNull()
  })

  it('runs the action with the clicked button as the popup anchor', () => {
    const { button, stub } = mount([action(), action({ id: B, name: 'Vault', title: 'Vault' })])
    fireEvent.click(button(B))
    expect(stub.calls).toEqual([{ name: 'extensions.runAction', payload: { id: B, anchor: ANCHOR } }])
  })

  it("opens the extension's own menu on a right-click, not the address menu under it", () => {
    const stub = stubClu({ 'extensions.openActionMenu': () => null })
    window.clu = stub.clu
    let pill = 0
    const { container } = render(
      <div onContextMenu={() => (pill += 1)}>
        <PinnedActions actions={[action()]} />
      </div>
    )
    fireEvent.contextMenu(container.querySelector(`[data-action="${A}"]`) as HTMLElement)
    expect(stub.calls).toEqual([{ name: 'extensions.openActionMenu', payload: { id: A, anchor: ANCHOR, light: false } }])
    expect(pill).toBe(0)
  })

  it('opens that menu instead of running an action that does nothing on this page', () => {
    const { button, stub } = mount([action({ badge: '7', enabled: false, icon: null })])
    expect(button().getAttribute('aria-label')).toBe('Notes, 7')
    expect(button()).toHaveAttribute('data-idle', 'true')
    expect(button().textContent).toBe('N')
    fireEvent.click(button())
    expect(stub.calls.map((c) => c.name)).toEqual(['extensions.openActionMenu'])
  })
})

describe('pinsThatFit', () => {
  it('leaves the host its room: two in the default sidebar, none in the narrowest', () => {
    expect(pinsThatFit(SIDEBAR_WIDTH - 16, 'sidebar')).toBe(2)
    expect(pinsThatFit(SIDEBAR_MIN - 16, 'sidebar')).toBe(0)
    expect(pinsThatFit(400 - 16, 'sidebar')).toBe(8)
    expect(pinsThatFit(900, 'toolbar')).toBeGreaterThan(20)
    expect(pinsThatFit(0, 'toolbar')).toBe(0)
  })
})

describe('actionLabel', () => {
  it('falls back to the name for an empty title', () => {
    expect(actionLabel(action({ title: '  ' }))).toBe('Notes')
  })
})
