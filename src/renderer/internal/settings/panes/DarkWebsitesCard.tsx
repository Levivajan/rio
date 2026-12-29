// Advanced ▸ Dark websites (src/shared/darkPages.ts): the switch, and while it is on the sites that keep their own
// colors. Site controls adds the site of the page in front too.
import { useState } from 'react'
import { DARK_WEBSITES_KEY, LIGHT_SITES_KEY, lightSitesOf, readLightSite, withLightSite } from '../../../../shared/darkPages'
import { Button, Card, Input, Row } from '../../../common/controls'
import { useCluState } from '../../../common/useCluState'
import { useSetting } from '../../../settings-sections/data/parts/useSetting'
import { SwitchRow } from './parts'

export function DarkWebsitesCard() {
  const on = useCluState((s) => s.settings.global[DARK_WEBSITES_KEY] === true)
  const { value, error, set } = useSetting(LIGHT_SITES_KEY, 'global')
  const sites = lightSitesOf(value)
  const [text, setText] = useState('')
  const [problem, setProblem] = useState<string | null>(null)
  const add = () => {
    const site = readLightSite(text)
    if (!site) return setProblem('Type a site’s address, such as example.com.')
    const next = withLightSite(sites, site, true)
    if (!next) return setProblem('The list is full. Remove a site first.')
    setProblem(null)
    setText('')
    set(next)
  }
  const said = problem ?? error
  return (
    <section aria-label="Dark websites">
      <Card>
        <SwitchRow settingKey={DARK_WEBSITES_KEY} label="Show websites dark" note="While Rio looks dark, pages with no dark design of their own are drawn dark. Photos keep their colors." />
        {on
          ? sites.map((site) => (
              <Row key={site} label={site} hint="Keeps its own colors">
                <Button aria-label={`Remove ${site}`} onClick={() => set(withLightSite(sites, site, false) ?? [])}>
                  Remove
                </Button>
              </Row>
            ))
          : null}
        {on ? (
          <form
            className="clu-group-row clu-sw-container-site"
            onSubmit={(e) => {
              e.preventDefault()
              add()
            }}
          >
            <Input aria-label="Site to keep light" placeholder="example.com" value={text} maxLength={300} spellCheck={false} autoCapitalize="off" onChange={(e) => setText(e.target.value)} />
            <Button type="submit" disabled={text.trim() === ''}>
              Keep Light
            </Button>
          </form>
        ) : null}
      </Card>
      {said && (
        <p className="clu-settings-error" role="alert">
          {said}
        </p>
      )}
    </section>
  )
}
