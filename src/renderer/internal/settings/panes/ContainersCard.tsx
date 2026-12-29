// Containers of the picked profile: their names and colors, clearing and removing
// one with its cookies and site data, the sites that always open in one, and what each space's new tabs open in.
import { useRef, useState } from 'react'
import { containerHost, MAX_CONTAINER_NAME, MAX_CONTAINERS, type ContainerSite, type ContainerState } from '../../../../shared/containers'
import { GROUP_COLORS, nextGroupColor, nextGroupName, type GroupColor } from '../../../../shared/groups'
import type { IpcResult } from '../../../../shared/ipc'
import { clu } from '../../../common/clu'
import { Button, Card, Input, Row, Select } from '../../../common/controls'
import { useCluState } from '../../../common/useCluState'
import '../../../ui/tabs/groups.css'
import { Heading } from './parts'

const NO_CONTAINERS: ContainerState[] = []
const NO_SITES: ContainerSite[] = []
const colorName = (c: GroupColor) => c[0]?.toUpperCase() + c.slice(1)
type SpaceRow = { id: string; name: string; containerId: string | null }
const sameJson = (a: unknown, b: unknown) => JSON.stringify(a) === JSON.stringify(b)

function NameField({ container, onRename }: { container: ContainerState; onRename: (name: string) => void }) {
  const [draft, setDraft] = useState<string | null>(null)
  // Enter commits and may blur the field too: the ref keeps that to one write.
  const pending = useRef<string | null>(null)
  pending.current = draft
  const commit = () => {
    const name = pending.current?.trim()
    pending.current = null
    setDraft(null)
    if (name && name !== container.name) onRename(name)
  }
  return (
    <Input
      aria-label={`Name of ${container.name}`}
      value={draft ?? container.name}
      maxLength={MAX_CONTAINER_NAME}
      onChange={(e) => setDraft(e.target.value)}
      onBlur={commit}
      onKeyDown={(e) => {
        if (e.key === 'Enter') commit()
        if (e.key === 'Escape') setDraft(null)
      }}
    />
  )
}

