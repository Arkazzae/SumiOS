// The device's portal on the computer, so that the web front can be built and tested without the
// device. It follows the contract of the portal's HTTP API, version 1: the Host and Origin checks,
// pairing and its lockouts, sessions, status, the files of a folder that stands in for the card,
// the live screen and keys, dev mode and the log.
//
//   node tools/portal/mock.mjs [--port 8080] [--card build/portal/card] [--app apps/snake | --app none]
//                              [--lang pl|en] [--dev] [--auto-accept] [--lan] [--store-flash] [--store-usb]
//                              [--answers answers.json]
//
// --answers gives what the apps' services say, as {"app": {"call": "text"}}. Without it they need HTTPS.
//
// Open the address it prints (an IPv4 address, as on the device) and type the code it prints.
import { randomBytes, randomInt, createHash } from 'node:crypto'
import { createWriteStream, existsSync, lstatSync, mkdirSync, readdirSync, readFileSync, statfsSync, utimesSync, writeFileSync } from 'node:fs'
import { lstat, mkdir, readdir, readFile, rename, rm, rmdir, stat, unlink } from 'node:fs/promises'
import { createServer } from 'node:http'
import { networkInterfaces } from 'node:os'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { gzipSync } from 'node:zlib'
import { encode as encodeBmp, W as BW, H as BH } from '../../components/portal/web/bmp.js'
import { SERVICES } from '../../components/portal/text/services.mjs'
import { encodeGroup, SimScreen, TestPicture, W, H, GROUP } from './screen.mjs'
import { acceptSocket } from './ws.mjs'
import { EXTENSION_HEADERS, TYPES as EXTENSION_TYPES, parseExtension } from './extension.mjs'
import { execFileSync } from 'node:child_process'

const here = dirname(fileURLToPath(import.meta.url)), root = resolve(here, '../..')

export const SLOT = 0x280000 // The size of a system slot in partitions.csv.
const JSON_MAX = 1024, LOG_KEEP = 8 * 1024, SESSIONS = 8, ADDRESSES = 16, VIEWERS = 2
const DAY = 86400000, FPS = 15

export const TYPES = {
  wasm: 'application/wasm',
  html: 'text/html; charset=utf-8', css: 'text/css; charset=utf-8', js: 'text/javascript; charset=utf-8',
  mjs: 'text/javascript; charset=utf-8', svg: 'image/svg+xml', jpg: 'image/jpeg', jpeg: 'image/jpeg',
  png: 'image/png', json: 'application/json', ico: 'image/x-icon', txt: 'text/plain; charset=utf-8',
}
const FILE_TYPES = {
  txt: 'text/plain; charset=utf-8', json: 'application/json', bmp: 'image/bmp', png: 'image/png',
  jpg: 'image/jpeg', jpeg: 'image/jpeg', mp3: 'audio/mpeg', wav: 'audio/wav',
}
const extension = name => /\.([^./]+)$/.exec(name)?.[1].toLowerCase() ?? ''

// --- Small helpers ---

const sha256 = s => createHash('sha256').update(s).digest('hex')

// What every answer carries, static or API, as section 7 of the contract says.
export const SECURITY = {
  'Content-Security-Policy': "default-src 'self'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; " +
    "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'",
  'X-Content-Type-Options': 'nosniff', 'X-Frame-Options': 'DENY', 'Referrer-Policy': 'no-referrer',
}
const securityLines = Object.entries(SECURITY).map(([k, v]) => `${k}: ${v}\r\n`).join('')

// The ETag of a static file as tools/portal/pack.py computes it: the first 16 hex digits of the
// SHA-256 of the gzipped bytes, quoted.
export const etagOf = gzipped => `"${sha256(gzipped).slice(0, 16)}"`

function send(res, status, body, headers = {}) {
  const data = typeof body === 'string' || Buffer.isBuffer(body) ? body : JSON.stringify(body)
  res.writeHead(status, { ...SECURITY, 'Content-Length': Buffer.byteLength(data), ...headers })
  res.end(data)
}
const api = (res, status, body, headers = {}) =>
  send(res, status, body, { 'Content-Type': 'application/json; charset=utf-8', 'Cache-Control': 'no-store', ...headers })
const fail = (res, status, word, extra = {}) => api(res, status, { error: word, ...extra })

// The query as URLSearchParams reads it, + as a space. A parameter given twice makes it null.
function query(url) {
  const q = url.indexOf('?'), params = new URLSearchParams(q < 0 ? '' : url.slice(q + 1)), out = new Map()
  for (const [k, v] of params) {
    if (out.has(k)) return null
    out.set(k, v)
  }
  return out
}

const privateRoot = name => /^(?:vpn(?:~[0-9]{1,4})?|accounts|accoun~[0-9]|(?:chat|link)(?:~[0-9]{1,3})?\.txt)[. ]*$/i.test(name)

// A path as the contract allows it, or null.
export function cardPath(path) {
  if (typeof path !== 'string' || !path.startsWith('/') || Buffer.byteLength(path) > 255) return null
  if (path === '/') return []
  if (path.endsWith('/') || /[\\\x00-\x1f\x7f\uFFFD]/.test(path)) return null
  const parts = path.slice(1).split('/')
  if (privateRoot(parts[0])) return null
  return parts.every(p => p && p !== '.' && p !== '..') ? parts : null
}

// "Chrome on Mac", "Firefox on Windows", or "sumi" for the command line, at most 31 bytes.
export function sessionName(agent = '') {
  if (/^sumi\b/i.test(agent)) return 'sumi'
  const browser = /Edg\//.test(agent) ? 'Edge' : /OPR\//.test(agent) ? 'Opera' : /Firefox\//.test(agent) ? 'Firefox'
    : /Chrome\//.test(agent) ? 'Chrome' : /Safari\//.test(agent) ? 'Safari' : 'Browser'
  const system = /iPhone/.test(agent) ? 'iPhone' : /iPad/.test(agent) ? 'iPad' : /Android/.test(agent) ? 'Android'
    : /Mac OS X|Macintosh/.test(agent) ? 'Mac' : /Windows/.test(agent) ? 'Windows' : /Linux/.test(agent) ? 'Linux' : ''
  return (system ? `${browser} on ${system}` : browser).slice(0, 31)
}

// The card's times are local wall-clock time written as if it were UTC, in steps of 2 s, as FAT
// keeps them.
export function fatTime(ms) {
  const local = Math.floor(ms / 1000) - new Date(ms).getTimezoneOffset() * 60
  return local - (local & 1)
}

