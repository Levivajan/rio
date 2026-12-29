// Advanced ▸ My filters: the user's own filters as text, one a line. Save
// compiles them here (src/shared/myFilters.ts) and stores the text with the result, so a line Rio cannot use is named
// before anything is saved wrong.
import { useId, useMemo, useState } from 'react'
import { compileMyFilters, MAX_MY_FILTERS, MAX_MY_FILTERS_TEXT, MY_FILTERS_KEY, myFiltersText } from '../../../../shared/myFilters'
import type { Json } from '../../../../shared/types'
import { Button, Card } from '../../../common/controls'
import { useCluState } from '../../../common/useCluState'
import { useSetting } from '../../../settings-sections/data/parts/useSetting'

const MAX_NAMED = 5
const count = (n: number) => `${n.toLocaleString('en-US')} ${n === 1 ? 'filter' : 'filters'}`

/** What the filters come to: how many work, and the lines that do not. */
export function filterStatus({ used, unused }: { used: number; unused: number[] }): string {
  const works = used ? `${count(used)} in use.` : ''
  if (!unused.length) return works
  const named = unused.slice(0, MAX_NAMED).join(', ')
  const more = unused.length > MAX_NAMED ? ` and ${unused.length - MAX_NAMED} more` : ''
  return `${works} Rio can’t use ${unused.length === 1 ? 'line' : 'lines'} ${named}${more}.`.trim()
}

export function MyFiltersSection() {
  const { value, error, set } = useSetting(MY_FILTERS_KEY, 'global')
  const off = useCluState((s) => s.settings.global['blocking.enabled'] === false)
  const saved = myFiltersText(value)
  // Kept after a save, so a save the browser refuses loses nothing typed.
  const [draft, setDraft] = useState<string | null>(null)
  const id = useId()
  const text = draft ?? saved
  const changed = text !== saved
  const compiled = useMemo(() => compileMyFilters(saved), [saved])
  const next = useMemo(() => (changed ? compileMyFilters(text) : null), [changed, text])
  const tooMany = text.length > MAX_MY_FILTERS_TEXT ? `That’s more than ${MAX_MY_FILTERS_TEXT.toLocaleString('en-US')} characters. Remove some lines to save.` : (next?.used ?? 0) > MAX_MY_FILTERS ? `That’s more than ${count(MAX_MY_FILTERS)}. Remove some lines to save.` : null
  const problem = error ?? tooMany
  const save = () => {
    if (!off && next && !tooMany) set(next.value as Json)
  }
  return (
    <Card className="clu-sw-filters">
      <p id={`${id}-hint`} className="clu-sw-filters-hint">
        One a line: a site to block, such as <code>ads.example.com</code>, or a filter in the syntax EasyList uses. Start a line with <code>@@</code> to allow something. Pages open now follow when they reload.
      </p>
      <textarea
        aria-label="My filters"
        aria-describedby={`${id}-hint ${id}-status`}
        spellCheck={false}
        autoCapitalize="off"
        autoCorrect="off"
        rows={6}
        disabled={off}
        placeholder={'ads.example.com\n||example.com/banner\nexample.com##.newsletter'}
        value={text}
        onChange={(e) => setDraft(e.target.value)}
        onKeyDown={(e) => {
          if (e.key !== 'Enter' || !e.metaKey) return
          e.preventDefault()
          save()
        }}
      />
      <div className="clu-sw-filters-foot">
        <p id={`${id}-status`} className={problem ? 'clu-settings-status clu-settings-error' : 'clu-settings-status'} role={problem ? 'alert' : 'status'}>
          {problem ?? (off ? 'Off while blocking is off.' : filterStatus(next ?? compiled))}
        </p>
        <Button disabled={off || !changed || !!tooMany} onClick={save}>
          Save
        </Button>
      </div>
    </Card>
  )
}
