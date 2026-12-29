// Links ▸ Short names: words that open one address when typed whole in the command
// bar. Adding one checks it here, so what cannot work is said beside the fields.
import { useState } from 'react'
import { MAX_SHORT_NAME, MAX_SHORT_NAME_URL, MAX_SHORT_NAMES, readShortName, SHORT_NAMES_KEY, shortNamesOf, type ShortName } from '../../../../shared/shortNames'
import { Button, Card, Input, Row } from '../../../common/controls'
import { useSetting } from '../../../settings-sections/data/parts/useSetting'
import { Intro } from './parts'

export function ShortNamesCard() {
  const { value, error, set } = useSetting(SHORT_NAMES_KEY, 'global')
  const list = shortNamesOf(value)
  const [name, setName] = useState('')
  const [address, setAddress] = useState('')
  const [problem, setProblem] = useState<string | null>(null)
  const save = (next: readonly ShortName[]) => set([...next])
  const add = () => {
    const entry = readShortName(name, address, list)
    if (typeof entry === 'string') return setProblem(entry)
    setProblem(null)
    setName('')
    setAddress('')
    save([...list, entry].sort((a, b) => a.name.localeCompare(b.name)))
  }
  const said = problem ?? error
  return (
    <section aria-label="Short names" className="clu-sw-short-names">
      <Intro>Short names open an address you go to often: type “gh” in the command bar and press Return to open github.com.</Intro>
      <Card>
        {list.map((e) => (
          <Row key={e.name} label={e.name}>
            <span className="clu-sw-container-controls">
              <span className="clu-sw-short-name-url" title={e.url}>
                {e.url}
              </span>
              <Button aria-label={`Remove ${e.name}`} onClick={() => save(list.filter((x) => x.name !== e.name))}>
                Remove
              </Button>
            </span>
          </Row>
        ))}
        <form
          className="clu-group-row clu-sw-container-site"
          onSubmit={(e) => {
            e.preventDefault()
            add()
          }}
        >
          <Input aria-label="Short name" className="clu-sw-short-name-field" placeholder="gh" value={name} maxLength={MAX_SHORT_NAME} spellCheck={false} autoCapitalize="off" onChange={(e) => setName(e.target.value)} />
          <Input aria-label="Address" placeholder="github.com" value={address} maxLength={MAX_SHORT_NAME_URL} spellCheck={false} autoCapitalize="off" onChange={(e) => setAddress(e.target.value)} />
          <Button type="submit" disabled={!name.trim() || !address.trim() || list.length >= MAX_SHORT_NAMES}>
            Add
          </Button>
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