// --- The portal ---

export function createPortal(options = {}) {
  const o = {
    web: join(root, 'components/portal/web'), card: join(root, 'build/portal/card'),
    now: () => Date.now(), language: 'pl', dev: false, reserved: ['/system'],
    version: readFileSync(join(root, 'version.txt'), 'utf8').trim(),
    addressOf: req => req.socket.remoteAddress?.replace(/^::ffff:/, '') ?? '',
    ask: async () => false, print: () => {}, screen: 'test',
    ...options,
  }
  const now = () => o.now()
  const upstream = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/'
  const csp = SECURITY['Content-Security-Policy']
  const policy = o.storeUSB ? csp.replace("connect-src 'self'", "connect-src 'self' " + upstream + 'sumios.json ' + upstream + 'store/') : csp
  let port = 0

  // --- The log ---

  let logLines = [], logSize = 0
  const logViewers = new Set()
  function log(line) {
    line = String(line).replace(/\s+$/, '')
    if (!line) return
    logLines.push(line)
    logSize += Buffer.byteLength(line) + 1
    while (logSize > LOG_KEEP && logLines.length > 1) logSize -= Buffer.byteLength(logLines.shift()) + 1
    for (const v of logViewers) v.ws.text(line)
  }
  const stamp = () => new Date(now()).toTimeString().slice(0, 8) + '.' + String(now() % 1000).padStart(3, '0')
  const note = text => log(`${stamp()} I portal: ${text}`)

  // --- Pairing ---

  let code = ''
  function newCode() {
    code = String(randomInt(0, 1000000)).padStart(6, '0')
    o.print(`pairing code: ${code}`)
  }
  newCode()
  const addresses = new Map() // Address to {wrong, until}, the least recently seen first.
  let minute = { start: -Infinity, wrong: 0 }

  function pair(req, res, body, address) {
    const t = now()
    const seen = addresses.get(address)
    if (seen) {
      addresses.delete(address)
      addresses.set(address, seen)
    }
    const waits = []
    if (minute.wrong >= 10 && t < minute.start + 60000) waits.push(minute.start + 60000 - t)
    if (seen && t < seen.until) waits.push(seen.until - t)
    if (waits.length) return fail(res, 429, 'wait', { wait: Math.ceil(Math.max(...waits) / 1000) })
    if (body.code !== code) {
      const entry = seen ?? { wrong: 0, until: 0 }
      entry.wrong++
      // 3 wrong codes in a row lock for 30 s, each further one doubles it, up to 15 min.
      if (entry.wrong >= 3) entry.until = t + Math.min(30 * 2 ** (entry.wrong - 3), 900) * 1000
      if (!seen) {
        addresses.set(address, entry)
        if (addresses.size > ADDRESSES) addresses.delete(addresses.keys().next().value)
      }
      if (t >= minute.start + 60000) minute = { start: t, wrong: 0 }
      minute.wrong++
      note(`wrong pairing code from ${address}`)
      return fail(res, 401, 'code')
    }
    addresses.delete(address)
    const token = randomBytes(16).toString('hex')
    const name = sessionName(req.headers['user-agent'])
    if (sessions.size >= SESSIONS) {
      const oldest = [...sessions].sort((a, b) => a[1].seen - b[1].seen)[0][0]
      endSession(oldest)
    }
    const day = Math.floor(t / DAY)
    sessions.set(sha256(token), { name, made: day, used: day, seen: t, cookieDay: day })
    note(`${name} paired`)
    newCode()
    api(res, 200, { token }, { 'Set-Cookie': `sumi=${token}; HttpOnly; SameSite=Strict; Path=/; Max-Age=7776000` })
  }

  // --- Sessions ---

  const sessions = new Map() // SHA-256 of the token to {name, made, used, seen}.
  function tokenOf(req) {
    const bearer = /^Bearer ([0-9a-f]{32})$/.exec(req.headers.authorization ?? '')
    if (bearer) return bearer[1]
    for (const part of (req.headers.cookie ?? '').split(/;\s*/)) {
      const m = /^sumi=([0-9a-f]{32})$/.exec(part)
      if (m) return m[1]
    }
    return null
  }
  // With `res`, the first answer of a day to a cookie sends the cookie again, so that it lasts
  // 90 days from its last use.
  function session(req, res) {
    const token = tokenOf(req)
    if (!token) return null
    const key = sha256(token), s = sessions.get(key)
    if (!s) return null
    const day = Math.floor(now() / DAY)
    if (day - s.used >= 90) {
      endSession(key)
      return null
    }
    s.used = day
    s.seen = now()
    if (res && s.cookieDay !== day && !/^Bearer /.test(req.headers.authorization ?? '')) {
      s.cookieDay = day
      res.setHeader('Set-Cookie', `sumi=${token}; HttpOnly; SameSite=Strict; Path=/; Max-Age=7776000`)
    }
    return { key, ...s }
  }
  function endSession(key) {
    sessions.delete(key)
    for (const set of [viewers, logViewers])
      for (const v of set) if (v.session === key) v.ws.close(1008)
  }

  // --- Host and Origin ---

  function hostAllowed(host) {
    if (!host) return false
    const m = /^([^:]+)(?::(\d+))?$/.exec(host)
    if (!m) return false
    const p = m[2] === undefined ? 80 : +m[2]
    if (p !== port) return false
    if (m[1] === 'sumi.local') return true
    const own = Object.values(networkInterfaces()).flat().filter(i => i?.family === 'IPv4').map(i => i.address)
    return own.includes(m[1])
  }
  // A missing Origin is allowed with a bearer token (the command line), and for pairing, which the
  // command line does before it has one.
  const originAllowed = (req, pairing) => req.headers.origin !== undefined
    ? req.headers.origin === 'http://' + req.headers.host
    : pairing || /^Bearer /.test(req.headers.authorization ?? '')

  // --- Static files ---

  function bundle() {
    const files = new Map()
    const walk = dir => {
      for (const name of readdirSync(join(o.web, dir)).sort()) {
        if (name.startsWith('.')) continue
        const rel = dir ? `${dir}/${name}` : name
        const st = statFile(join(o.web, rel))
        if (st === 'dir') walk(rel)
        else if (st === 'file') files.set('/' + rel, join(o.web, rel))
      }
    }
    walk('')
    return files
  }
  function statFile(path) {
    try {
      const s = lstatSync(path)
      return s.isDirectory() ? 'dir' : s.isFile() ? 'file' : null
    } catch {
      return null
    }
  }
  // --- The windows apps bring ---

  // The ones the firmware carries, made from apps/<id>/portal by tools/apps/portal.py each time the
  // desktop asks for the list, then those in /apps on the card, as the device looks for them: only
  // an installed app's, and never under an id of the Portal's own, as portal_extension_card_id.
  const RESERVED = new Set(['screen', 'files', 'notes', 'paint', 'store', 'settings', 'terminal', 'launcher',
    'mail', 'nami', 'news', 'docker', 'ftp', 'ssh', 'poll', 'cancel'])
  const installedIds = () => new Set([...packages.keys(), ...(initialApp ? [initialApp] : [])])
  const builtin = JSON.parse(readFileSync(join(root, 'components/portal/extensions.json'), 'utf8'))
  let carried = new Map()
  function packBuiltin() {
    carried = new Map(builtin.map(id => [id, parseExtension(execFileSync('python3',
      ['-B', join(root, 'tools/apps/portal.py'), join(root, 'apps', id), '-'], { maxBuffer: 1 << 20 }))]))
  }
  function extensionOf(id) {
    if (carried.has(id)) return carried.get(id)
    if (RESERVED.has(id) || !installedIds().has(id)) return null
    try {
      const found = parseExtension(readFileSync(join(o.card, 'apps', id + '.portal')))
      return found?.id === id ? found : null
    } catch {
      return null
    }
  }
  // As portal_extension_folder: only a carried window gets a folder, for the mock has no official list.
  const foldersOf = ids => Object.fromEntries(ids.filter(id => id === 'ftp' && carried.has(id)).map(id => [id, '/ftp']))
  function extensionIds() {
    packBuiltin()
    const ids = [...carried.keys()]
    let names = []
    try { names = readdirSync(join(o.card, 'apps')) } catch {}
    for (const name of names.sort()) {
      const id = /^([a-z0-9-]{1,15})\.portal$/.exec(name)?.[1]
      if (id && !ids.includes(id) && ids.length < 16 && extensionOf(id)) ids.push(id)
    }
    return ids
  }
  function serveExtension(req, res, path) {
    const [, id, name] = /^\/x\/([a-z0-9-]{1,15})\/([a-z0-9][a-z0-9_-]{0,17}\.(?:html|js|css|svg|json|png))$/.exec(path) ?? []
    if (!carried.size) packBuiltin()
    const file = id && (req.method === 'GET' || req.method === 'HEAD') ? extensionOf(id)?.files.get(name) : null
    if (!file) return send(res, 404, 'Not found.\n', { 'Content-Type': 'text/plain; charset=utf-8' })
    res.writeHead(200, { ...EXTENSION_HEADERS, 'Cache-Control': 'no-cache', 'Content-Encoding': 'gzip',
      'Content-Type': EXTENSION_TYPES[extension(name)], 'Content-Length': file.length })
    res.end(req.method === 'HEAD' ? undefined : file)
  }

  // The canned answers of --answers. An account is empty and saving it does nothing.
  async function service(req, res) {
    const parts = []
    for await (const part of req) parts.push(part)
    if (!o.answers) return api(res, 403, { error: 'https' })
    const [id, action] = Buffer.concat(parts).toString().split('\n')
    const own = Object.hasOwn(o.answers, id) ? o.answers[id] : {}
    const text = Object.hasOwn(own, action) ? own[action] : ['settings', 'save'].includes(action) ? '' : null
    if (typeof text !== 'string') return api(res, 409, { error: 'service', code: -4 })
    return send(res, 200, text, { 'Content-Type': 'application/octet-stream' })
  }

  function serveStatic(req, res, path) {
    if (path.startsWith('/x/')) return serveExtension(req, res, path)
    const files = bundle()
    const file = files.get(path === '/' ? '/index.html' : path)
    if (!file || (req.method !== 'GET' && req.method !== 'HEAD'))
      return send(res, 404, '<!doctype html><meta charset="utf-8"><title>404</title><p>Not found.</p>\n',
        { 'Content-Type': 'text/html; charset=utf-8' })
    let data = readFileSync(file)
    if (path === '/i18n.js') {
      // Mirror pack.py. Read on demand so the next refresh sees translation edits.
      const source = ['pl', 'en'].map(lang => {
        const text = JSON.parse(readFileSync(join(o.web, '..', 'text', lang + '.json'), 'utf8'))
        return 'const ' + lang.toUpperCase() + ' = ' + JSON.stringify(text)
      })
      data = data.toString().replace("import { PL, EN } from '../text/load.mjs'", () => source.join('\n'))
    } else if (path === '/services.js') {
      data = data.toString().replace("import { SERVICES } from '../text/services.mjs'",
        () => 'const SERVICES = ' + JSON.stringify(SERVICES))
    }
    const body = gzipSync(data, { level: 9 }), etag = etagOf(body)
    // A browser asks again every time, and a file it already has costs one small answer.
    const same = (req.headers['if-none-match'] ?? '').split(/\s*,\s*/).some(t => t === etag || t === '*')
    const csp = path === '/terminal-worker.js'
      ? "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'"
      : policy
    res.writeHead(same ? 304 : 200, {
      ...SECURITY, 'Content-Security-Policy': csp, 'Cache-Control': 'no-cache', ETag: etag,
      ...(same ? {} : {
        'Content-Type': TYPES[extension(file)] ?? 'application/octet-stream', 'Content-Encoding': 'gzip',
        'Content-Length': body.length,
      }),
    })
    res.end(same || req.method === 'HEAD' ? undefined : body)
  }

  // --- Files on the card ---

  if (!existsSync(o.card)) seed(o.card, o.language)

  const reserved = parts => o.reserved.some(r => {
    const p = '/' + parts.join('/')
    return p === r || p.startsWith(r + '/')
  })
  // The place on the computer, or null when a part of the way is a link that might lead out.
  async function place(parts) {
    let path = o.card
    for (const p of parts) {
      path = join(path, p)
      let s = null
      try { s = await lstat(path) } catch {}
      if (s?.isSymbolicLink()) return null
    }
    return path
  }
  async function entryOf(path, name) {
    const s = await stat(path)
    return { name, dir: s.isDirectory(), size: s.isDirectory() ? 0 : s.size, time: fatTime(s.mtimeMs) }
  }
  const kind = async path => {
    try {
      const s = await stat(path)
      return s.isDirectory() ? 'dir' : 'file'
    } catch {
      return null
    }
  }
  const isTemporary = name => /^\.portal-[0-9a-f]{12}\.part$/.test(name)
  const space = () => {
    const s = statfsSync(o.card)
    return { free: s.bavail * s.bsize, total: s.blocks * s.bsize }
  }

  // Each handler gets the parsed query and returns after answering.
  async function files(req, res, q) {
    const parts = cardPath(q.get('path')), path = parts && await place(parts)
    if (!path) return fail(res, 400, 'path')
    const k = await kind(path)
    if (!k) return fail(res, 404, 'missing')
    if (k !== 'dir') return fail(res, 400, 'path')
    const entries = []
    for (const name of await readdir(path)) {
      if (isTemporary(name) || (!parts.length && privateRoot(name))) continue
      try {
        if ((await lstat(join(path, name))).isSymbolicLink()) continue
        entries.push(await entryOf(join(path, name), name))
      } catch {}
    }
    const key = n => n.toLowerCase()
    entries.sort((a, b) => b.dir - a.dir || (key(a.name) < key(b.name) ? -1 : key(a.name) > key(b.name) ? 1 : 0))
    api(res, 200, { path: '/' + parts.join('/'), entries, ...space() })
  }

  async function getFile(req, res, q) {
    const parts = cardPath(q.get('path')), path = parts && parts.length && await place(parts)
    if (!path) return fail(res, 400, 'path')
    const k = await kind(path)
    if (!k) return fail(res, 404, 'missing')
    if (k !== 'file') return fail(res, 400, 'path')
    const data = await readFile(path), name = parts.at(-1)
    const headers = { 'Content-Type': FILE_TYPES[extension(name)] ?? 'application/octet-stream', 'Cache-Control': 'no-store' }
    if (q.get('download') === '1')
      headers['Content-Disposition'] = `attachment; filename*=UTF-8''${encodeURIComponent(name)}`
    send(res, 200, data, headers)
  }

  // Refuses a write before its body is read; the body is then thrown away.
  function refuse(req, res, status, word, extra) {
    req.resume()
    fail(res, status, word, extra)
  }

  async function putFile(req, res, q) {
    const parts = cardPath(q.get('path')), path = parts && parts.length && await place(parts)
    if (!path) return refuse(req, res, 400, 'path')
    if (reserved(parts)) return refuse(req, res, 403, 'path')
    // The names uploads write to first are theirs alone.
    if (isTemporary(parts.at(-1))) return refuse(req, res, 400, 'path')
    const length = req.headers['content-length']
    if (!/^\d+$/.test(length ?? '')) return refuse(req, res, 400, 'bad_request')
    const since = q.get('since')
    if (since !== undefined && !/^\d+$/.test(since ?? '')) return refuse(req, res, 400, 'bad_request')
    if (await kind(dirname(path)) !== 'dir') return refuse(req, res, 404, 'missing')
    const k = await kind(path)
    if (k === 'dir') return refuse(req, res, 409, 'exists')
    if (k === 'file' && since !== undefined) {
      const time = fatTime((await stat(path)).mtimeMs)
      if (time > +since) return refuse(req, res, 409, 'changed', { time })
    }
    if (+length > space().free) return refuse(req, res, 413, 'full')
    const temporary = join(dirname(path), `.portal-${randomBytes(6).toString('hex')}.part`)
    const out = createWriteStream(temporary)
    let got = 0, done = false
    const drop = () => { if (!done) { done = true; out.destroy(); unlink(temporary).catch(() => {}) } }
    req.on('data', d => { got += d.length })
    req.on('aborted', drop)
    req.on('error', drop)
    out.on('error', () => { drop(); fail(res, 500, 'internal') })
    req.pipe(out)
    out.on('finish', async () => {
      if (done) return
      done = true
      if (got !== +length) {
        await unlink(temporary).catch(() => {})
        return fail(res, 400, 'bad_request')
      }
      await rename(temporary, path)
      note(`wrote ${'/' + parts.join('/')}, ${got} bytes`)
      api(res, 200, await entryOf(path, parts.at(-1)))
    })
  }

  async function deleteFile(req, res, q) {
    const parts = cardPath(q.get('path')), path = parts && await place(parts)
    if (!path) return fail(res, 400, 'path')
    if (!parts.length || reserved(parts)) return fail(res, 403, 'path')
    const k = await kind(path)
    if (!k) return fail(res, 404, 'missing')
    if (k === 'dir') {
      if ((await readdir(path)).length) return fail(res, 409, 'not_empty')
      await rmdir(path)
    } else {
      await unlink(path)
    }
    note(`deleted ${'/' + parts.join('/')}`)
    api(res, 200, {})
  }

  async function makeFolder(req, res, q) {
    const parts = cardPath(q.get('path')), path = parts && parts.length && await place(parts)
    if (!path) return fail(res, 400, 'path')
    if (reserved(parts)) return fail(res, 403, 'path')
    if (isTemporary(parts.at(-1))) return fail(res, 400, 'path')
    if (await kind(path)) return fail(res, 409, 'exists')
    if (await kind(dirname(path)) !== 'dir') return fail(res, 404, 'missing')
    await mkdir(path)
    api(res, 200, await entryOf(path, parts.at(-1)))
  }

  async function move(req, res, q) {
    const from = cardPath(q.get('from')), to = cardPath(q.get('to'))
    const a = from && from.length && await place(from), b = to && to.length && await place(to)
    if (!a || !b) return fail(res, 400, 'path')
    if (reserved(from) || reserved(to)) return fail(res, 403, 'path')
    if (isTemporary(to.at(-1))) return fail(res, 400, 'path')
    if (!await kind(a)) return fail(res, 404, 'missing')
    if (to.length > from.length && from.every((p, i) => p === to[i])) return fail(res, 400, 'path')
    // A change of case only is a rename, though the card would call the target taken.
    const sameName = from.join('/').toLowerCase() === to.join('/').toLowerCase()
    if (await kind(b) && !sameName) return fail(res, 409, 'exists')
    if (await kind(dirname(b)) !== 'dir') return fail(res, 404, 'missing')
    await rename(a, b)
    note(`moved ${'/' + from.join('/')} to ${'/' + to.join('/')}`)
    api(res, 200, await entryOf(b, to.at(-1)))
  }

  // --- Dev mode ---

  let pushing = false
  async function push(req, res, s) {
    if (!o.dev) return refuse(req, res, 403, 'dev_off')
    const length = req.headers['content-length']
    if (!/^\d+$/.test(length ?? '')) return refuse(req, res, 400, 'bad_request')
    if (+length > SLOT) return refuse(req, res, 413, 'too_large')
    if (pushing) return refuse(req, res, 409, 'busy')
    pushing = true
    try {
      const chunks = []
      let got = 0
      for await (const d of req) {
        got += d.length
        chunks.push(d)
      }
      if (got !== +length) return fail(res, 400, 'bad_request')
      note(`system image of ${got} bytes from ${s.name}, waiting for Enter or Esc`)
      const yes = await Promise.race([o.ask(s.name, got), new Promise(done => setTimeout(done, 60000, false).unref())])
      if (!yes) {
        note('install declined')
        return fail(res, 409, 'declined')
      }
      log(`${stamp()} I update: writing the free slot, ${got} bytes`)
      log(`${stamp()} I update: verified, restart into the new system`)
      api(res, 200, { restart: true })
    } finally {
      pushing = false
    }
  }

  // City indices are persistent. Use the same order and translations as the shell.
  const cityKeys = [...readFileSync(join(root, 'components/shell/src/cities.c'), 'utf8')
    .matchAll(/TEXT_(CITY_\w+)\}/g)].map(m => m[1].toLowerCase())
  const cities = {}
  for (const language of ['en', 'pl']) {
    const labels = JSON.parse(readFileSync(join(root, 'components/shell/text', language + '.json'), 'utf8'))
    cities[language] = cityKeys.map(k => labels[k])
  }
  let settings = { version: 1, language: o.language, brightness: 7, volume: 5, screen_off: 1,
    city: 0, clock_24: true, automatic: true, wifi: !o.storeUSB, bluetooth: true, face: 0,
    icon_style: 0, always_on: false, vpn: 'unavailable' }
  const limits = { brightness: [1, 10], volume: [0, 10], screen_off: [0, 4], city: [0, cityKeys.length - 1],
    face: [0, 8], icon_style: [0, 2] }
  function allowed([key, value]) {
    if (key === 'language') return value === 'en' || value === 'pl'
    if (['automatic', 'clock_24', 'bluetooth', 'always_on'].includes(key)) return typeof value === 'boolean'
    return Object.hasOwn(limits, key) && Number.isInteger(value) &&
      value >= limits[key][0] && value <= limits[key][1]
  }
  const snapshot = () => ({ ...settings, cities: cities[settings.language] })
  async function changeSettings(req, res) {
    const { version, ...patch } = await readJson(req) || {}
    if (!Number.isInteger(version) || !Object.keys(patch).length || !Object.entries(patch).every(allowed))
      return fail(res, 400, 'bad_request')
    if (version !== settings.version) return fail(res, 409, 'conflict')
    const next = { ...settings, ...patch, version: version + 1 }
    if (next.always_on && next.screen_off === 4) return fail(res, 400, 'bad_request')
    settings = next
    o.language = settings.language
    return api(res, 200, snapshot())
  }

  // Loopback only. Store state lives in memory and never touches the card fixture.
  const catalogue = JSON.parse(readFileSync(join(root, 'sumios.json'), 'utf8'))
  const sources = [...catalogue.apps]
  for (let i = 1; !o.storeUSB && catalogue.apps.length < 200; i++) {
    const n = String(i).padStart(3, '0')
    catalogue.apps.push({ ...sources[i % sources.length], name: 'Example ' + n, names: { pl: 'Przykład ' + n },
      id: 'sample' + n, summary: 'Test catalogue entry', summaries: { pl: 'Pozycja testowa katalogu' } })
  }
  const packages = new Map([['calculator', '1.0.0'], ['notes', sources.find(a => a.id === 'notes').versions[0].version]])
  const mode = o.storeUSB ? { usb: true } : { catalog: '/api/store/catalog' }
  let store, owner, expires, generation = 0, began, removing, hash
  const clearStore = () => {
    owner = null
    store = { api: 4, ...mode, state: 'closed', id: '', why: '', token: 0, done: 0, total: 0, apps: [] }
  }
  clearStore()
  const working = () => ['downloading', 'writing'].includes(store.state)
  function advance() {
    if (!working()) {
      if (now() >= expires) clearStore()
      return
    }
    const a = store.apps[0], elapsed = now() - began
    if (o.storeUSB && store.state === 'downloading') {
      if (elapsed >= 30000) Object.assign(store, { state: 'failed', why: 'cut' })
      return
    }
    if (!removing && !o.storeUSB) {
      store.done = Math.min(a.size, Math.floor(elapsed * a.size / 1600))
      if (elapsed < 1600) return
      store.state = 'writing'
    }
    if (elapsed < (removing || o.storeUSB ? 400 : 2000)) return
    if (removing) packages.delete(a.id)
    else packages.set(a.id, a.version)
    a.have = packages.get(a.id) ?? ''
    a.state = removing ? 'new' : 'installed'
    store.state = 'done'
    expires = now() + 90000
  }
  async function receivePackage(req, res, s, q) {
    if (!o.storeUSB) return refuse(req, res, 404, 'missing')
    const length = Number(req.headers['content-length'])
    if (q.size !== 3 || !Number.isInteger(length) || length < 1 || length > 2048)
      return refuse(req, res, 400, 'bad_request')
    const valid = () => s.key === owner && store.state === 'downloading' && store.id === q.get('id') &&
      String(store.token) === q.get('token') && String(store.done) === q.get('offset') && store.done + length <= store.total
    if (!valid()) return refuse(req, res, 409, 'conflict')
    const parts = []
    for await (const d of req) parts.push(d)
    if (!valid()) return fail(res, 409, 'conflict')
    hash.update(Buffer.concat(parts))
    began = now()
    store.done += length
    if (store.done === store.total) {
      if (hash.digest('hex') === store.apps[0].sha256) store.state = 'writing'
      else Object.assign(store, { state: 'failed', why: 'damaged' })
    }
    return api(res, 200, { next: store.done })
  }
  async function shop(req, res, s, path, q) {
    if (!['127.0.0.1', '::1', '::ffff:127.0.0.1'].includes(req.socket.remoteAddress))
      return refuse(req, res, 403, 'origin')
    advance()
    if (path === '/api/store/package') return receivePackage(req, res, s, q)
    if (path === '/api/store/installed') {
      if (working()) return fail(res, 503, 'busy')
      const offset = q.get('offset') ?? '0'
      if (q.size > +q.has('offset') || !/^(0|[1-9][0-9]{0,9})$/.test(offset) || +offset > packages.size)
        return fail(res, 400, 'bad_request')
      const ids = [...packages.keys()].slice(+offset, +offset + 32)
      return api(res, 200, { ids, next: +offset + ids.length < packages.size ? +offset + ids.length : 0 })
    }
    if (q.size) return refuse(req, res, 400, 'bad_request')
    if (path === '/api/store/catalog') return api(res, 200, catalogue)
    if (owner && owner !== s.key) {
      if (req.method === 'GET') return api(res, 200, { state: 'busy', api: 4, ...mode,
        apps: [], why: '', id: '', token: 0, total: 0, done: 0 })
      return refuse(req, res, 503, 'busy')
    }
    if (req.method === 'POST') {
      const chunks = []
      for await (const d of req) {
        chunks.push(d)
        if (Buffer.concat(chunks).length > 40) return refuse(req, res, 400, 'bad_request')
      }
      const op = Buffer.concat(chunks).toString()
      const m = /^(?:select ([a-z0-9-]{1,15})|(install|remove) ([a-z0-9-]{1,15}) ([1-9][0-9]{0,9})|(stop|close) ([1-9][0-9]{0,9}))$/.exec(op)
      if (!m || +(m[4] ?? m[6]) > 0xffffffff) return fail(res, 400, 'bad_request')
      if (m[5] && +m[6] !== store.token) return fail(res, 409, 'conflict')
      if (m[5] === 'stop') {
        if (store.state !== 'downloading') return fail(res, 409, 'conflict')
        store.state = 'failed'
        store.why = 'stopped'
      } else if (working()) return fail(res, 503, 'busy')
      else if (m[5] === 'close') clearStore()
      else if (m[1]) {
        const a = catalogue.apps.find(a => a.id === m[1])
        if (!a && o.storeUSB) {
          owner = s.key
          expires = now() + 90000
          store = { ...store, state: 'ready', why: 'unknown', id: m[1], token: ++generation, apps: [], done: 0, total: 0 }
          return api(res, 200, store)
        }
        if (!a) return fail(res, 409, 'conflict')
        const v = a.versions.find(v => v.api <= 4) ?? a.versions[0], have = packages.get(a.id) ?? ''
        const state = have ? (have === v.version ? 'installed' : 'update') : v.api > 4 ? 'too_new' : 'new'
        owner = s.key
        store = { ...store, state: 'ready', why: '', id: a.id, done: 0, total: v.size, token: ++generation,
          apps: [{ id: a.id, name: a.names?.[o.language] || a.name, summary: a.summary, size: v.size,
            ...(o.storeUSB ? { file: v.file, sha256: v.sha256 } : {}),
            api: v.api, version: v.version, have, state, card: !o.storeFlash, card_error: false, card_foreign: false }] }
      } else {
        const a = store.apps[0]
        if (!a || store.state !== 'ready' || m[3] !== store.id || +m[4] !== store.token ||
            (m[2] === 'remove' ? !a.have : !['update', 'new'].includes(a.state))) return fail(res, 409, 'conflict')
        began = now()
        if (o.storeUSB) hash = createHash('sha256')
        removing = m[2] === 'remove'
        store.state = removing ? 'writing' : 'downloading'
      }
    }
    expires = now() + 90000
    return api(res, 200, store)
  }

  // --- Status ---

  // The simulator started on the command line is also available in the launcher.
  const initialApp = o.screen === 'test' ? '' : o.screen.replace(/\/$/, '').split('/').pop()
  const nameOf = a => a.names?.[o.language] || a.name
  let running = null // {id, name} of the app on the simulator's screen.
  function status() {
    return {
      version: o.version, language: o.language, time: Math.floor(now() / 1000),
      zone: -new Date(now()).getTimezoneOffset(),
      battery: { percent: 78, charging: false }, wifi: settings.wifi ? { name: 'Dom', bars: 3 } : null,
      ...(o.storeUSB ? { usb: true } : {}),
      app: running, dev: o.dev,
    }
  }

  // --- The live screen ---

  const test = new TestPicture()
  let picture = test.draw(now()), simulator = null
  const viewers = new Set()
  function simulate(folder, id, ready) {
    simulator?.stop()
    running = null
    const source = sources.find(a => a.id === id)
    const sim = new SimScreen({
      root, app: folder, port: o.simPort, language: o.language, log,
      picture: p => { if (sim === simulator) picture = p },
      state: s => {
        if (sim !== simulator) return
        if ('open' in s) running = s.open ? { id, name: source ? nameOf(source) : id } : null
        if (s.error) log(s.error)
        if (s.open || s.error || s.build?.ok === false) ready?.(!!s.open)
      },
    })
    simulator = sim
    sim.start()
  }
  if (initialApp) simulate(o.screen, initialApp)

  let starting = false
  async function apps(req, res, q) {
    advance()
    if (working() || starting) return refuse(req, res, 503, 'busy')
    const installed = installedIds()
    if (req.method === 'GET') {
      const offset = q.get('offset') ?? '0'
      if (q.size > +q.has('offset') || !/^(0|[1-9][0-9]{0,9})$/.test(offset) || +offset > installed.size)
        return fail(res, 400, 'bad_request')
      const apps = [...installed].slice(+offset, +offset + 5).map(id => {
        const a = catalogue.apps.find(a => a.id === id)
        return { id, name: a ? nameOf(a) : id, icon: a?.versions[0].icon?.join('') }
      })
      const next = +offset + apps.length
      return api(res, 200, { apps, next: next < installed.size ? next : 0 })
    }
    // Only the loopback mock may start one of the checked-in simulator targets.
    // Store uploads and card files are never executed on the computer.
    if (!['127.0.0.1', '::1', '::ffff:127.0.0.1'].includes(req.socket.remoteAddress))
      return refuse(req, res, 403, 'origin')
    if (q.size) return refuse(req, res, 400, 'bad_request')
    let id = ''
    for await (const chunk of req) {
      id += chunk.toString()
      if (id.length > 15) return refuse(req, res, 400, 'bad_request')
    }
    if (!/^[a-z0-9-]{1,15}$/.test(id)) return fail(res, 400, 'bad_request')
    if (!installed.has(id)) return fail(res, 409, 'conflict')
    if (running?.id === id) return api(res, 200, { id })
    if (!sources.some(a => a.id === id) || !existsSync(join(root, 'apps', id, 'app.json')))
      return fail(res, 404, 'missing')
    if (starting || working()) return fail(res, 503, 'busy')
    starting = true
    try {
      const opened = await new Promise(resolve => {
        const timeout = setTimeout(() => resolve(false), 30000)
        simulate('apps/' + id, id, ok => { clearTimeout(timeout); resolve(ok) })
      })
      return opened ? api(res, 200, { id }) : fail(res, 503, 'busy')
    } finally { starting = false }
  }

  function sendPicture(v) {
    if (v.ws.backlog > 256 * 1024) return // Behind: what changed goes in a later picture.
    let any = false
    for (let x = 0; x < W; x += GROUP) {
      let changed = !v.sent
      for (let y = 0; !changed && y < H; y++)
        for (let c = x; c < x + GROUP; c++)
          if (picture[y * W + c] !== v.sent[y * W + c]) { changed = true; break }
      if (!changed) continue
      v.ws.binary(encodeGroup(picture, x, GROUP))
      v.sent ??= new Uint16Array(W * H)
      for (let y = 0; y < H; y++) v.sent.set(picture.subarray(y * W + x, y * W + x + GROUP), y * W + x)
      any = true
    }
    if (any) v.ws.binary(Buffer.from([2]))
  }
  const ticker = setInterval(() => {
    if (!viewers.size) return
    if (!simulator) picture = test.draw(now())
    for (const v of viewers) sendPicture(v)
  }, 1000 / FPS)
  ticker.unref()

  function keyMessage(text) {
    let k
    try { k = JSON.parse(text) } catch { return }
    if (!Number.isInteger(k.key) || k.key < 0 || k.key > 0xFFFF || !Number.isInteger(k.held ?? 0) ||
      !['press', 'release', 'repeat'].includes(k.kind)) return
    if (simulator) simulator.key(k.key, k.held ?? 0, k.kind)
    else test.key(k.key, k.kind)
  }

  // --- Requests ---

  async function readJson(req) {
    let size = 0
    const chunks = []
    for await (const d of req) {
      size += d.length
      if (size <= JSON_MAX) chunks.push(d)
    }
    if (size > JSON_MAX) return null
    try {
      const v = JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}')
      return v && typeof v === 'object' && !Array.isArray(v) ? v : null
    } catch {
      return null
    }
  }

  // Each path and its methods. The sockets answer plain requests as a wrong method.
  const ROUTES = {
    '/api/hello': ['GET'], '/api/pair': ['POST'], '/api/logout': ['POST'], '/api/logout-all': ['POST'],
    '/api/apps': ['GET', 'POST'], '/api/extensions': ['GET'],
    '/api/service': ['POST'], '/api/settings': ['GET', 'POST'],
    '/api/store/package': ['PUT'], '/api/store': ['GET', 'POST'], '/api/store/catalog': ['GET'], '/api/store/installed': ['GET'],
    '/api/status': ['GET'], '/api/files': ['GET'], '/api/file': ['GET', 'PUT', 'DELETE'], '/api/folder': ['POST'],
    '/api/move': ['POST'], '/api/dev': ['GET'], '/api/dev/system': ['POST'], '/api/screen': [], '/api/log': [],
  }

  async function handle(req, res) {
    const path = req.url.split('?')[0], method = req.method
    if (!hostAllowed(req.headers.host)) return refuse(req, res, 421, 'host')
    if (['POST', 'PUT', 'DELETE'].includes(method) && !originAllowed(req, path === '/api/pair'))
      return refuse(req, res, 403, 'origin')
    if (!path.startsWith('/api/')) return serveStatic(req, res, path)
    if (!Object.hasOwn(ROUTES, path)) return refuse(req, res, 404, 'missing')
    if (!ROUTES[path].includes(method)) return refuse(req, res, 405, 'bad_request')
    const q = query(req.url)
    if (!q) return refuse(req, res, 400, 'bad_request')
    const route = `${method} ${path}`
    if (route === 'GET /api/hello')
      return api(res, 200, { name: 'SumiOS', version: o.version, language: o.language, paired: !!session(req, res) })
    if (route === 'POST /api/pair') {
      const body = await readJson(req)
      if (!body) return fail(res, 400, 'bad_request')
      return pair(req, res, body, o.addressOf(req))
    }
    const s = session(req, res)
    if (!s) return refuse(req, res, 401, 'auth')
    switch (route) {
      case 'POST /api/logout':
        req.resume()
        endSession(s.key)
        note(`${s.name} logged out`)
        return api(res, 200, {}, { 'Set-Cookie': 'sumi=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0' })
      case 'POST /api/logout-all':
        req.resume()
        for (const key of [...sessions.keys()]) endSession(key)
        note('every session ended')
        return api(res, 200, {}, { 'Set-Cookie': 'sumi=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0' })
      case 'PUT /api/store/package':
      case 'GET /api/store': case 'POST /api/store': case 'GET /api/store/catalog': case 'GET /api/store/installed':
        return shop(req, res, s, path, q)
      case 'POST /api/service': return service(req, res)
      case 'GET /api/settings': return api(res, 200, snapshot())
      case 'POST /api/settings': return changeSettings(req, res)
      case 'GET /api/status': return api(res, 200, status())
      case 'GET /api/apps': case 'POST /api/apps': return apps(req, res, q)
      case 'GET /api/extensions': {
        const ids = extensionIds()
        return api(res, 200, { extensions: ids, folders: foldersOf(ids) })
      }
      case 'GET /api/files': return files(req, res, q)
      case 'GET /api/file': return getFile(req, res, q)
      case 'PUT /api/file': return putFile(req, res, q)
      case 'DELETE /api/file': return deleteFile(req, res, q)
      case 'POST /api/folder': req.resume(); return makeFolder(req, res, q)
      case 'POST /api/move': req.resume(); return move(req, res, q)
      case 'GET /api/dev': return api(res, 200, { on: o.dev })
      case 'POST /api/dev/system': return push(req, res, s)
    }
  }

  function upgrade(req, socket, head) {
    const refuseSocket = (status, word) => {
      const body = JSON.stringify({ error: word })
      socket.end(`HTTP/1.1 ${status} ${word}\r\nContent-Type: application/json; charset=utf-8\r\n` +
        `Cache-Control: no-store\r\n${securityLines}Content-Length: ${body.length}\r\nConnection: close\r\n\r\n${body}`)
    }
    const path = req.url.split('?')[0]
    if (!hostAllowed(req.headers.host)) return refuseSocket(421, 'host')
    if (!originAllowed(req)) return refuseSocket(403, 'origin')
    const s = session(req)
    if (!s) return refuseSocket(401, 'auth')
    if (path !== '/api/screen' && path !== '/api/log') return refuseSocket(404, 'missing')
    const ws = acceptSocket(req, socket, head)
    if (path === '/api/log') {
      const v = { ws, session: s.key }
      logViewers.add(v)
      for (const line of logLines) ws.text(line)
      ws.onClose = () => logViewers.delete(v)
      return
    }
    if (viewers.size >= VIEWERS) return ws.close(1013)
    const v = { ws, session: s.key, sent: null }
    viewers.add(v)
    ws.onMessage = (data, binary) => { if (!binary) keyMessage(data) }
    ws.onClose = () => viewers.delete(v)
    if (!simulator) picture = test.draw(now())
    sendPicture(v)
  }

  const server = createServer((req, res) => {
    handle(req, res).catch(e => {
      log(`${stamp()} E portal: ${e.stack ?? e}`)
      if (!res.headersSent) fail(res, 500, 'internal')
    })
  })
  server.on('upgrade', upgrade)
  server.on('listening', () => { port = server.address().port })

  return {
    server, log, status, sessions,
    get code() { return code },
    get viewers() { return viewers.size },
    close() {
      clearInterval(ticker)
      simulator?.stop()
      for (const v of [...viewers, ...logViewers]) v.ws.close(1001)
      server.closeAllConnections?.()
      return new Promise(done => server.close(done))
    },
  }
}

