// Page translation's panel: from and to, Translate or Show Original, why a page can't be
// translated on this Mac, and the always, never and never-here rules. The work happens on the Mac.
import { useEffect, useState } from 'react'
import { languageName } from '../../../shared/reading'
import { readingPageId, translationOf, type TranslationState } from '../../../shared/state/reading'
import type { TranslateRule } from '../../../shared/ipc/reading'
import { displayHost } from '../../../shared/url'
import { clu } from '../../common/clu'
import { Button, Select, Toggle } from '../../common/controls'
import { invoke } from '../../common/invoke'
import { useCluState } from '../../common/useCluState'
import { closeInstance, type SurfaceProps } from '../core/types'
import { ReadingPanel } from './ReadingPanel'

const WIDTH = 284

/** The sentence under the languages, null when there is nothing to say. */
export function problemText(t: Pick<TranslationState, 'problem' | 'source' | 'target'>): string | null {
  const from = languageName(t.source)
  const to = languageName(t.target)
  switch (t.problem) {
    case 'old-macos':
      return 'Translating pages needs macOS 26 or later.'
    case 'not-installed':
      return `${from} and ${to} aren’t both on this Mac yet. Add them under Translation Languages in System Settings, then try again.`
    case 'unsupported':
      return `This Mac can’t translate ${from} to ${to}.`
    case 'no-text':
      return 'There is no text to translate on this page.'
    case 'failed':
      return 'The translation stopped before the end.'
    default:
      return null
  }
}

const byName = (a: string, b: string) => languageName(a).localeCompare(languageName(b))

function LanguageSelect({ label, value, languages, onChange }: { label: string; value: string; languages: readonly string[]; onChange: (tag: string) => void }) {
  // The page's own language may be one the Mac doesn't list; it stays selectable so the row says what the page is in.
  const all = [...new Set(value ? [...languages, value] : languages)].sort(byName)
  return (
    <label className="clu-translate-language">
      <span>{label}</span>
      <Select aria-label={label} value={value} onChange={(e) => onChange(e.currentTarget.value)}>
        {value ? null : (
          <option value="" disabled>
            Choose a language
          </option>
        )}
        {all.map((tag) => (
          <option key={tag} value={tag}>
            {languageName(tag)}
          </option>
        ))}
      </Select>
    </label>
  )
}

export function TranslatePopover({ instance, windowId }: SurfaceProps) {
  const id = instance.instanceId
  const tabId = useCluState((s) => readingPageId(s, windowId))
  const t = useCluState((s) => translationOf(s, windowId))
  const url = useCluState((s) => s.windows[windowId]?.mini?.url ?? (tabId ? s.tabs[tabId]?.url : undefined) ?? '')
  const [languages, setLanguages] = useState<readonly string[]>([])
  // What the person picked here, until they translate; the page's own answer otherwise.
  const [picked, setPicked] = useState<{ source?: string; target?: string }>({})
  const gone = !tabId || !t
  useEffect(() => {
    if (gone) closeInstance(id)
  }, [gone, id])
  useEffect(() => {
    let live = true
    void invoke(clu().translate.languages({})).then((r) => {
      if (live && r.ok) setLanguages(r.value.languages)
    })
    return () => {
      live = false
    }
  }, [])
  if (!tabId || !t) return null

  const source = picked.source ?? t.source ?? ''
  const target = picked.target ?? t.target
  const changed = source !== (t.source ?? '') || target !== t.target
  const busy = t.status === 'translating'
  const done = t.status === 'translated' && !changed
  const problem = changed ? null : problemText(t)
  const start = () => {
    setPicked({})
    void clu().translate.start({ tabId, ...(source ? { source } : {}), target })
  }
  const rule = (name: TranslateRule, on: boolean) => void clu().translate.setRule({ tabId, rule: name, on })
  const page = languageName(t.source)
  const canStart = !!source && source !== target && t.problem !== 'old-macos'
  return (
    <ReadingPanel instance={instance} windowId={windowId} label="Translate page" width={WIDTH}>
      <div className="clu-reading-body">
        {t.problem === 'old-macos' ? null : (
          <div className="clu-translate-languages">
            <LanguageSelect label="From" value={source} languages={languages} onChange={(v) => setPicked((p) => ({ ...p, source: v }))} />
            <LanguageSelect label="To" value={target} languages={languages} onChange={(v) => setPicked((p) => ({ ...p, target: v }))} />
          </div>
        )}
        {problem ? (
          <p role="status" className="clu-reading-note" data-problem={t.problem ?? undefined}>
            {problem}
          </p>
        ) : null}
        {busy ? <div role="progressbar" aria-label="Translating" aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round(t.progress * 100)} className="clu-translate-bar" style={{ ['--done' as string]: t.progress }} /> : null}
        {t.problem === 'old-macos' ? null : (
          <div className="clu-translate-buttons">
            {t.problem === 'not-installed' && !changed ? <Button onClick={() => void clu().translate.openLanguageSettings({})}>Open System Settings</Button> : null}
            {busy || t.status === 'translated' ? <Button onClick={() => void clu().translate.showOriginal({ tabId })}>Show Original</Button> : null}
            {busy || done ? null : (
              <Button variant="primary" disabled={!canStart} onClick={start}>
                {t.problem && !changed ? 'Try Again' : 'Translate'}
              </Button>
            )}
          </div>
        )}
        <p className="clu-reading-note" data-private>
          {t.problem === 'old-macos' ? 'Rio translates on the Mac itself and sends no page text anywhere.' : 'Translated on this Mac. The page’s text stays here.'}
        </p>
      </div>
      {t.problem === 'old-macos' ? null : (
        <div className="clu-translate-rules">
          {t.source ? (
            <>
              <div>
                <span>Always translate {page}</span>
                <Toggle label={`Always translate ${page}`} checked={t.alwaysLanguage} onChange={(on) => rule('always-language', on)} />
              </div>
              <div>
                <span>Never translate {page}</span>
                <Toggle label={`Never translate ${page}`} checked={t.neverLanguage} onChange={(on) => rule('never-language', on)} />
              </div>
            </>
          ) : null}
          <div>
            <span title={displayHost(url)}>Never on {displayHost(url)}</span>
            <Toggle label={`Never translate ${displayHost(url)}`} checked={t.neverSite} onChange={(on) => rule('never-site', on)} />
          </div>
        </div>
      )}
    </ReadingPanel>
  )
}
