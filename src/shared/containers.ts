// Containers: cookies and site data of their own inside one profile. The browser owns
// them (clu/browser/containers); the names, caps and the site-rule text live here.
import { GROUP_COLORS, type GroupColor } from './groups'

export const CONTAINER_COLORS = GROUP_COLORS
export type ContainerColor = GroupColor
export const MAX_CONTAINERS = 32
export const MAX_CONTAINER_NAME = 60
export const MAX_CONTAINER_SITES = 500

export interface ContainerState { id: string; name: string; color: ContainerColor }
/** A site that always opens in a container: `host` and its subdomains. */
export interface ContainerSite { host: string; containerId: string }

/** The host a typed site names, lower case without "www.", or null (NormalizeContainerHost() in
 *  clu_container_rules.cc): a full web URL or a bare host with a dot; "localhost" and IPv4 addresses count. */
export function containerHost(text: string): string | null {
  const v = text.trim().toLowerCase()
  if (!v || v.length > 253 + 16 || /[\s@]/.test(v)) return null
  let host: string
  try {
    const u = new URL(/^https?:\/\//.test(v) ? v : `https://${v}`)
    if (u.protocol !== 'https:' && u.protocol !== 'http:') return null
    host = u.hostname.replace(/^www\./, '').replace(/\.$/, '')
  } catch {
    return null
  }
  if (host.length === 0 || host.length > 253 || host.startsWith('[')) return null
  return host === 'localhost' || host.includes('.') ? host : null
}