// --- A card to start with ---

// A drawing in Paint's own format: a house, the sun and grass.
function seedDrawing() {
  const px = new Uint8Array(BW * BH).fill(10)
  const box = (x0, y0, x1, y1, c) => {
    for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) px[y * BW + x] = c
  }
  box(0, 100, BW, BH, 5)
  for (let y = 0; y < BH; y++)
    for (let x = 0; x < BW; x++) if ((x - 196) ** 2 + (y - 30) ** 2 < 300) px[y * BW + x] = 4
  box(60, 62, 140, 104, 2)
  for (let y = 30; y < 62; y++) {
    const half = (y - 30) * 1.4
    box(Math.round(100 - half), y, Math.round(100 + half), y + 1, 9)
  }
  box(92, 80, 108, 104, 9)
  box(70, 70, 86, 84, 1)
  box(114, 70, 130, 84, 1)
  return encodeBmp(px)
}

export function seed(card, language) {
  const ago = minutes => (Date.now() - minutes * 60000) / 1000
  const file = (path, data, minutes) => {
    mkdirSync(dirname(join(card, path)), { recursive: true })
    writeFileSync(join(card, path), data)
    utimesSync(join(card, path), ago(minutes), ago(minutes))
  }
  file('/notes/Weekend.txt', '- [x] Return the library books\n- [ ] Fix the bike light\n- [ ] Call Ewa about Sunday\n', 30)
  file('/notes/Bike shop.txt', 'Rear light, spare inner tube\n', 60 * 26)
  file('/notes/Gift ideas.txt', 'A good tea set, warm socks\nA scarf for Ola\n', 60 * 24 * 5)
  file(`/drawings/${language === 'en' ? 'Drawing' : 'Rysunek'} 1.bmp`, seedDrawing(), 90)
  mkdirSync(join(card, 'music'), { recursive: true })
  file('/system/readme.txt', 'Kept by the system. The portal lists it but does not write here.\n', 60 * 24 * 30)
}