export function ContainersCard({ profileId }: { profileId: string }) {
  const containers = useCluState((s) => s.containers[profileId] ?? NO_CONTAINERS)
  const sites = useCluState((s) => s.containerSites[profileId] ?? NO_SITES)
  const spaces = useCluState<SpaceRow[]>(
    (s) => Object.values(s.spaces).filter((sp) => sp.profileId === profileId && !sp.ephemeral).map((sp) => ({ id: sp.id, name: sp.name, containerId: sp.containerId ?? null })),
    sameJson
  )
  const [asking, setAsking] = useState<{ id: string; what: 'clear' | 'remove' } | null>(null)
  const [site, setSite] = useState('')
  const [siteIn, setSiteIn] = useState('')
  const [error, setError] = useState<string | null>(null)
  const run = async (call: Promise<IpcResult<unknown>>, text = 'The container could not be changed.') => {
    setError(null)
    const r = await call
    if (!r.ok) setError(text)
    return r.ok
  }
  const add = () =>
    void run(clu().containers.create({ profileId, name: nextGroupName(containers.map((c) => c.name), 'Container'), color: nextGroupColor(containers.map((c) => c.color)) }), 'The container could not be added.')
  const target = containers.find((c) => c.id === siteIn)?.id ?? containers[0]?.id
  const addSite = async () => {
    if (!target) return
    if (!containerHost(site)) return setError('Type a site’s address, such as example.com.')
    if (await run(clu().containers.setSite({ profileId, site, containerId: target }), 'The site could not be added.')) setSite('')
  }
  const confirm = () => {
    if (!asking) return
    const p = { profileId, containerId: asking.id }
    setAsking(null)
    void run(asking.what === 'remove' ? clu().containers.remove(p) : clu().containers.clearData(p))
  }
  const options = containers.map((c) => (
    <option key={c.id} value={c.id}>
      {c.name}
    </option>
  ))
  return (
    <section className="clu-sw-containers" aria-labelledby="clu-sw-containers-title">
      <Heading>
        <span id="clu-sw-containers-title">Containers</span>
      </Heading>
      <p className="clu-sw-containers-note">Tabs in a container keep their own cookies and site data, so you can be signed in to one site twice.</p>
      <Card>
        {containers.map((c) =>
          asking?.id === c.id ? (
            <div key={c.id} className="clu-group-row clu-sw-container-ask" role="alertdialog" aria-label={asking.what === 'remove' ? `Remove ${c.name}` : `Clear ${c.name}`}>
              <span>{asking.what === 'remove' ? `Remove ${c.name} and delete its cookies and site data?` : `Delete all cookies and site data in ${c.name}?`}</span>
              <Button autoFocus onClick={() => setAsking(null)}>
                Cancel
              </Button>
              <Button variant="danger" onClick={confirm}>
                {asking.what === 'remove' ? 'Remove' : 'Clear'}
              </Button>
            </div>
          ) : (
            <div key={c.id} className="clu-group-row clu-sw-container" data-container-row={c.id}>
              <span className="clu-group-dot" data-group-color={c.color} aria-hidden="true" />
              <NameField container={c} onRename={(name) => void run(clu().containers.update({ profileId, containerId: c.id, name }))} />
              <Select aria-label={`Color of ${c.name}`} value={c.color} onChange={(e) => void run(clu().containers.update({ profileId, containerId: c.id, color: e.target.value as GroupColor }))}>
                {GROUP_COLORS.map((color) => (
                  <option key={color} value={color}>
                    {colorName(color)}
                  </option>
                ))}
              </Select>
              <Button aria-label={`Clear data of ${c.name}`} onClick={() => setAsking({ id: c.id, what: 'clear' })}>
                Clear…
              </Button>
              <Button aria-label={`Remove ${c.name}`} onClick={() => setAsking({ id: c.id, what: 'remove' })}>
                Remove…
              </Button>
            </div>
          )
        )}
        <Row label={containers.length === 0 ? 'No containers yet' : ''}>
          <Button disabled={containers.length >= MAX_CONTAINERS} onClick={add}>
            Add Container
          </Button>
        </Row>
      </Card>
      {error && (
        <p className="clu-settings-error" role="alert">
          {error}
        </p>
      )}
      {containers.length > 0 && (
        <>
          <h3 className="clu-sw-containers-sub">New tabs of a space open in</h3>
          <Card>
            {spaces.map((sp) => (
              <Row key={sp.id} label={sp.name} htmlFor={`clu-sw-container-${sp.id}`}>
                <Select id={`clu-sw-container-${sp.id}`} value={sp.containerId ?? ''} onChange={(e) => void run(clu().containers.setSpaceDefault({ spaceId: sp.id, containerId: e.target.value || null }))}>
                  <option value="">No Container</option>
                  {options}
                </Select>
              </Row>
            ))}
          </Card>
          <h3 className="clu-sw-containers-sub">Sites that always open in a container</h3>
          <Card>
            {sites.map((r) => (
              <Row key={r.host} label={r.host}>
                <span className="clu-sw-container-controls">
                  <Select aria-label={`Container for ${r.host}`} value={r.containerId} onChange={(e) => void run(clu().containers.setSite({ profileId, site: r.host, containerId: e.target.value }))}>
                    {options}
                  </Select>
                  <Button aria-label={`Remove ${r.host}`} onClick={() => void run(clu().containers.setSite({ profileId, site: r.host, containerId: null }))}>
                    Remove
                  </Button>
                </span>
              </Row>
            ))}
            <form
              className="clu-group-row clu-sw-container-site"
              onSubmit={(e) => {
                e.preventDefault()
                void addSite()
              }}
            >
              <Input aria-label="Site" placeholder="example.com" value={site} maxLength={300} onChange={(e) => setSite(e.target.value)} />
              <Select aria-label="Container for the site" value={target ?? ''} onChange={(e) => setSiteIn(e.target.value)}>
                {options}
              </Select>
              <Button type="submit" disabled={site.trim() === ''}>
                Add
              </Button>
            </form>
          </Card>
        </>
      )}
    </section>
  )
}
