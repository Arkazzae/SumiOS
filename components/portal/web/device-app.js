// Apps installed on the Cardputer share their icons and launch action in Store and Applications.
import { get, request } from './api.js'
import { refresh } from './device.js'
import { h, icon } from './dom.js'
import { extensions } from './extensions.js'
import { t } from './i18n.js'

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

export const hasWebApp = id => extensions.has(id) || ['notes', 'paint', 'files', 'terminal',
  'calendar', 'flashcards', 'reader'].includes(id)
// The apps whose accounts Settings lists: the ones whose window declared one.
export const accountApps = () => [...extensions].filter(([, d]) => d.account !== undefined).map(([id]) => id)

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

// From the menu of an app's own window. `say` shows why it did not open.
export async function runOnDevice(id, say, openApp) {
  say(t('launcherOpening', { name: t(id) }))
  try {
    await launchDeviceApp(id)
    say('')
    openApp('screen', 'resume')
  } catch (e) {
    say(t(e.word === 'portal' ? 'launcherPortal' : e.word === 'conflict' ? 'launcherAbsent'
      : e.status === 503 ? 'launcherBusy' : 'e_offline'), true)
  }
}
