// The picked profile's own search engines: the ones it added, each with
// its site and Remove, and a form that adds one. Chromium's own engines stay in the picker above.
import { useState } from 'react'
import type { ProfileEngine } from '../../../../shared/ipc/data'
import { clu } from '../../../common/clu'
import { Button, Input, Row } from '../../../common/controls'
import { readProfileSettings } from '../../../settings-sections/data/parts/profileSettings'

const REFUSED: Record<string, string> = {
  'engine-url': 'Type the engine’s web address with %s where the search words go, such as https://example.com/search?q=%s.',
  'engine-cap': 'This profile has as many search engines as Rio lists. Remove one to add another.',
  'engine-in-use': 'This is the profile’s search engine. Pick another one first.'
}

export function SearchEngineRows({ profileId, engines, inUse }: { profileId: string; engines: readonly ProfileEngine[]; inUse: string | undefined }) {
  const [name, setName] = useState('')
  const [url, setUrl] = useState('')
  const [problem, setProblem] = useState<string | null>(null)
  const own = engines.filter((e) => e.own).sort((a, b) => a.name.localeCompare(b.name))
  const add = async () => {
    if (!url.includes('%s')) return setProblem(REFUSED['engine-url'] ?? null)
    const r = await clu().settings.addEngine({ profileId, name: name.trim(), url: url.trim() })
    setProblem(r.ok ? null : (REFUSED[r.error.reason ?? ''] ?? 'The search engine could not be added.'))
    if (!r.ok) return
    setName('')
    setUrl('')
    void readProfileSettings(profileId)
  }
  const remove = async (engine: ProfileEngine) => {
    const r = await clu().settings.removeEngine({ profileId, engineId: engine.id })
    setProblem(r.ok ? null : (REFUSED[r.error.reason ?? ''] ?? 'The search engine could not be removed.'))
    void readProfileSettings(profileId)
  }
  return (
    <>
      {own.map((e) => (
        <Row key={e.id} label={e.name} hint={e.id === inUse ? `${e.site ?? ''} · in use` : e.site}>
          <Button aria-label={`Remove ${e.name}`} disabled={e.id === inUse} onClick={() => void remove(e)}>
            Remove
          </Button>
        </Row>
      ))}
      <form
        className="clu-group-row clu-sw-engine-form"
        aria-label="Add a search engine"
        onSubmit={(e) => {
          e.preventDefault()
          void add()
        }}
      >
        <span className="clu-group-label">Add a search engine</span>
        <Input aria-label="Name of the search engine" placeholder="Name" value={name} maxLength={80} onChange={(e) => setName(e.target.value)} />
        <Input aria-label="Address of the search engine" placeholder="https://example.com/search?q=%s" value={url} maxLength={2048} spellCheck={false} autoCapitalize="off" onChange={(e) => setUrl(e.target.value)} />
        <Button type="submit" aria-label="Add search engine" disabled={!url.trim()}>
          Add
        </Button>
        {problem && (
          <p className="clu-settings-error" role="alert">
            {problem}
          </p>
        )}
      </form>
    </>
  )
}
