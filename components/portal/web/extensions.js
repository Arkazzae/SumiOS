// The app windows that come with their apps, as the device lists them after pairing. Each one
// is a page of its own in a sandboxed frame; see ext-bridge.js for what it may ask.
import { get } from './api.js'
import { readDeclaration } from './ext-bridge.js'
import { nameApp } from './i18n.js'

export const extensions = new Map()
// Windows the Portal itself has. An extension never takes one of their ids.
const CORE = ['screen', 'files', 'notes', 'paint', 'store', 'settings', 'terminal', 'launcher',
  'mail', 'nami', 'news', 'docker', 'ftp', 'ssh']

export async function loadExtensions() {
  extensions.clear()
  let ids = []
  try { ids = (await get('/api/extensions'))?.extensions ?? [] } catch {}
  if (!Array.isArray(ids)) return
  await Promise.all(ids.slice(0, 16).map(async id => {
    if (typeof id !== 'string' || !/^[a-z0-9-]{1,15}$/.test(id) || CORE.includes(id)) return
    try {
      const res = await fetch('/x/' + id + '/portal.json', { cache: 'no-store', credentials: 'omit' })
      const declared = res.ok ? readDeclaration(id, await res.json()) : null
      if (declared && nameApp(id, declared)) extensions.set(id, declared)
    } catch {}
  }))
}

export const iconOf = id => extensions.has(id) ? `/x/${id}/icon.svg` : `/icons/${id}.svg`

// The account form of an app: the Portal's own fields, or the ones its window declared.
export function accountOf(id, builtin) {
  const declared = extensions.get(id)
  if (!declared) return builtin
  return declared.account === undefined ? null
    : { spec: declared.account, examples: declared.examples ?? {}, extension: true }
}
