// Commands of Reader and page translation.
import { entry } from './define'

export const readingCommands = [
  entry({ id: 'reader.toggle', title: 'Toggle Reader', aliases: ['Show Reader', 'Hide Reader', 'Reader mode'], accelerator: 'Cmd+Option+R', menu: 'View', route: 'menu', palette: true, variant: 'both' }),
  entry({ id: 'reader.look', title: 'Reader Text and Colors…', aliases: ['Reader font', 'Reader settings'], menu: 'View', route: 'menu', palette: true, variant: 'both' }),
  entry({ id: 'translate.page', title: 'Translate Page…', aliases: ['Translate this page', 'Translation'], accelerator: 'Cmd+Option+T', menu: 'View', route: 'menu', palette: true, variant: 'both' }),
  entry({ id: 'translate.original', title: 'Show Original Page', aliases: ['Undo translation', 'Show original language'], menu: 'View', route: 'menu', palette: true, variant: 'both' })
]
