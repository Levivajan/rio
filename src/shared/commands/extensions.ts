// Commands of the extensions module, as the command bar lists them. The blocking ones act on the active tab's site.
import { entry } from './define'

export const extensionsCommands = [
  entry({ id: 'blocking.turnOff', title: 'Turn Off Blocking on This Site', aliases: ['Turn off blocking on this site', 'Allow ads on this site'], menu: 'Tabs', route: 'menu', palette: true }),
  entry({ id: 'blocking.turnOn', title: 'Turn On Blocking on This Site', aliases: ['Turn on blocking on this site', 'Block ads on this site'], menu: 'Tabs', route: 'menu', palette: true }),
  // View ▸ Toggle Developer Mode: Site controls' Developer Mode row for the shown page's site, on ⌃D.
  entry({ id: 'devMode.toggle', title: 'Toggle Developer Mode', aliases: ['Developer Mode'], accelerator: 'Ctrl+D', menu: 'View', route: 'menu', palette: true }),
  // On a site in Developer Mode: whether each of its reloads skips the cache.
  entry({ id: 'devMode.toggleIgnoreCache', title: 'Toggle Refresh Without Cache', aliases: ['Disable cache', 'Ignore cache'], menu: 'View', route: 'menu', palette: true }),
  entry({ id: 'extensions.open', title: 'Open Extensions', aliases: ['Open extensions', 'Manage extensions'], accelerator: 'Cmd+E', menu: 'Window', route: 'menu', palette: true })
]
