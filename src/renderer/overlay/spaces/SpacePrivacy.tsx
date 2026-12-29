// Privacy per space (beta.spacePrivacy): rows in the space editor that apply at once and are
// stored with the space. Keep no history (tabs in the space leave no visits) and Archive tabs after (the profile's
// time, or one for this space). Block third-party cookies stays stored but gets no row until the browser enforces it, so
// the editor never offers a protection it does not give. Allow agents has its switch in Settings > Agents. Hidden while
// the switch is off.
import { useState } from 'react'
import { ARCHIVE_NEVER } from '../../../shared/archive'
import { DEFAULT_SPACE_PRIVACY, type SpacePrivacy } from '../../../shared/state/spaces'
import type { Json } from '../../../shared/types'
import { clu } from '../../common/clu'
import { Card, Row, Select, Toggle } from '../../common/controls'
import { invoke } from '../../common/invoke'
import { useCluState } from '../../common/useCluState'

/** The beta switch (registered in settings.ts, default false). */
export const SPACE_PRIVACY_KEY = 'beta.spacePrivacy'
export const spacePrivacyOn = (global: Readonly<Record<string, Json | undefined>> | undefined): boolean => global?.[SPACE_PRIVACY_KEY] === true

const ARCHIVE_CHOICES: { hours: SpacePrivacy['archiveAfterHours']; label: string }[] = [
  { hours: 0, label: 'Profile setting' },
  { hours: 12, label: '12 hours' },
  { hours: 24, label: '24 hours' },
  { hours: 168, label: '7 days' },
  { hours: 720, label: '30 days' },
  { hours: ARCHIVE_NEVER, label: 'Never' }
]

/** The space's privacy with junk fields read as the defaults. */
export function readPrivacy(raw: unknown): SpacePrivacy {
  const p = (raw && typeof raw === 'object' ? raw : {}) as Partial<Record<keyof SpacePrivacy, unknown>>
  const bool = (v: unknown, d: boolean) => (typeof v === 'boolean' ? v : d)
  const hours = ARCHIVE_CHOICES.find((c) => c.hours === p.archiveAfterHours)?.hours ?? 0
  return {
    blockThirdPartyCookies: bool(p.blockThirdPartyCookies, DEFAULT_SPACE_PRIVACY.blockThirdPartyCookies),
    keepNoHistory: bool(p.keepNoHistory, DEFAULT_SPACE_PRIVACY.keepNoHistory),
    archiveAfterHours: hours,
    allowAgents: bool(p.allowAgents, DEFAULT_SPACE_PRIVACY.allowAgents)
  }
}

export function SpacePrivacyRows({ spaceId }: { spaceId: string }) {
  const on = useCluState((s) => spacePrivacyOn(s.settings.global))
  const stored = useCluState((s) => s.spaces[spaceId]?.privacy ?? null)
  /** A change on its way to the browser shows at once; the state patch that follows replaces it. */
  const [pending, setPending] = useState<Partial<SpacePrivacy>>({})
  if (!on) return null
  const privacy = { ...readPrivacy(stored), ...pending }
  const set = (patch: Partial<SpacePrivacy>) => {
    setPending((p) => ({ ...p, ...patch }))
    void invoke(clu().spaces.setPrivacy({ spaceId, ...patch })).then(() => {
      // Done or refused, the stored value is the truth from here.
      setPending((p) => Object.fromEntries(Object.entries(p).filter(([k]) => !(k in patch))) as Partial<SpacePrivacy>)
    })
  }
  return (
    <div className="clu-editor-section" data-space-privacy>
      <span className="clu-editor-label" id="clu-editor-privacy">
        Privacy
      </span>
      <Card role="group" aria-labelledby="clu-editor-privacy">
        <Row label="Keep no history">
          <Toggle label="Keep no history" checked={privacy.keepNoHistory} onChange={(v) => set({ keepNoHistory: v })} />
        </Row>
        <Row label="Archive tabs after" htmlFor="clu-editor-archive">
          <Select
            id="clu-editor-archive"
            value={String(privacy.archiveAfterHours)}
            onChange={(e) => {
              const hours = ARCHIVE_CHOICES.find((c) => String(c.hours) === e.currentTarget.value)?.hours
              if (hours !== undefined) set({ archiveAfterHours: hours })
            }}
          >
            {ARCHIVE_CHOICES.map((c) => (
              <option key={c.hours} value={String(c.hours)}>
                {c.label}
              </option>
            ))}
          </Select>
        </Row>
      </Card>
    </div>
  )
}
