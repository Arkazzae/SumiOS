// The device's portal on the computer, so that the web front can be built and tested without the
// device. It follows the contract of the portal's HTTP API, version 1: the Host and Origin checks,
// pairing and its lockouts, sessions, status, the files of a folder that stands in for the card,
// the live screen and keys, dev mode and the log.
//
//   node tools/portal/mock.mjs [--port 8080] [--card build/portal/card] [--app apps/snake | --app none]
//                              [--lang pl|en] [--dev] [--auto-accept] [--lan] [--store-flash]
//                              [--answers answers.json] [--code 123456] [--empty]
//
// Open the address it prints (an IPv4 address, as on the device) and type the code it prints. --code
// makes every code the same, for a mock that runs without a terminal in sight.
//
// Accounts of apps and networks live in memory until the mock stops. A few are there at the start,
// unless --empty is given. The apps' services answer with samples; --answers puts others before them,
// as {"app": {"call": "text"}}.
import { randomBytes, randomInt, createHash } from 'node:crypto'
import { createWriteStream, existsSync, lstatSync, mkdirSync, readdirSync, readFileSync, statfsSync, utimesSync, writeFileSync } from 'node:fs'
import { lstat, mkdir, readdir, readFile, rename, rm, rmdir, stat, unlink } from 'node:fs/promises'
import { createServer } from 'node:http'
import { networkInterfaces } from 'node:os'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { gzipSync } from 'node:zlib'
import { encode as encodeBmp, W as BW, H as BH } from '../../components/portal/web/bmp.js'
import { LANGUAGES, TEXTS } from '../../components/portal/text/load.mjs'
import { SERVICES } from '../../components/portal/text/services.mjs'
import { encodeGroup, SimScreen, TestPicture, W, H, GROUP } from './screen.mjs'
import { sampleApps } from './sample-apps.mjs'
import { acceptSocket } from './ws.mjs'
import { EXTENSION_HEADERS, TYPES as EXTENSION_TYPES, parseExtension } from './extension.mjs'
import { execFileSync } from 'node:child_process'
import { EXAMPLES, makeAccounts, ServiceError } from './accounts.mjs'
import { seedSounds } from './sample-sounds.mjs'

const here = dirname(fileURLToPath(import.meta.url)), root = resolve(here, '../..')

export const SLOT = 0x280000 // The size of a system slot in partitions.csv.
const JSON_MAX = 1024, NETWORK_JSON_MAX = 512, SERVICE_MAX = 6143, NETWORKS = 8, LOG_KEEP = 8 * 1024, SESSIONS = 8, ADDRESSES = 16, VIEWERS = 1
const DAY = 86400000, FPS = 15

export const TYPES = {
  wasm: 'application/wasm',
  html: 'text/html; charset=utf-8', css: 'text/css; charset=utf-8', js: 'text/javascript; charset=utf-8',
  mjs: 'text/javascript; charset=utf-8', svg: 'image/svg+xml', jpg: 'image/jpeg', jpeg: 'image/jpeg',
  woff2: 'font/woff2', png: 'image/png', json: 'application/json', ico: 'image/x-icon', txt: 'text/plain; charset=utf-8',
}
const FILE_TYPES = {
  txt: 'text/plain; charset=utf-8', json: 'application/json', bmp: 'image/bmp', png: 'image/png',
  jpg: 'image/jpeg', jpeg: 'image/jpeg', mp3: 'audio/mpeg', wav: 'audio/wav',
}
const extension = name => /\.([^./]+)$/.exec(name)?.[1].toLowerCase() ?? ''

// --- Small helpers ---

const sha256 = s => createHash('sha256').update(s).digest('hex')

// As app_icons in pack.py: the colour icon of each app.
function appIcons() {
  const icons = {}
  for (const id of readdirSync(join(root, 'apps')).sort()) {
    const icon = join(root, 'components/ui/icons', id + '.svg')
    if (existsSync(join(root, 'apps', id, 'app.json')) && existsSync(icon)) icons[id] = readFileSync(icon, 'utf8').trim()
  }
  return icons
}

