// Apps installed on the Cardputer share their icons and launch action in Store, Applications and search.
import { get, request } from './api.js'
import { refresh } from './device.js'
import { h, icon } from './dom.js'
import { extensions } from './extensions.js'

// Packed GFX paths contain only absolute moves, lines and quadratic curves.
export function unpack(parts) {
  if (!Array.isArray(parts)) return ''
  const data = parts.join('')
  if (data.length > 684) return ''
  let raw
  try { raw = atob(data) } catch { return '' }
  let d = ''
  for (let i = 0; i < raw.length;) {
    const b = raw.charCodeAt(i++), op = b >> 6, n = b & 63
    if (!op) return !n && i === raw.length ? d : ''
    const end = i + n * (op === 3 ? 4 : 2)
    if (end > raw.length || !n || (op === 1 && n !== 1)) return ''
    d += ' MLQ'[op]
    while (i < end) d += raw.charCodeAt(i++) + ' '
  }
  return ''
}

const colours = ['blue', 'green', 'violet', 'pink', 'orange', 'cyan']

// The colour icons that the Cardputer's launcher has too, by app ID.
let colour = null
export const colourIcons = () => colour ??= get('/app-icons.json').catch(() => { colour = null; return {} })

// The colour icon on a dark tile, or the plain one that the app brings itself.
export function deviceIcon(app, cls, svg) {
  if (svg) return h('span', { class: cls + ' colour-icon', 'aria-hidden': 'true' },
    h('img', { src: 'data:image/svg+xml,' + encodeURIComponent(svg), alt: '' }))
  const index = [...app.id].reduce((n, c) => n + c.charCodeAt(0), 0) % colours.length
  const path = app.path ?? unpack([app.icon || ''])
  return h('span', { class: cls + ' device-icon ' + colours[index], 'aria-hidden': 'true' },
    path ? icon(path, { size: 50, box: 256, fill: true }) : [...app.name][0])
}

export const hasWebApp = id => extensions.has(id) || ['notes', 'paint', 'files', 'terminal',
  'calendar', 'flashcards', 'reader', 'radio', 'music', 'recorder', 'sushi'].includes(id)

// What the Cardputer's own launcher lists, which comes a few at a time.
export async function deviceApps() {
  const found = new Map()
  for (let offset = 0; ;) {
    const page = await get('/api/apps?offset=' + offset)
    for (const app of page.apps) found.set(app.id, app)
    if (!page.next) return found
    if (!Number.isInteger(page.next) || page.next <= offset || page.next > 200) throw Error('offset')
    offset = page.next
  }
}

export async function launchDeviceApp(id) {
  await request('POST', '/api/apps', { body: id })
  refresh()
}