// --- The command line ---

function main(argv) {
  const args = { port: 8080, card: 'build/portal/card', app: 'apps/snake', lang: 'pl', dev: false,
    'auto-accept': false, lan: false, 'store-flash': false, 'store-usb': false, answers: '' }
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i].replace(/^--/, '')
    if (!(a in args) || !argv[i].startsWith('--')) {
      console.error('usage: node tools/portal/mock.mjs [--port 8080] [--card build/portal/card] ' +
        '[--app apps/snake | --app none] [--lang pl|en] [--dev] [--auto-accept] [--lan] [--store-flash] [--store-usb] [--answers answers.json]')
      process.exit(2)
    }
    args[a] = typeof args[a] === 'boolean' ? true : argv[++i]
  }
  if (args.lan && args['store-usb']) throw Error('--store-usb requires loopback')
  let answer = null
  if (!args['auto-accept'] && process.stdin.isTTY) {
    process.stdin.setEncoding('utf8')
    process.stdin.on('data', d => {
      const a = d.trim().toLowerCase()
      if (answer && (a === 'y' || a === 'n')) {
        answer(a === 'y')
        answer = null
      }
    })
    process.stdin.unref()
  }
  const portal = createPortal({
    card: resolve(args.card), language: args.lang, dev: args.dev, storeFlash: args['store-flash'], storeUSB: args['store-usb'],
    answers: args.answers ? JSON.parse(readFileSync(args.answers, 'utf8')) : null,
    simPort: +args.port > 0 && +args.port <= 65435 ? +args.port + 100 : 4710,
    screen: args.app === 'none' ? 'test' : args.app,
    print: line => console.log(line),
    ask: (name, size) => {
      if (args['auto-accept']) return Promise.resolve(true)
      console.log(`Install the system sent from ${name} (${size} bytes)? y or n, within 60 s`)
      if (process.stdin.isTTY) process.stdin.ref()
      return new Promise(done => { answer = done })
    },
  })
  portal.server.listen(+args.port, args.lan ? '0.0.0.0' : '127.0.0.1', () => {
    const p = portal.server.address().port
    const shown = p === 80 ? '' : `:${p}`
    console.log(`portal: http://127.0.0.1${shown}  (card: ${args.card}${args.dev ? ', dev mode on' : ''})`)
    if (args.lan)
      for (const i of Object.values(networkInterfaces()).flat())
        if (i?.family === 'IPv4' && !i.internal) console.log(`        http://${i.address}${shown}`)
  })
  const end = () => portal.close().then(() => process.exit(0))
  for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(signal, end)
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) main(process.argv.slice(2))
