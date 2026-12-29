// Advanced ▸ Filter lists: lists to block with besides the two Rio comes
// with, picked from the well-known ones or added by address. The browser reads each list and keeps it current; this
// shows how that goes.
import { useEffect, useMemo, useState } from 'react'
import { FILTER_LISTS_KEY, filterListsOf, KNOWN_LISTS, MAX_FILTER_LIST_URL, MAX_FILTER_LISTS, readFilterList, type FilterListEntry, type FilterListStatus } from '../../../../shared/filterLists'
import { clu } from '../../../common/clu'
import { Button, Card, Input, Row, Select, Toggle } from '../../../common/controls'
import { useCluState } from '../../../common/useCluState'
import { useSetting } from '../../../settings-sections/data/parts/useSetting'

const POLL_MS = 1000
const GROUPS = [...new Set(KNOWN_LISTS.map((l) => l.group))]

/** The line under a list's name. */
export function listNote(entry: FilterListEntry, status: FilterListStatus | undefined): string {
  if (!entry.on) return 'Off'
  if (!status || status.state === 'loading') return 'Reading the list…'
  const from = status.updatedAt === null ? '' : `, from ${new Date(status.updatedAt).toLocaleDateString(undefined, { month: 'short', day: 'numeric' })}`
  const count = `${status.filters.toLocaleString('en-US')} ${status.filters === 1 ? 'filter' : 'filters'}`
  if (status.state === 'failed') return status.filters ? `Couldn’t be updated. ${count} in use${from}.` : 'Rio can’t read this address, or it’s no filter list.'
  return status.updatedAt === null ? 'Reading the list…' : `${count}${from}`
}

const waiting = (entry: FilterListEntry, status: FilterListStatus | undefined) => entry.on && (!status || status.state === 'loading' || (status.state === 'ok' && status.updatedAt === null))

function useStatus(list: readonly FilterListEntry[], asked: number): Map<string, FilterListStatus> {
  const [rows, setRows] = useState<readonly FilterListStatus[]>([])
  useEffect(() => {
    if (!list.length) return
    let timer: number | undefined
    let gone = false
    const read = async () => {
      const r = await clu().blocking.listStatus()
      if (gone || !r.ok) return
      setRows(r.value)
      if (list.some((e) => waiting(e, r.value.find((s) => s.url === e.url)))) timer = window.setTimeout(() => void read(), POLL_MS)
    }
    void read()
    return () => {
      gone = true
      window.clearTimeout(timer)
    }
  }, [list, asked])
  return useMemo(() => new Map(rows.map((r) => [r.url, r])), [rows])
}

export function FilterListsSection() {
  const { value, error, set } = useSetting(FILTER_LISTS_KEY, 'global')
  const off = useCluState((s) => s.settings.global['blocking.enabled'] === false)
  const list = useMemo(() => filterListsOf(value), [value])
  const [asked, setAsked] = useState(0)
  const status = useStatus(list, asked)
  const [address, setAddress] = useState('')
  const [problem, setProblem] = useState<string | null>(null)
  const full = list.length >= MAX_FILTER_LISTS
  const save = (next: readonly FilterListEntry[]) => {
    setProblem(null)
    set([...next])
  }
  const add = (typed: string) => {
    const entry = readFilterList(typed, list)
    if (typeof entry === 'string') return setProblem(entry)
    setAddress('')
    save([...list, entry])
  }
  const said = problem ?? error
  const known = KNOWN_LISTS.filter((k) => !list.some((e) => e.url === k.url))
  return (
    <section aria-label="Filter lists" className="clu-sw-filter-lists">
      <Card>
        {list.map((e) => (
          <Row key={e.url} label={e.name} hint={listNote(e, status.get(e.url))}>
            <span className="clu-sw-container-controls" title={e.url}>
              <Button aria-label={`Remove ${e.name}`} onClick={() => save(list.filter((x) => x.url !== e.url))}>
                Remove
              </Button>
              <Toggle label={e.name} checked={e.on} disabled={off} onChange={(on) => save(list.map((x) => (x.url === e.url ? { ...x, on } : x)))} />
            </span>
          </Row>
        ))}
        <Row label="Add a well-known list" hint={list.length ? undefined : 'EasyList and EasyPrivacy come with Rio: they are the switches above.'}>
          <Select aria-label="Add a well-known list" value="" disabled={full || !known.length} onChange={(e) => e.target.value && add(e.target.value)}>
            <option value="">Choose…</option>
            {GROUPS.map((group) => (
              <optgroup key={group} label={group}>
                {known
                  .filter((k) => k.group === group)
                  .map((k) => (
                    <option key={k.url} value={k.url}>
                      {k.name} ({k.note})
                    </option>
                  ))}
              </optgroup>
            ))}
          </Select>
        </Row>
        <form
          className="clu-group-row clu-sw-container-site"
          onSubmit={(e) => {
            e.preventDefault()
            add(address)
          }}
        >
          <Input aria-label="Address of a list" placeholder="https://example.com/list.txt" value={address} maxLength={MAX_FILTER_LIST_URL} spellCheck={false} autoCapitalize="off" onChange={(e) => setAddress(e.target.value)} />
          <Button type="submit" disabled={!address.trim() || full}>
            Add
          </Button>
          {list.some((e) => e.on) && (
            <Button
              disabled={off}
              onClick={() =>
                void clu()
                  .blocking.updateLists()
                  .then(() => setAsked((n) => n + 1))
              }
            >
              Update Now
            </Button>
          )}
        </form>
      </Card>
      {said && (
        <p className="clu-settings-error" role="alert">
          {said}
        </p>
      )}
    </section>
  )
}
