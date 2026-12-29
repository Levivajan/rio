// Contract for tab groups and containers.
import { GROUP_COLORS } from '../groups'
import { MAX_BULK } from '../tabs'
import { id, str, z } from '../schema'
import { dropTarget } from './common'
import { defineCommand, out } from './define'

const color = () => z.enum(GROUP_COLORS)
const tabIds = () => z.array(id()).min(1).max(MAX_BULK)

export const groupsIpc = {
  /** A group of these rows of one space, in the given order, where the first of them in Today is (else the first).
   *  Without a name it is "Group N". Favorites and rows of other spaces are left out; `bad-target` when none is left. */
  'groups.create': defineCommand({ input: z.object({ tabIds: tabIds(), name: str(200).optional(), color: color().optional() }).strict(), output: out<{ groupId: string }>() }),
  'groups.update': defineCommand({ input: z.object({ groupId: id(), name: str(200).optional(), color: color().optional(), collapsed: z.boolean().optional() }).strict() }),
  /** The rows go to the end of the group, wherever they were in its space. */
  'groups.add': defineCommand({ input: z.object({ groupId: id(), tabIds: tabIds() }).strict() }),
  /** The rows leave their groups and land right after them. */
  'groups.removeTabs': defineCommand({ input: z.object({ tabIds: tabIds() }).strict() }),
  /** The whole group moves; `target.index` counts the list without its rows. Favorites refuse it. */
  'groups.move': defineCommand({ input: z.object({ groupId: id(), target: dropTarget(), drop: z.boolean().optional() }).strict() }),
  /** The group goes, its rows stay. */
  'groups.ungroup': defineCommand({ input: z.object({ groupId: id() }).strict() }),
  /** Its tabs go to the archive as one entry of the closed stack: Cmd+Shift+T brings the group back whole. */
  'groups.close': defineCommand({ input: z.object({ groupId: id() }).strict() }),

  /** Containers of `profileId`, or of the calling window's profile. All refuse a private profile. */
  'containers.create': defineCommand({
    input: z.object({ profileId: id().optional(), name: str(60), color: color().optional() }).strict(),
    output: out<{ containerId: string }>(),
    allow: ['ui', 'overlay', 'internal:settings']
  }),
  'containers.update': defineCommand({ input: z.object({ profileId: id().optional(), containerId: id(), name: str(60).optional(), color: color().optional() }).strict(), allow: ['ui', 'overlay', 'internal:settings'] }),
  /** Its tabs go back to the profile's own data and its cookies and site data are deleted. */
  'containers.remove': defineCommand({ input: z.object({ profileId: id().optional(), containerId: id() }).strict(), allow: ['ui', 'overlay', 'internal:settings'] }),
  /** Deletes its cookies, site data and cache; the container and its tabs stay, and open pages reload. */
  'containers.clearData': defineCommand({ input: z.object({ profileId: id().optional(), containerId: id() }).strict(), allow: ['ui', 'overlay', 'internal:settings'] }),
  /** The tabs load again in the container (null: the profile's own data), without their history. */
  'containers.setTabs': defineCommand({ input: z.object({ tabIds: tabIds(), containerId: id().nullable() }).strict() }),
  /** Sites that always open in a container; null forgets the rule. */
  'containers.setSite': defineCommand({ input: z.object({ profileId: id().optional(), site: str(300), containerId: id().nullable() }).strict(), allow: ['ui', 'overlay', 'internal:settings'] }),
  /** What a space's new tabs open in; null for the profile's own data. */
  'containers.setSpaceDefault': defineCommand({ input: z.object({ spaceId: id(), containerId: id().nullable() }).strict(), allow: ['ui', 'overlay', 'internal:settings'] }),
} as const
