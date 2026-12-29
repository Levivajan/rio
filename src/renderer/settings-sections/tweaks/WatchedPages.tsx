// Watched pages in the app settings' Advanced tab (Notify Me of Changes): every page the chosen profile watches, the
// words to look for, how often Rio looks, and Stop.
import { useCallback, useEffect, useState } from 'react'
import { MAX_WATCH_LOOK_FOR, WATCH_EVERY, WATCH_EVERY_LABELS, type WatchedPage, type WatchEvery } from '../../../shared/watches'
import { clu } from '../../common/clu'
import { Button, Card, Input, Row, Select } from '../../common/controls'
import { invoke } from '../../common/invoke'
import { ProfilePicker } from '../data/parts/fields'
import { useSettingsProfile } from '../data/parts/profile'
import './site-tweaks.css'

export function WatchedPagesSection() {
  const { options, profileId } = useSettingsProfile()
  if (!profileId) return null
  return (
    <div className="clu-site-tweaks">
      {options.length > 1 && (
        <Card>
          <ProfilePicker hint="Whose watched pages to show." />
        </Card>
      )}
      <WatchedPageList key={profileId} profileId={profileId} />
    </div>
  )
}

const keyOf = (p: WatchedPage) => `${p.container} ${p.url}`

function hostOf(url: string): string {
  try {
    return new URL(url).host
  } catch {
    return url
  }
}

export function WatchedPageList({ profileId }: { profileId: string }) {
  const [pages, setPages] = useState<readonly WatchedPage[] | null>(null)
  const [error, setError] = useState<string | null>(null)
  const load = useCallback(async () => {
    const r = await invoke(clu().watches.list({ profileId }))
    if (r.ok) setPages(Array.isArray(r.value) ? r.value : [])
    else {
      setPages((was) => was ?? [])
      setError('The watched pages could not be read.')
    }
  }, [profileId])
  // Pages are added in the browser's windows: coming back to this one reads the list again.
  useEffect(() => {
    void load()
    const again = () => void load()
    window.addEventListener('focus', again)
    return () => window.removeEventListener('focus', again)
  }, [load])
  const change = async (page: WatchedPage, next: Partial<Pick<WatchedPage, 'lookFor' | 'every'>>) => {
    setError(null)
    const { url, container, lookFor, every } = { ...page, ...next }
    const r = await invoke(clu().watches.update({ profileId, url, container, lookFor, every }))
    if (!r.ok) setError('That page could not be changed.')
    await load()
  }
  const stop = async ({ url, container }: WatchedPage) => {
    setError(null)
    const r = await invoke(clu().watches.remove({ profileId, url, container }))
    if (!r.ok) setError('Rio could not stop watching that page.')
    await load()
  }
  if (pages === null) return null
  return (
    <>
      {error && (
        <p className="clu-site-tweaks-error" role="alert">
          {error}
        </p>
      )}
      {pages.length === 0 ? (
        <Card>
          <Row label={<span className="clu-settings-empty">No watched pages. On a page, choose View, Notify Me of Changes.</span>} />
        </Card>
      ) : (
        <ul className="clu-group clu-settings-list" aria-label="Watched pages">
          {pages.map((p) => (
            <WatchedPageItem key={keyOf(p)} page={p} onChange={(next) => void change(p, next)} onStop={() => void stop(p)} />
          ))}
        </ul>
      )}
    </>
  )
}

function WatchedPageItem({ page, onChange, onStop }: { page: WatchedPage; onChange: (next: Partial<Pick<WatchedPage, 'lookFor' | 'every'>>) => void; onStop: () => void }) {
  const name = page.title || hostOf(page.url)
  const [words, setWords] = useState<string | null>(null)
  const save = () => {
    if (words !== null && words.trim() !== page.lookFor) onChange({ lookFor: words.trim() })
    setWords(null)
  }
  return (
    <li className="clu-group-row clu-watched-page">
      <div className="clu-group-row-text">
        <span className="clu-group-row-label clu-site-tweak-site" title={page.url}>
          {name}
        </span>
        <span className="clu-group-row-hint clu-site-tweak-detail">{[page.title ? hostOf(page.url) : '', page.containerName].filter(Boolean).join(' · ')}</span>
      </div>
      <Input
        aria-label={`Words to look for on ${name}`}
        placeholder="Any change"
        value={words ?? page.lookFor}
        maxLength={MAX_WATCH_LOOK_FOR}
        onChange={(e) => setWords(e.target.value)}
        onBlur={save}
        onKeyDown={(e) => {
          if (e.key === 'Enter') save()
        }}
      />
      <Select aria-label={`How often Rio looks at ${name}`} value={String(page.every)} onChange={(e) => onChange({ every: Number(e.target.value) as WatchEvery })}>
        {WATCH_EVERY.map((m) => (
          <option key={m} value={String(m)}>
            {WATCH_EVERY_LABELS[m]}
          </option>
        ))}
      </Select>
      <Button aria-label={`Stop watching ${name}`} onClick={onStop}>
        Stop
      </Button>
    </li>
  )
}
