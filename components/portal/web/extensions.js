// The app windows that come with their apps, as the device lists them after pairing. Each one
// is a page of its own in a sandboxed frame; see ext-bridge.js for what it may ask.
import { get } from './api.js'
import { extensionIdOk, grant, readDeclaration } from './ext-bridge.js'
import { nameApp } from './i18n.js'
import { SERVICES } from './services.js'

export const extensions = new Map()

export async function loadExtensions() {
  extensions.clear()
  let ids = [], folders
  try { ({ extensions: ids = [], folders } = await get('/api/extensions')) } catch {}
  if (!Array.isArray(ids)) return
  const found = await Promise.all(ids.slice(0, 16).map(async id => {
    if (!extensionIdOk(id)) return
    try {
      const res = await fetch('/x/' + id + '/portal.json', { cache: 'no-store', credentials: 'omit' })
      const declared = res.ok ? readDeclaration(id, await res.json()) : null
      if (declared && nameApp(id, declared)) return [id, grant(declared, folders)]
    } catch {}
  }))
  // In the device's order, and not in the one the answers came.
  for (const one of found) if (one) extensions.set(...one)
}

// The icons of the apps SumiOS is built with are its own, and any other app brings its picture.
export const iconOf = id => extensions.has(id) && !Object.hasOwn(SERVICES, id) ? `/x/${id}/icon.svg` : `/icons/${id}.svg`