// What every answer carries, static or API, as section 7 of the contract says.
// The page reads the Store's catalogue, pictures and packages itself.
const upstream = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/'
export const SECURITY = {
  'Content-Security-Policy': "default-src 'self'; img-src 'self' blob: data: " + upstream + "apps/; style-src 'self' 'unsafe-inline'; " +
    `connect-src 'self' ${upstream}sumios.json ${upstream}apps/showcase.json ${upstream}store/; frame-ancestors 'none'; base-uri 'none'; form-action 'self'`,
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
const fail = (res, status, word, extra = {}, headers = {}) => api(res, status, { error: word, ...extra }, headers)

// The one range the device answers: bytes=a-b, bytes=a- or bytes=-n. Null for anything else, which is
// then ignored, and { none } when the file has no byte of it.
export function byteRange(header, size) {
  const [, a, b] = /^bytes=(\d*)-(\d*)[ \t]*$/i.exec(header) ?? []
  if (a === undefined || a + b === '' || (a && b && +b < +a)) return null
  const from = a ? +a : Math.max(0, size - b), to = a && b ? Math.min(+b, size - 1) : size - 1
  return from >= size ? { none: true } : { from, to }
}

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
  if (path.endsWith('/') || /[\\\x00-\x1f\x7f-\x9f\uFFFD]/.test(path)) return null
  const parts = path.slice(1).split('/')
  if (privateRoot(parts[0])) return null
  // FAT has no names with these characters, nor with a dot or a space at the end.
  return parts.every(p => p && !/[:*?"<>|]|[. ]$/.test(p)) ? parts : null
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
    code = o.code || String(randomInt(0, 1000000)).padStart(6, '0')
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

  // --- Wi-Fi networks ---

  const networks = (o.networks ?? []).map(name => ({ name, password: 'example-key' }))
  const hex = name => Buffer.from(name).toString('hex')
  async function addNetwork(req, res) {
    const body = await readJson(req, NETWORK_JSON_MAX)
    if (typeof body?.name !== 'string' || !['string', 'undefined'].includes(typeof body.password)) return fail(res, 400, 'bad_request')
    const { name, password = '' } = body, size = Buffer.byteLength(password)
    if ((name + password).includes('\0')) return fail(res, 400, 'bad_request')
    if (!name || Buffer.byteLength(name) > 32 || (size && (size < 8 || size > 63))) return fail(res, 400, 'network')
    const known = networks.find(n => n.name === name)
    if (known) known.password = password
    else if (networks.length >= NETWORKS) return fail(res, 409, 'full')
    else networks.push({ name, password })
    return api(res, 200, {})
  }
  function forgetNetwork(req, res, q) {
    req.resume()
    if (!q.has('id')) return fail(res, 400, 'bad_request')
    const at = networks.findIndex(n => hex(n.name) === q.get('id'))
    if (at < 0) return fail(res, 404, 'missing')
    networks.splice(at, 1)
    return api(res, 200, {})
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
    files.set('/app-icons.json', 'app-icons.json')
    // As window_icons in pack.py: the colour icon of each app with a window.
    for (const id of [...WINDOWS, ...builtin]) files.set(`/icons/${id}.svg`, join(root, 'components/ui/icons', id + '.svg'))
    for (const lang of Object.keys(LANGUAGES)) if (lang !== 'en') files.set(`/text/${lang}.json`, textFile(lang))
    return files
  }
  // The texts as pack.py writes them, read on demand so the next refresh sees translation edits.
  const textFile = name => join(o.web, '..', 'text', name + '.json')
  const small = file => JSON.stringify(JSON.parse(readFileSync(file, 'utf8')))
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
  const WINDOWS = ['files', 'notes', 'paint', 'store', 'settings', 'terminal', 'calendar', 'flashcards', 'reader',
    'radio', 'music', 'recorder', 'sushi']
  const RESERVED = new Set(['screen', 'files', 'notes', 'paint', 'store', 'settings', 'terminal', 'launcher',
    'calendar', 'flashcards', 'reader',
    'radio', 'music', 'recorder', 'sushi', 'mail', 'nami', 'news', 'docker', 'ftp', 'ssh', 'poll', 'cancel'])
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

  // The device answers a call with a ticket at first. Here the answer comes at once.
  const services = makeAccounts({ ids: builtin, accounts: o.accounts, answers: o.answers ?? {}, card: o.card, now })
  async function service(req, res) {
    const parts = []
    for await (const part of req) parts.push(part)
    const body = Buffer.concat(parts)
    if (body.length > SERVICE_MAX) return fail(res, 413, 'too_large')
    try {
      return send(res, 200, services.call(body.toString()), { 'Content-Type': 'application/octet-stream', 'Cache-Control': 'no-store' })
    } catch (e) {
      if (!(e instanceof ServiceError)) throw e
      return fail(res, 409, 'service', { code: e.code })
    }
  }

  function serveStatic(req, res, path) {
    if (path.startsWith('/x/')) return serveExtension(req, res, path)
    const files = bundle()
    const file = files.get(path === '/' ? '/index.html' : path)
    if (!file || (req.method !== 'GET' && req.method !== 'HEAD'))
      return send(res, 404, '<!doctype html><meta charset="utf-8"><title>404</title><p>Not found.</p>\n',
        { 'Content-Type': 'text/html; charset=utf-8' })
    let data = path === '/app-icons.json' ? JSON.stringify(appIcons()) : path.startsWith('/text/') ? small(file) : readFileSync(file)
    if (path === '/i18n.js') {
      data = data.toString().replace("import { EN, LANGUAGES } from '../text/load.mjs'",
        () => `const EN = ${small(textFile('en'))}\nconst LANGUAGES = ${small(textFile('languages'))}`)
    } else if (path === '/services.js') {
      data = data.toString().replace("import { SERVICES } from '../text/services.mjs'",
        () => 'const SERVICES = ' + JSON.stringify(SERVICES))
    }
    const body = gzipSync(data, { level: 9 }), etag = etagOf(body)
    // A browser asks again every time, and a file it already has costs one small answer.
    const same = (req.headers['if-none-match'] ?? '').split(/\s*,\s*/).some(t => t === etag || t === '*')
    const csp = path === '/terminal-worker.js'
      ? "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'"
      : SECURITY['Content-Security-Policy']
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
    const range = req.headers['if-range'] === undefined && byteRange(req.headers.range ?? '', data.length)
    if (!range) return send(res, 200, data, headers)
    if (range.none) return fail(res, 416, 'bad_request', {}, { 'Content-Range': `bytes */${data.length}` })
    const { from, to } = range
    send(res, 206, data.subarray(from, to + 1),
      { ...headers, 'Accept-Ranges': 'bytes', 'Content-Range': `bytes ${from}-${to}/${data.length}` })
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
    if (since !== undefined && !(/^\d+$/.test(since ?? '') && +since <= 0xffffffff)) return refuse(req, res, 400, 'bad_request')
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
    if (!parts.length) return fail(res, 400, 'path')
    if (reserved(parts)) return fail(res, 403, 'path')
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
  // A city the shell has not translated is in English, as on the device.
  const shellTexts = language => {
    const path = join(root, 'components/shell/text', language + '.json')
    return existsSync(path) ? JSON.parse(readFileSync(path, 'utf8')) : {}
  }
  for (const language of Object.keys(LANGUAGES)) {
    const labels = { ...shellTexts('en'), ...shellTexts(language) }
    cities[language] = cityKeys.map(k => labels[k])
  }
  let settings = { version: 1, language: o.language, brightness: 7, volume: 5, screen_off: 1,
    city: 0, clock_24: true, automatic: true, bluetooth: true, face: 0,
    icon_style: 0, always_on: false, vpn: 'unavailable' }
  const limits = { brightness: [1, 10], volume: [0, 10], screen_off: [0, 4], city: [0, cityKeys.length - 1],
    face: [0, 8], icon_style: [0, 2] }
  function allowed([key, value]) {
    if (key === 'language') return typeof value === 'string' && Object.hasOwn(LANGUAGES, value)
    if (['automatic', 'clock_24', 'bluetooth', 'always_on'].includes(key)) return typeof value === 'boolean'
    return Object.hasOwn(limits, key) && Number.isInteger(value) &&
      value >= limits[key][0] && value <= limits[key][1]
  }
  const snapshot = () => ({ ...settings, accounts: true, networks: true, cities: cities[settings.language] })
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

  // The Store as Cardputer has it. Its signed list is sumios.json of this checkout. What is installed
  // lives in memory and never touches the card fixture. The page brings the packages, in pieces.
  const API = 4
  const catalogue = JSON.parse(readFileSync(join(root, 'sumios.json'), 'utf8')).apps
  const packages = new Map([['calculator', '1.0.0'], ['notes', catalogue.find(a => a.id === 'notes').versions[0].version],
    ['level', '1.0.1']])
  let sent = null // The package that is coming, or the last one, and the session it is from.
  const offer = id => {
    const v = catalogue.find(a => a.id === id)?.versions[0], have = packages.get(id)
    return v && v.version !== have ? v : null
  }
  // It stands for what is there and what is offered.
  const offerToken = id => parseInt(createHash('sha256').update(packages.get(id) + ' ' + offer(id)?.sha256).digest('hex').slice(0, 8), 16) || 1
  const answer = a => ({ usb: true, api: API, state: 'idle', why: '', id: '', token: 0, ...a, apps: a?.apps ?? [] })
  function coming(key) {
    if (sent?.state === 'downloading' && now() - sent.since >= 30000) Object.assign(sent, { state: 'failed', why: 'cut' })
    return sent?.state === 'downloading' && (!key || sent.key === key)
  }
  function storeStatus(key) {
    coming()
    if (!sent || sent.key !== key) return answer({ state: coming() ? 'busy' : 'idle' })
    const { state, why, id, token, done, total } = sent
    return answer({ state, why, id, token, done, total })
  }
  async function receivePackage(req, res, s, q) {
    const length = Number(req.headers['content-length'])
    if (q.size !== 3 || !Number.isInteger(length) || length < 1 || length > 2048)
      return refuse(req, res, 400, 'bad_request')
    const next = () => coming(s.key) && sent.id === q.get('id') && String(sent.token) === q.get('token') &&
      String(sent.done) === q.get('offset') && sent.done + length <= sent.total
    if (!next()) return refuse(req, res, 409, 'conflict')
    const parts = []
    for await (const d of req) parts.push(d)
    if (!next()) return fail(res, 409, 'conflict')
    sent.hash.update(Buffer.concat(parts))
    sent.since = now()
    sent.done += length
    if (sent.done === sent.total) {
      const good = sent.hash.digest('hex') === sent.sha256
      Object.assign(sent, good ? { state: 'done' } : { state: 'failed', why: 'damaged' })
      if (!good) return fail(res, 409, 'conflict')
      packages.set(sent.id, sent.version)
    }
    return api(res, 200, { next: sent.done })
  }
  async function shop(req, res, s, path, q) {
    if (!['127.0.0.1', '::1', '::ffff:127.0.0.1'].includes(req.socket.remoteAddress))
      return refuse(req, res, 403, 'origin')
    if (path === '/api/store/package') return receivePackage(req, res, s, q)
    if (req.method === 'GET') return api(res, 200, storeStatus(s.key))
    if (q.has('path')) { // No file of the card fixture is an official app.
      req.resume()
      return api(res, 200, answer({ state: 'failed', why: 'unknown' }))
    }
    const chunks = []
    for await (const d of req) {
      chunks.push(d)
      if (Buffer.concat(chunks).length > 40) return refuse(req, res, 400, 'bad_request')
    }
    const m = /^(?:(select) ([a-z0-9-]{1,15})|(install|remove) ([a-z0-9-]{1,15}) ([1-9][0-9]{0,9})|stop ([1-9][0-9]{0,9}))$/
      .exec(Buffer.concat(chunks).toString())
    const token = +(m?.[5] ?? m?.[6] ?? 0)
    if (!m || token > 0xffffffff) return fail(res, 400, 'bad_request')
    if (m[6]) {
      if (sent?.key !== s.key || sent.token !== token) return fail(res, 409, 'conflict')
      if (coming()) Object.assign(sent, { state: 'failed', why: 'stopped' })
      return api(res, 200, storeStatus(s.key))
    }
    const op = m[1] ?? m[3], id = m[2] ?? m[4], v = offer(id), have = packages.get(id) ?? '', on = offerToken(id)
    if (op !== 'select' && coming()) return fail(res, 503, 'busy')
    if (op === 'select') {
      if (!v && !have) return api(res, 200, answer({ state: 'failed', why: 'unknown', id, token: on }))
      const a = catalogue.find(a => a.id === id)
      const listed = v && { version: v.version, size: v.size, file: v.file, sha256: v.sha256, to_card: !o.storeFlash }
      return api(res, 200, answer({ state: 'ready', id, token: on, apps: [{
        state: !have ? 'new' : v ? 'update' : 'installed', id, name: have ? a.names?.[o.language] || a.name : '', have,
        version: have, size: a.versions[0].size, ...(listed || { api: API }), card: !!have && !o.storeFlash,
        card_error: false, card_foreign: false, account: false, left: false }] }))
    }
    if (token !== on || !(op === 'install' ? v : have)) return fail(res, 409, 'conflict')
    if (op === 'remove') {
      packages.delete(id)
      return api(res, 200, answer({ state: 'done', id, token }))
    }
    sent = { key: s.key, state: 'downloading', why: '', id, token, done: 0, total: v.size, version: v.version,
      sha256: v.sha256, hash: createHash('sha256'), since: now() }
    return api(res, 200, storeStatus(s.key))
  }

  // --- Status ---

  // The simulator started on the command line is also available in the launcher.
  const initialApp = o.screen === 'test' ? '' : o.screen.replace(/\/$/, '').split('/').pop()
  const nameOf = a => a.names?.[o.language] || a.name
  let running = null // {id, name} of the app on the simulator's screen.
  // Its clock is this computer's, so it never needs the page's.
  function takeTime(req, res, q) {
    req.resume()
    const utc = Number(q.get('utc') ?? NaN), ms = Number(q.get('ms') ?? 0)
    if (!Number.isInteger(utc) || utc < 0 || !Number.isInteger(ms) || ms < 0 || ms > 999)
      return fail(res, 400, 'bad_request')
    return api(res, 200, { taken: false, time: status().time })
  }
  function status() {
    return {
      version: o.version, language: o.language, time: Math.floor(now() / 1000),
      zone: -new Date(now()).getTimezoneOffset(),
      battery: { percent: 78, charging: false }, usb: true, wifi: null,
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
    const source = catalogue.find(a => a.id === id)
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
    if (starting) return refuse(req, res, 503, 'busy')
    const installed = installedIds()
    if (req.method === 'GET' && q.get('accounts') === '1' && q.size === 1) {
      const all = builtin.map(id => ({ id, name: nameOf(catalogue.find(a => a.id === id) ?? { name: id }), ...services.about(id) }))
      return api(res, 200, { apps: all.sort((a, b) => a.name.localeCompare(b.name)) })
    }
    if (req.method === 'GET') {
      const offset = q.get('offset') ?? '0'
      if (q.size > +q.has('offset') || !/^(0|[1-9][0-9]{0,9})$/.test(offset) || +offset > installed.size)
        return fail(res, 400, 'bad_request')
      const apps = [...installed].slice(+offset, +offset + 5).map(id => {
        const a = catalogue.find(a => a.id === id)
        return { id, name: a ? nameOf(a) : id, version: packages.get(id) ?? '1.0.0', icon: a?.versions[0].icon?.join('') }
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
    if (!catalogue.some(a => a.id === id) || !existsSync(join(root, 'apps', id, 'app.json')))
      return fail(res, 404, 'missing')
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

  async function readJson(req, most = JSON_MAX) {
    let size = 0
    const chunks = []
    for await (const d of req) {
      size += d.length
      if (size <= most) chunks.push(d)
    }
    if (size > most) return null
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
    '/api/networks': ['GET', 'POST', 'DELETE'],
    '/api/apps': ['GET', 'POST'], '/api/extensions': ['GET'],
    '/api/service': ['POST'], '/api/settings': ['GET', 'POST'],
    '/api/store/package': ['PUT'], '/api/store': ['GET', 'POST'],
    '/api/status': ['GET'], '/api/time': ['POST'], '/api/files': ['GET'], '/api/file': ['GET', 'PUT', 'DELETE'], '/api/folder': ['POST'],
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
    // A path that is too long is not read at all.
    if (!q || ['path', 'from', 'to'].some(name => Buffer.byteLength(q.get(name) ?? '') > 255)) return refuse(req, res, 400, 'bad_request')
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
      case 'GET /api/networks':
        return api(res, 200, { max: NETWORKS, networks: networks.map(n => ({ id: hex(n.name), name: n.name, locked: !!n.password })) })
      case 'POST /api/networks': return addNetwork(req, res)
      case 'DELETE /api/networks': return forgetNetwork(req, res, q)
      case 'PUT /api/store/package':
      case 'GET /api/store': case 'POST /api/store':
        return shop(req, res, s, path, q)
      case 'POST /api/service': return service(req, res)
      case 'GET /api/settings': return api(res, 200, snapshot())
      case 'POST /api/settings': return changeSettings(req, res)
      case 'GET /api/status': return api(res, 200, status())
      case 'POST /api/time': return takeTime(req, res, q)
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
    ws.text(JSON.stringify({ screen: 'on' })) // Or private or off, which this one never is.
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

// The notes on the card: the name, the text and how many minutes old it is.
const NOTES = {
  en: [['Weekend', '- [x] Return the library books\n- [ ] Fix the bike light\n- [ ] Call Ewa about Sunday\n', 30],
    ['Bike shop', 'Rear light, spare inner tube\n', 60 * 26],
    ['Gift ideas', 'A good tea set, warm socks\nA scarf for Ola\n', 60 * 24 * 5]],
  pl: [['Weekend', '- [x] Oddać książki do biblioteki\n- [ ] Naprawić lampkę w rowerze\n- [ ] Zadzwonić do Ewy w sprawie niedzieli\n', 30],
    ['Sklep rowerowy', 'Tylna lampka, zapasowa dętka\n', 60 * 26],
    ['Pomysły na prezenty', 'Dobry zestaw do herbaty, ciepłe skarpety\nSzalik dla Oli\n', 60 * 24 * 5]],
  ru: [['Выходные', '- [x] Вернуть книги в библиотеку\n- [ ] Починить фонарь на велосипеде\n- [ ] Позвонить Еве насчёт воскресенья\n', 30],
    ['Веломагазин', 'Задний фонарь, запасная камера\n', 60 * 26],
    ['Идеи подарков', 'Хороший чайный набор, тёплые носки\nШарф для Оли\n', 60 * 24 * 5]],
}

export function seed(card, language, notes = language) {
  const ago = minutes => (Date.now() - minutes * 60000) / 1000
  const file = (path, data, minutes) => {
    mkdirSync(dirname(join(card, path)), { recursive: true })
    writeFileSync(join(card, path), data)
    utimesSync(join(card, path), ago(minutes), ago(minutes))
  }
  for (const [name, text, minutes] of NOTES[notes] ?? NOTES.en) file(`/notes/${name}.txt`, text, minutes)
  file(`/drawings/${TEXTS[language].drawingN.replace('{n}', 1)}.bmp`, seedDrawing(), 90)
  file('/radio/stations.m3u', readFileSync(join(root, 'apps/radio/stations.m3u')), 60 * 24 * 3)
  seedSounds(file)
  sampleApps(file, language)
  file('/system/readme.txt', 'Kept by the system. The portal lists it but does not write here.\n', 60 * 24 * 30)
}

// --- The command line ---

function main(argv) {
  const args = { port: 8080, card: 'build/portal/card', app: 'apps/snake', lang: 'pl', dev: false,
    'auto-accept': false, lan: false, 'store-flash': false, answers: '', code: '', empty: false }
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i].replace(/^--/, '')
    if (!(a in args) || !argv[i].startsWith('--')) {
      console.error('usage: node tools/portal/mock.mjs [--port 8080] [--card build/portal/card] ' +
        `[--app apps/snake | --app none] [--lang ${Object.keys(LANGUAGES).join('|')}] ` +
        '[--dev] [--auto-accept] [--lan] [--store-flash] [--answers answers.json]\n' +
        '       [--code 123456]  every code is this one\n' +
        '       [--empty]        no accounts of apps and no networks at the start')
      process.exit(2)
    }
    args[a] = typeof args[a] === 'boolean' ? true : argv[++i]
  }
  if (!Object.hasOwn(LANGUAGES, args.lang)) {
    console.error('mock.mjs: no language called ' + args.lang)
    process.exit(2)
  }
  if (args.code && !/^\d{6}$/.test(args.code)) {
    console.error('mock.mjs: a code has six digits')
    process.exit(2)
  }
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
    card: resolve(args.card), language: args.lang, dev: args.dev, storeFlash: args['store-flash'],
    answers: args.answers ? JSON.parse(readFileSync(args.answers, 'utf8')) : null,
    code: args.code,
    ...!args.empty && { accounts: EXAMPLES, networks: ['Dom', 'Biuro', 'Telefon Oli'] },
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
