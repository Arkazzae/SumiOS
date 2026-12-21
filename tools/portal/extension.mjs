// The Portal extension file an app brings, read as the device reads it: the layout is in
// tools/apps/portal.py. Each file inside stays gzipped and goes to the browser as it is.
export const MAX = 64 * 1024, FILES = 16, HEAD = 48, ROW = 32
const NAME = /^[a-z0-9][a-z0-9_-]{0,17}\.(html|js|css|svg|json|png)$/
export const TYPES = {
  html: 'text/html; charset=utf-8', js: 'text/javascript; charset=utf-8', css: 'text/css; charset=utf-8',
  svg: 'image/svg+xml', json: 'application/json; charset=utf-8', png: 'image/png',
}
// What every file of an extension is answered with: a sandbox with no origin of its own, no
// network, framed only by the Portal. The device sends the same.
export const EXTENSION_HEADERS = {
  'Content-Security-Policy': "sandbox allow-scripts; default-src 'none'; script-src 'self'; style-src 'self'; " +
    "img-src 'self' data:; font-src 'self'; connect-src 'none'; frame-ancestors 'self'; base-uri 'none'; form-action 'none'",
  'X-Content-Type-Options': 'nosniff', 'X-Frame-Options': 'SAMEORIGIN', 'Referrer-Policy': 'no-referrer',
}

const text = bytes => {
  const end = bytes.indexOf(0)
  const used = end < 0 ? bytes : bytes.subarray(0, end)
  if (!used.length || (end >= 0 && bytes.subarray(end).some(b => b))) return null
  return Buffer.from(used).toString('latin1')
}

// { id, version, files: Map(name -> gzipped bytes) }, or null for a file the device refuses.
export function parseExtension(data) {
  if (!Buffer.isBuffer(data) || data.length < HEAD || data.length > MAX) return null
  if (data.toString('latin1', 0, 4) !== 'SUPX' || data.readUInt16LE(4) !== 1) return null
  const count = data.readUInt16LE(6)
  if (count < 1 || count > FILES || data.readUInt32LE(8) !== data.length || data.readUInt32LE(44)) return null
  const id = text(data.subarray(12, 28)), version = text(data.subarray(28, 44))
  if (!id || !/^[a-z0-9-]{1,15}$/.test(id) || !version) return null
  const files = new Map()
  let at = HEAD + ROW * count, last = ''
  if (at > data.length) return null
  for (let i = 0; i < count; i++) {
    const row = HEAD + ROW * i, name = text(data.subarray(row, row + 24))
    const offset = data.readUInt32LE(row + 24), size = data.readUInt32LE(row + 28)
    if (!name || !NAME.test(name) || name <= last || offset !== at || !size || offset + size > data.length) return null
    files.set(name, data.subarray(offset, offset + size))
    at = offset + size
    last = name
  }
  if (at !== data.length || !files.has('index.html') || !files.has('portal.json')) return null
  return { id, version, files }
}
