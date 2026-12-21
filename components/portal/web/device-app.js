// Apps installed on the Cardputer share their icons and launch action in Store and Applications.
import { request } from './api.js'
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

export function deviceIcon(app, cls) {
  const index = [...app.id].reduce((n, c) => n + c.charCodeAt(0), 0) % colours.length
  const path = app.path ?? unpack([app.icon || ''])
  return h('span', { class: cls + ' device-icon ' + colours[index], 'aria-hidden': 'true' },
    path ? icon(path, { size: 50, box: 256, fill: true }) : [...app.name][0])
}

// The service clients the Portal has. Others come with their apps, see extensions.js.
export const services = ['mail', 'nami', 'news', 'docker', 'ftp', 'ssh']
export const hasWebApp = id => services.includes(id) || extensions.has(id) || ['notes', 'paint', 'files', 'terminal'].includes(id)
// The apps whose accounts Settings lists: the service clients, then the apps that declared one.
export const accountApps = () => [...services, ...[...extensions].filter(([, d]) => d.account !== undefined).map(([id]) => id)]

export async function launchDeviceApp(id) {
  await request('POST', '/api/apps', { body: id })
  refresh()
}
