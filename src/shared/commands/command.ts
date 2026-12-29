// The command module's commands.
import { entry } from './define'

export const commandCommands = [
  entry({ id: 'commandbar.newTab', title: 'New Tab', accelerator: 'Cmd+T', menu: 'File', route: 'router', variant: 'both' }),
  entry({ id: 'commandbar.editUrl', title: 'Open Location', accelerator: 'Cmd+L', menu: 'File', route: 'router', variant: 'both' }),
  // The bar on the assistant's own prompt (AI features ▸ which one), as Tab on its typed name; needs the Ask row on.
  entry({ id: 'commandbar.ask', title: 'Ask Assistant…', aliases: ['Ask AI', 'Ask ChatGPT', 'Ask Claude', 'Ask Grok'], accelerator: 'Cmd+Option+G', menu: 'File', route: 'menu', palette: true, variant: 'both' }),
  entry({ id: 'edit.copyUrl', title: 'Copy URL', accelerator: 'Cmd+Shift+C', menu: 'Edit', route: 'menu', palette: true, variant: 'both' }),
  entry({ id: 'edit.copyUrlMarkdown', title: 'Copy URL as Markdown', accelerator: 'Cmd+Shift+Option+C', menu: 'Edit', route: 'menu', palette: true, variant: 'both' }),
  // The clipboard's address, or a search for its text, in a new tab; the sidebar's empty-area menu has it too.
  entry({ id: 'edit.pasteAndGo', title: 'Paste and Go', aliases: ['Paste and Search'], accelerator: 'Cmd+Option+V', menu: 'Edit', route: 'menu', palette: true })
]
