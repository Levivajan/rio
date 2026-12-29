// Tidy Today's broom (ai.tidyTabs): on the Today divider beside Clear, while
// Today holds more than six tabs. The browser groups Today by topic with the on-device model (tabs.tidyToday with
// preview); without one, the sidebar's rules group it by site. Tidy moves Today into that order in one tabs.bulk move,
// and the rows slide into place with the sidebar's usual reorder animation. With beta.tidyPreview on,
// the broom first shows a preview card under the divider: the proposed groups with their tab counts, Cancel and
// Tidy, each group drawn as a run of rows (a marker, never a folder icon, since Tidy makes no folders) under "Sorts
// Today into this order", and nothing moves before Tidy. That key is held in this release, so the broom tidies at once.
import { useEffect, useRef, useState } from 'react'
import { AI, aiOn } from '../../../shared/ai'
import { MAX_BULK } from '../../../shared/tabs'
import { MAX_PREVIEW_GROUPS, previewGroups, TIDY_MIN_TODAY, tidyGroups, topicLabel, type TidyGroup } from '../../../shared/tidy'
import { clu } from '../../common/clu'
import { BroomIcon } from '../../common/icons'
import { stateMirror } from '../../common/store'
import { useCluState } from '../../common/useCluState'
import './tidy.css'

/** A group's marker: a short bar, as a run of tabs side by side in Today (Tidy creates no folder). */
const RunMarker = () => <span aria-hidden="true" className="clu-tidy-preview-run" />

function todayTabs(spaceId: string) {
  const s = stateMirror().get()
  return (s.spaces[spaceId]?.today ?? []).map((id) => ({ id, url: s.tabs[id]?.url ?? '', splitId: s.tabs[id]?.splitId ?? null }))
}

/** The proposed groups: the model's topics when the browser has a model, else the sidebar's site rules. Null when
 *  Today is already tidy. */
export async function proposeTidy(spaceId: string): Promise<TidyGroup[] | null> {
  const asked = await clu().tabs.tidyToday({ spaceId, preview: true })
  const today = todayTabs(spaceId)
  if (asked.ok && asked.value.status === 'preview') {
    const groups = previewGroups(asked.value.groups, today.map((t) => t.id))
    return groups.length > 1 ? groups : null
  }
  if (asked.ok && asked.value.status === 'unchanged') return null
  return tidyGroups(today)
}

/** Moves Today into the groups' order: the tabs still in Today, then any opened since, in their own order. */
export function applyTidy(spaceId: string, groups: readonly TidyGroup[]): void {
  const today = todayTabs(spaceId).map((t) => t.id)
  const live = new Set(today)
  const ordered = groups.flatMap((g) => g.tabIds).filter((id) => live.has(id))
  const listed = new Set(ordered)
  const order = [...ordered, ...today.filter((id) => !listed.has(id))]
  if (order.every((id, i) => id === today[i])) return
  void clu().tabs.bulk({ tabIds: order.slice(0, MAX_BULK), action: 'move', target: { section: 'today', spaceId, index: 0 }, tidy: true })
}

export function TidyButton({ spaceId, count }: { spaceId: string; count: number }) {
  const on = useCluState((s) => aiOn(s.settings.global, AI.tidyTabs))
  // The preview card is held for this release (beta.tidyPreview reads off): the broom then tidies at once.
  const previewOn = useCluState((s) => s.settings.global['beta.tidyPreview'] === true)
  const titles = useCluState((s) => s.tabs)
  const [preview, setPreview] = useState<TidyGroup[] | null>(null)
  const [busy, setBusy] = useState(false)
  /** The card's top in the tab list: just under the Today divider, measured when the broom opens it. */
  const [top, setTop] = useState(0)
  const card = useRef<HTMLDivElement>(null)
  // A space switch drops a preview made for the other space.
  useEffect(() => setPreview(null), [spaceId])
  useEffect(() => {
    if (preview) card.current?.querySelector<HTMLButtonElement>('[data-tidy-apply]')?.focus({ preventScroll: true })
  }, [preview])
  if (!on || (count < TIDY_MIN_TODAY && !preview)) return null
  const open = async (button: HTMLElement) => {
    if (busy) return
    const list = button.parentElement
    const divider = list?.querySelector<HTMLElement>('.clu-today-divider')
    setTop(list && divider ? divider.getBoundingClientRect().bottom - list.getBoundingClientRect().top + list.scrollTop : 0)
    setBusy(true)
    try {
      const groups = await proposeTidy(spaceId)
      if (!previewOn) {
        if (groups) applyTidy(spaceId, groups)
        return
      }
      setPreview(groups)
    } finally {
      setBusy(false)
    }
  }
  const tidy = () => {
    if (preview) applyTidy(spaceId, preview)
    setPreview(null)
  }
  const shown = preview?.slice(0, MAX_PREVIEW_GROUPS) ?? []
  const folded = preview ? preview.slice(MAX_PREVIEW_GROUPS).reduce((n, g) => n + g.tabIds.length, 0) : 0
  return (
    <>
      <button type="button" className="clu-today-tidy" data-tidy-today="true" aria-label="Tidy Today" aria-expanded={!!preview} disabled={busy} onClick={(e) => void open(e.currentTarget)}>
        <BroomIcon />
        Tidy
      </button>
      {preview ? (
        <div
          ref={card}
          className="clu-tidy-preview"
          role="dialog"
          aria-label="Tidy Tabs preview"
          data-tidy-preview=""
          style={{ top }}
          onKeyDown={(e) => {
            if (e.key === 'Escape') {
              e.preventDefault()
              setPreview(null)
            }
          }}
        >
          <div className="clu-tidy-preview-title">Tidy Tabs preview</div>
          <div className="clu-tidy-preview-note">Sorts Today into this order. No folders are made.</div>
          {shown.map((g, i) => (
            <div key={`${g.topic}:${i}`} className="clu-tidy-preview-group" data-tidy-group={g.topic}>
              <div className="clu-tidy-preview-row">
                <RunMarker />
                <span className="clu-tidy-preview-name">{topicLabel(g.topic)}</span>
                <span className="clu-tidy-preview-count">{g.tabIds.length}</span>
              </div>
              {i === 0
                ? g.tabIds.slice(0, 2).map((id) => {
                    const tab = titles[id]
                    const title = (tab?.titleOverride || tab?.title || tab?.url || '').slice(0, 200)
                    return (
                      <div key={id} className="clu-tidy-preview-tab">
                        {title}
                      </div>
                    )
                  })
                : null}
            </div>
          ))}
          {folded > 0 ? <div className="clu-tidy-preview-more">{folded === 1 ? '1 more tab' : `${folded} more tabs`}</div> : null}
          <div className="clu-tidy-preview-actions">
            <button type="button" className="clu-tidy-preview-cancel" onClick={() => setPreview(null)}>
              Cancel
            </button>
            <button type="button" className="clu-tidy-preview-apply" data-tidy-apply="" onClick={tidy}>
              Tidy
            </button>
          </div>
        </div>
      ) : null}
    </>
  )
}
