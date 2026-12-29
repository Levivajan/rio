// The card shown after Create Space: 🙌 on a white card over a soft glow, centered in the sidebar,
// for about a second; then the new, empty space shows. It plays when this window switches to a space that joined the
// list moments before (the browser adds the space, then switches the window that made it).
// creatingSpace tells the bottom bar while the New Space panel (overlay CreateSpacePanel.tsx) is open.
import { useEffect, useRef, useState } from 'react'
import { SPACE_EDITOR_SURFACE } from '../../../shared/spaces'
import type { CluState } from '../../../shared/state'
import { sameItems, useCluState, useHasSnapshot } from '../../common/useCluState'

/** True while `windowId` shows the New Space panel: the space editor without a space, on its form. */
export function creatingSpace(s: CluState, windowId: string): boolean {
  return (s.windows[windowId]?.overlay.surfaces ?? []).some((i) => {
    if (i.surface !== SPACE_EDITOR_SURFACE) return false
    const props = i.props && typeof i.props === 'object' && !Array.isArray(i.props) ? i.props : {}
    return typeof props.spaceId !== 'string' && props.view !== 'profiles'
  })
}

/** How long the card shows. */
export const CARD_MS = 1000
/** A space this new (since it joined the list) counts as just made when the window switches to it. */
export const FRESH_MS = 2000

/**
 * The ids in `order` that `seen` (id to the time it joined) does not know yet get `now`. Create Space adds one space
 * at a time, so the spaces of the first render, or several joining at once (a profile's list arriving after the
 * window's first frame), are not new. An id stays known once seen: a space that leaves the list and comes back (a
 * republish without the profile's model) is not new either.
 */
export function noteSpaces(seen: Map<string, number>, order: readonly string[], now: number, first: boolean): void {
  const joined = order.filter((id) => !seen.has(id))
  for (const id of joined) seen.set(id, first || joined.length > 1 ? -Infinity : now)
}

/** True while the card for a just-made `active` space should show. */
export function useNewSpaceCard(active: string): boolean {
  const order = useCluState((s) => s.spaceOrder, sameItems)
  // Before the first snapshot the mirror holds the default state, with no spaces.
  const loaded = useHasSnapshot()
  const seen = useRef<Map<string, number> | null>(null)
  const last = useRef(active)
  const [card, setCard] = useState<string | null>(null)
  // Declared first, so a patch that adds the space and switches to it in one go is noted before the switch is read.
  useEffect(() => {
    if (!loaded) return
    const first = seen.current === null
    seen.current ??= new Map()
    noteSpaces(seen.current, order, Date.now(), first)
  }, [order, loaded])
  useEffect(() => {
    if (active === last.current) return
    last.current = active
    const joined = seen.current?.get(active) ?? -Infinity
    if (Date.now() - joined > FRESH_MS) return
    setCard(active)
    const t = setTimeout(() => setCard(null), CARD_MS)
    // Leaving the space within the second ends its card too: a card kept past its timer showed again, alone in the
    // sidebar, every time the window came back to that space.
    return () => {
      clearTimeout(t)
      setCard(null)
    }
  }, [active])
  return card !== null && card === active
}

export function NewSpaceCard() {
  return (
    <div className="clu-new-space-card" role="status" aria-label="Space created">
      <span className="clu-new-space-card-tile" aria-hidden="true">🙌</span>
    </div>
  )
}
