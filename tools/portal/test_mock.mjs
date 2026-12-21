// The mock portal against the contract. Run: node --test tools/portal
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { mkdirSync, writeFileSync, mkdtempSync, readFileSync, rmSync, symlinkSync, utimesSync } from 'node:fs'
import { request } from 'node:http'
import { tmpdir } from 'node:os'
import { dirname, join } from 'node:path'
import { after, before, beforeEach, describe, test } from 'node:test'
import { gunzipSync } from 'node:zlib'
import { apply, W, H } from '../../components/portal/web/codec.js'
import { createPortal, etagOf, fatTime, SECURITY, sessionName, SLOT } from './mock.mjs'
import { connect } from './ws.mjs'

const card = join(mkdtempSync(join(tmpdir(), 'portal-')), 'card')
let clock = Date.UTC(2026, 11, 18, 12, 0, 0)
let answer = true
const portal = createPortal({
  card, now: () => clock, dev: true, ask: async () => answer,
  // Every test request names the address it stands for, since all of them come from 127.0.0.1.
  addressOf: req => req.headers['x-address'] ?? '127.0.0.1',
})
let port, host
const later = s => { clock += s * 1000 }

before(() => new Promise(done => portal.server.listen(0, '127.0.0.1', () => {
  port = portal.server.address().port
  host = `127.0.0.1:${port}`
  done()
})))
after(async () => {
  await portal.close()
  rmSync(dirname(card), { recursive: true, force: true })
})

// A request with the Host and, for writes, the Origin of a browser on the portal's own page.
function call(method, path, { headers = {}, body, token, chunked } = {}) {
  const h = { host, ...headers }
  if (['POST', 'PUT', 'DELETE'].includes(method) && !('origin' in h)) h.origin = `http://${h.host}`
  if (h.origin === undefined) delete h.origin
  if (token) h.cookie = `sumi=${token}`
  const data = body === undefined ? undefined : typeof body === 'object' && !Buffer.isBuffer(body) ? JSON.stringify(body) : body
  if (data !== undefined && !chunked) h['content-length'] = Buffer.byteLength(data)
  return new Promise((done, fail) => {
    const q = request({ host: '127.0.0.1', port, method, path, headers: h }, res => {
      const parts = []
      res.on('data', d => parts.push(d))
      res.on('end', () => {
        const raw = Buffer.concat(parts)
        let json
        try { json = JSON.parse(raw) } catch {}
        done({ status: res.statusCode, headers: res.headers, raw, json })
      })
    })
    q.on('error', fail)
    if (chunked) q.setHeader('transfer-encoding', 'chunked')
    q.end(data)
  })
}

async function pairNew(address = '10.0.0.200', agent = 'Mozilla/5.0 (Macintosh; Intel Mac OS X 14_0) Chrome/130.0 Safari/537.36') {
  const r = await call('POST', '/api/pair', { body: { code: portal.code }, headers: { 'x-address': address, 'user-agent': agent } })
  assert.equal(r.status, 200)
  return r.json.token
}
const pair = (code, address) => call('POST', '/api/pair', { body: { code }, headers: { 'x-address': address } })
const wrongCode = () => portal.code === '000000' ? '000001' : '000000'
// Moves past the global minute, so that tests of one address do not meet it.
const freshMinute = () => later(61)

describe('host and origin', () => {
  test('a foreign Host is refused for every request, static files too', async () => {
    for (const h of ['evil.example', `evil.example:${port}`, `localhost:${port}`, '127.0.0.1:1', '127.0.0.1'])
      for (const path of ['/', '/app.js', '/api/hello']) {
        const r = await call('GET', path, { headers: { host: h } })
        assert.equal(r.status, 421, `${h} ${path}`)
        assert.deepEqual(r.json, { error: 'host' })
      }
    assert.equal((await call('GET', '/api/hello', { headers: { host: `sumi.local:${port}` } })).status, 200)
  })

  test('a foreign Origin is refused for writes and sockets', async () => {
    const token = await pairNew()
    for (const origin of ['http://evil.example', `http://localhost:${port}`, `https://${host}`]) {
      const r = await call('POST', '/api/pair', { body: { code: '1' }, headers: { origin } })
      assert.deepEqual([r.status, r.json], [403, { error: 'origin' }])
      const p = await call('PUT', '/api/file?path=/x.txt', { body: 'x', token, headers: { origin } })
      assert.equal(p.status, 403)
      const ws = await connect(port, '/api/screen', { host, origin, cookie: `sumi=${token}` })
      assert.equal(ws.status, 403)
    }
  })

  test('a missing Origin needs a bearer token', async () => {
    const token = await pairNew()
    const r = await call('POST', '/api/folder?path=/no-origin', { token, headers: { origin: undefined } })
    assert.deepEqual([r.status, r.json], [403, { error: 'origin' }])
    const b = await call('POST', '/api/folder?path=/bearer', { headers: { origin: undefined, authorization: `Bearer ${token}` } })
    assert.equal(b.status, 200)
    // Reads need no Origin, and neither does pairing, which the command line does first.
    assert.equal((await call('GET', '/api/status', { token })).status, 200)
    const p = await call('POST', '/api/pair', { body: { code: '1' }, headers: { origin: undefined, 'x-address': '10.9.9.9' } })
    assert.equal(p.json.error, 'code')
    const ws = await connect(port, '/api/log', { host, cookie: `sumi=${token}` })
    assert.equal(ws.status, 403)
  })

  test('Origin must match the Host exactly, its port too', async () => {
    const r = await call('POST', '/api/pair', { body: { code: '1' }, headers: { origin: 'http://127.0.0.1' } })
    assert.equal(r.status, 403)
  })
})

describe('pairing', () => {
  beforeEach(freshMinute)

  test('the right code gives a token and a cookie, and a new code', async () => {
    const before = portal.code
    assert.equal((await pair(wrongCode(), '10.0.1.1')).json.error, 'code')
    const r = await pair(before, '10.0.1.1')
    assert.equal(r.status, 200)
    assert.match(r.json.token, /^[0-9a-f]{32}$/)
    assert.equal(r.headers['set-cookie'][0], `sumi=${r.json.token}; HttpOnly; SameSite=Strict; Path=/; Max-Age=7776000`)
    assert.notEqual(portal.code, before)
    assert.equal((await pair(before, '10.0.1.1')).status, 401, 'an old code is gone')
    assert.deepEqual((await call('GET', '/api/hello', { token: r.json.token })).json,
      { name: 'SumiOS', version: portal.status().version, language: 'pl', paired: true })
    assert.equal((await call('GET', '/api/hello')).json.paired, false)
  })

  test('three wrong codes lock an address for 30 s, and each further one doubles it up to 15 min', async () => {
    const a = '10.0.2.1'
    for (let i = 0; i < 3; i++) assert.equal((await pair(wrongCode(), a)).status, 401)
    let r = await pair(portal.code, a)
    assert.deepEqual([r.status, r.json], [429, { error: 'wait', wait: 30 }], 'even the right code waits')
    assert.equal((await pair(wrongCode(), '10.0.2.2')).status, 401, 'other addresses go on')
    later(29)
    assert.equal((await pair(wrongCode(), a)).json.wait, 1)
    later(1)
    for (const wait of [60, 120, 240, 480, 900, 900]) {
      assert.equal((await pair(wrongCode(), a)).status, 401)
      r = await pair(portal.code, a)
      assert.deepEqual([r.status, r.json.wait], [429, wait])
      later(wait)
    }
    assert.equal((await pair(portal.code, a)).status, 200, 'the right code clears the address')
    for (let i = 0; i < 2; i++) assert.equal((await pair(wrongCode(), a)).status, 401)
    assert.equal((await pair(wrongCode(), a)).status, 401)
    assert.equal((await pair(wrongCode(), a)).json.wait, 30, 'counted again from the start')
  })

  test('more than 10 wrong codes a minute make every address wait until the minute is over', async () => {
    for (let i = 0; i < 10; i++) {
      assert.equal((await pair(wrongCode(), `10.0.3.${i}`)).status, 401)
      later(2)
    }
    const r = await pair(portal.code, '10.0.3.99')
    assert.deepEqual([r.status, r.json], [429, { error: 'wait', wait: 40 }])
    later(39)
    assert.equal((await pair(portal.code, '10.0.3.98')).json.wait, 1)
    later(1)
    assert.equal((await pair(portal.code, '10.0.3.99')).status, 200)
  })

  test('the table keeps 16 addresses and forgets the least recently seen', async () => {
    const a = '10.0.4.1'
    for (let i = 0; i < 3; i++) assert.equal((await pair(wrongCode(), a)).status, 401)
    for (const wait of [30, 60, 120, 240, 480]) {
      later(wait)
      assert.equal((await pair(wrongCode(), a)).status, 401)
    }
    assert.equal((await pair(wrongCode(), a)).json.wait, 900)
    for (let i = 0; i < 16; i++) {
      if (i % 9 === 0) freshMinute()
      assert.equal((await pair(wrongCode(), `10.0.5.${i}`)).status, 401)
    }
    freshMinute()
    assert.equal((await pair(wrongCode(), a)).status, 401, 'forgotten, so not locked')
  })

  test('a broken body is a bad request and counts nothing', async () => {
    for (let i = 0; i < 4; i++)
      for (const body of ['{', '[1]', 'x'.repeat(2000)])
        assert.equal((await call('POST', '/api/pair', { body, headers: { 'x-address': '10.0.6.1' } })).json.error, 'bad_request')
    assert.equal((await pair(portal.code, '10.0.6.1')).status, 200)
  })

  test('codes that are not six digits count as wrong', async () => {
    for (const code of ['1', 'abcdef', 123456]) assert.equal((await pair(code, '10.0.7.1')).status, 401)
    assert.equal((await pair(portal.code, '10.0.7.1')).status, 429)
  })
})

describe('sessions', () => {
  beforeEach(freshMinute)

  test('cookie and bearer both work; logout ends one session, logout-all every one', async () => {
    const a = await pairNew(), b = await pairNew()
    assert.equal((await call('GET', '/api/status', { headers: { authorization: `Bearer ${a}` } })).status, 200)
    const out = await call('POST', '/api/logout', { token: a })
    assert.deepEqual([out.status, out.json], [200, {}])
    assert.equal((await call('GET', '/api/status', { token: a })).status, 401)
    assert.equal((await call('GET', '/api/status', { token: b })).status, 200)
    const c = await pairNew()
    assert.equal((await call('POST', '/api/logout-all', { token: c })).status, 200)
    for (const t of [b, c]) assert.equal((await call('GET', '/api/status', { token: t })).status, 401)
  })

  test('a ninth pairing replaces the least recently used session', async () => {
    const tokens = []
    for (let i = 0; i < 8; i++) {
      tokens.push(await pairNew())
      later(1)
    }
    assert.equal((await call('GET', '/api/status', { token: tokens[0] })).status, 200, 'the first is now used last')
    later(1)
    await pairNew()
    assert.equal(portal.sessions.size, 8)
    assert.equal((await call('GET', '/api/status', { token: tokens[1] })).status, 401)
    assert.equal((await call('GET', '/api/status', { token: tokens[0] })).status, 200)
  })

  test('a session unused for 90 days is gone', async () => {
    const t = await pairNew()
    later(89 * 86400)
    assert.equal((await call('GET', '/api/status', { token: t })).status, 200)
    later(90 * 86400)
    assert.equal((await call('GET', '/api/status', { token: t })).status, 401)
  })

  test('the first answer of a day sends the cookie again', async () => {
    const t = await pairNew()
    assert.equal((await call('GET', '/api/status', { token: t })).headers['set-cookie'], undefined, 'not twice a day')
    later(86400)
    const r = await call('GET', '/api/status', { token: t })
    assert.equal(r.headers['set-cookie'][0], `sumi=${t}; HttpOnly; SameSite=Strict; Path=/; Max-Age=7776000`)
    const b = await call('GET', '/api/status', { headers: { authorization: `Bearer ${t}` } })
    assert.equal(b.headers['set-cookie'], undefined, 'a bearer has no cookie')
  })

  test('names come from the User-Agent', () => {
    assert.equal(sessionName('Mozilla/5.0 (Macintosh; Intel Mac OS X 14_0) AppleWebKit Chrome/130 Safari/537'), 'Chrome on Mac')
    assert.equal(sessionName('Mozilla/5.0 (Windows NT 10.0; rv:130.0) Gecko/20100101 Firefox/130.0'), 'Firefox on Windows')
    assert.equal(sessionName('sumi/0.1'), 'sumi')
  })
})

describe('auth', () => {
  const endpoints = [
    ['POST', '/api/logout'], ['POST', '/api/logout-all'], ['GET', '/api/status'], ['GET', '/api/files?path=/'],
    ['GET', '/api/file?path=/notes/Weekend.txt'], ['PUT', '/api/file?path=/x.txt'], ['DELETE', '/api/file?path=/x.txt'],
    ['POST', '/api/service'], ['POST', '/api/folder?path=/x'], ['POST', '/api/move?from=/a&to=/b'], ['GET', '/api/dev'], ['POST', '/api/dev/system'],
  ]

  test('every endpoint but hello and pair needs a session', async () => {
    for (const [method, path] of endpoints)
      for (const token of [undefined, 'f'.repeat(32)]) {
        const r = await call(method, path, { token, body: method === 'PUT' || path.endsWith('system') ? 'x' : undefined })
        assert.deepEqual([r.status, r.json], [401, { error: 'auth' }], `${method} ${path}`)
      }
    for (const path of ['/api/screen', '/api/log']) {
      const r = await connect(port, path, { host, origin: `http://${host}` })
      assert.equal(r.status, 401, path)
    }
  })

  test('unknown paths are missing, known ones with another method a bad request', async () => {
    assert.deepEqual((await call('GET', '/api/nothing')).json, { error: 'missing' })
    for (const [m, p] of [['GET', '/api/pair'], ['POST', '/api/hello'], ['PATCH', '/api/file?path=/x'], ['GET', '/api/screen']]) {
      const r = await call(m, p)
      assert.deepEqual([r.status, r.json], [405, { error: 'bad_request' }], `${m} ${p}`)
    }
  })

  test('static files and hello need none', async () => {
    const r = await call('GET', '/')
    assert.equal(r.status, 200)
    assert.equal(r.headers['content-encoding'], 'gzip')
    assert.equal(r.headers['cache-control'], 'no-cache')
    assert.match(gunzipSync(r.raw).toString(), /<!doctype html>/i)
    const js = await call('GET', '/app.js')
    assert.deepEqual([js.status, js.headers['cache-control']], [200, 'no-cache'])
    assert.equal(js.headers.etag, etagOf(js.raw))
    assert.match(js.headers.etag, /^"[0-9a-f]{16}"$/)
    const missing = await call('GET', '/nothing.js')
    assert.equal(missing.status, 404)
    assert.match(missing.headers['content-type'], /text\/html/)
  })

  test('only the Terminal worker needs permission to compile the shell', async () => {
    const [page, worker, wasm] = await Promise.all(
      ['/', '/terminal-worker.js', '/terminal.wasm'].map(path => call('GET', path)))
    assert.doesNotMatch(page.headers['content-security-policy'], /unsafe-eval/)
    assert.match(worker.headers['content-security-policy'], /'wasm-unsafe-eval'/)
    assert.doesNotMatch(worker.headers['content-security-policy'], /'unsafe-eval'/)
    assert.equal(wasm.headers['content-type'], 'application/wasm')
    assert(WebAssembly.validate(gunzipSync(wasm.raw)))
  })

  test('a file the browser has costs a 304 without a body', async () => {
    const first = await call('GET', '/style.css')
    const again = await call('GET', '/style.css', { headers: { 'if-none-match': first.headers.etag } })
    assert.deepEqual([again.status, again.raw.length, again.headers.etag], [304, 0, first.headers.etag])
    const other = await call('GET', '/style.css', { headers: { 'if-none-match': '"0000000000000000"' } })
    assert.equal(other.status, 200)
  })

  test('every answer carries the security headers', async () => {
    const token = await pairNew('10.0.0.201')
    const answers = [await call('GET', '/'), await call('GET', '/nothing.js'), await call('GET', '/api/hello'),
      await call('GET', '/api/status', { token }), await call('GET', '/api/nothing'),
      await call('GET', '/', { headers: { host: 'evil.example' } }), await call('POST', '/api/hello')]
    for (const r of answers)
      for (const [k, v] of Object.entries(SECURITY)) assert.equal(r.headers[k.toLowerCase()], v, `${r.status} ${k}`)
    const refused = await connect(port, '/api/screen', { host, origin: `http://${host}` })
    assert.equal(refused.status, 401)
    for (const [k, v] of Object.entries(SECURITY)) assert.equal(refused.headers?.[k.toLowerCase()], v, k)
  })
})

describe('files', () => {
  let token
  before(async () => {
    freshMinute()
    token = await pairNew()
  })
  const files = path => call('GET', `/api/files?path=${encodeURIComponent(path)}`, { token })
  const put = (path, body, since) =>
    call('PUT', `/api/file?path=${encodeURIComponent(path)}${since === undefined ? '' : `&since=${since}`}`, { token, body })

  test('lists folders first, then files, each by name with case ignored', async () => {
    await call('POST', '/api/folder?path=/sort', { token })
    for (const n of ['b.txt', 'A.txt', 'c.txt']) assert.equal((await put(`/sort/${n}`, n)).status, 200)
    await call('POST', '/api/folder?path=/sort/Zed', { token })
    await call('POST', '/api/folder?path=/sort/alpha', { token })
    const r = await files('/sort')
    assert.deepEqual(r.json.entries.map(e => e.name), ['alpha', 'Zed', 'A.txt', 'b.txt', 'c.txt'])
    assert.equal(r.json.path, '/sort')
    assert.ok(r.json.total >= r.json.free && r.json.free > 0)
    const root = await files('/')
    assert.ok(root.json.entries.some(e => e.name === 'notes' && e.dir))
  })

  test('refuses paths outside the rules', async () => {
    const bad = ['', 'notes', '/notes/', '//notes', '/notes//x', '/./notes', '/notes/..', '/a\\b', '/a\x01b',
      '/' + 'x'.repeat(255)]
    for (const p of bad) assert.deepEqual((await files(p)).json, { error: 'path' }, JSON.stringify(p))
    assert.equal((await call('GET', '/api/files?path=/%FF', { token })).json.error, 'path')
    assert.equal((await call('GET', '/api/files', { token })).json.error, 'path')
    assert.equal((await files('/nothing')).json.error, 'missing')
    assert.equal((await files('/notes/Weekend.txt')).json.error, 'path')
    assert.equal((await call('GET', '/api/files?path=/&path=/notes', { token })).json.error, 'bad_request')
  })

  test('+ in a query is a space', async () => {
    await put('/notes/plus space.txt', 'p')
    const r = await call('GET', '/api/file?path=/notes/plus+space.txt', { token })
    assert.equal(r.raw.toString(), 'p')
  })

  test('writes, reads and downloads a file', async () => {
    const r = await put('/notes/a+b ł.txt', 'zażółć')
    assert.equal(r.status, 200)
    assert.deepEqual(Object.keys(r.json), ['name', 'dir', 'size', 'time'])
    assert.deepEqual([r.json.name, r.json.dir, r.json.size], ['a+b ł.txt', false, Buffer.byteLength('zażółć')])
    const g = await call('GET', `/api/file?path=${encodeURIComponent('/notes/a+b ł.txt')}`, { token })
    assert.deepEqual([g.status, g.raw.toString(), g.headers['content-type']], [200, 'zażółć', 'text/plain; charset=utf-8'])
    assert.equal(g.headers['content-disposition'], undefined)
    const d = await call('GET', `/api/file?path=${encodeURIComponent('/notes/a+b ł.txt')}&download=1`, { token })
    assert.match(d.headers['content-disposition'], /^attachment/)
    assert.equal((await call('GET', '/api/file?path=/drawings', { token })).json.error, 'path')
    assert.equal((await call('GET', '/api/file?path=/none.txt', { token })).json.error, 'missing')
  })

  test('a write with since meets a newer file with 409 and writes nothing', async () => {
    const first = await put('/notes/since.txt', 'one')
    const path = join(card, 'notes/since.txt')
    const newer = Date.now() / 1000 + 120
    utimesSync(path, newer, newer)
    const time = fatTime(newer * 1000)
    const r = await put('/notes/since.txt', 'two', first.json.time)
    assert.deepEqual([r.status, r.json], [409, { error: 'changed', time }])
    assert.equal(readFileSync(path, 'utf8'), 'one')
    const ok = await put('/notes/since.txt', 'three', time)
    assert.equal(ok.status, 200)
    assert.equal(readFileSync(path, 'utf8'), 'three')
    assert.equal((await put('/notes/new-with-since.txt', 'x', 0)).status, 200, 'no file, nothing to meet')
  })

  test('answers missing parents, taken names, full folders and missing lengths', async () => {
    assert.deepEqual((await put('/nowhere/x.txt', 'x')).json, { error: 'missing' })
    assert.equal((await call('POST', '/api/folder?path=/nowhere/x', { token })).json.error, 'missing')
    assert.equal((await call('POST', '/api/folder?path=/notes', { token })).json.error, 'exists')
    assert.equal((await put('/notes', 'x')).json.error, 'exists')
    const chunked = await call('PUT', '/api/file?path=/chunked.txt', { token, body: 'x', chunked: true })
    assert.deepEqual([chunked.status, chunked.json.error], [400, 'bad_request'])
    await call('POST', '/api/folder?path=/full', { token })
    await put('/full/x.txt', 'x')
    assert.deepEqual((await call('DELETE', '/api/file?path=/full', { token })).json, { error: 'not_empty' })
    assert.equal((await call('DELETE', '/api/file?path=/full/x.txt', { token })).status, 200)
    assert.equal((await call('DELETE', '/api/file?path=/full', { token })).status, 200)
    assert.equal((await call('DELETE', '/api/file?path=/full', { token })).json.error, 'missing')
  })

  test('moves and renames', async () => {
    await put('/m1.txt', 'm')
    await put('/m2.txt', 'm')
    assert.equal((await call('POST', '/api/move?from=/m1.txt&to=/m2.txt', { token })).json.error, 'exists')
    const r = await call('POST', '/api/move?from=/m1.txt&to=/notes/m3.txt', { token })
    assert.equal(r.status, 200)
    assert.equal((await call('GET', '/api/file?path=/notes/m3.txt', { token })).raw.toString(), 'm')
    assert.equal((await call('POST', '/api/move?from=/m1.txt&to=/m4.txt', { token })).json.error, 'missing')
    assert.equal((await call('POST', '/api/move?from=/notes&to=/notes/inner', { token })).json.error, 'path')
    assert.equal((await call('POST', '/api/move?from=/m2.txt&to=/m2.txt/', { token })).json.error, 'path')
  })

  test('private profiles, VPN root and FAT spellings stay out of every paired file operation', async () => {
    mkdirSync(join(card, 'vpn'))
    writeFileSync(join(card, 'vpn', 'client.ovpn'), 'fixture')
    assert.ok(!(await files('/')).json.entries.some(e => e.name === 'vpn'))
    mkdirSync(join(card, 'accounts'))
    writeFileSync(join(card, 'accounts', 'mail.ini'), 'fixture')
    assert.ok(!(await files('/')).json.entries.some(e => e.name === 'accounts'))
    assert.equal((await call('POST', '/api/service', { token, body: 'mail\nlist\n' })).json.error, 'https')
    for (const root of ['/vpn', '/vPn', '/VPN. . ', '/vpn~1', '/VPN~1234.', '/accounts', '/ACCOUNTS. ', '/accoun~1']) {
      const file = encodeURIComponent(root + '/client.ovpn')
      for (const response of [
        await files(root), await put(root + '/wg0.conf', 'fixture'),
        await call('GET', '/api/file?download=1&path=' + file, { token }),
        await call('POST', '/api/folder?path=' + file, { token }),
        await call('DELETE', '/api/file?path=' + file, { token }),
        await call('POST', '/api/move?from=' + file + '&to=/public', { token }),
        await call('POST', '/api/move?from=/public&to=' + file, { token }),
      ]) assert.deepEqual([response.status, response.json], [400, { error: 'path' }])
    }
    assert.equal(readFileSync(join(card, 'vpn', 'client.ovpn'), 'utf8'), 'fixture')
  })

  test('folders the system keeps are listed but refuse writes', async () => {
    assert.ok((await files('/')).json.entries.some(e => e.name === 'system'))
    assert.equal((await files('/system')).status, 200)
    const refused = [
      await put('/system/x.txt', 'x'),
      await call('POST', '/api/folder?path=/system/x', { token }),
      await call('DELETE', '/api/file?path=/system/readme.txt', { token }),
      await call('DELETE', '/api/file?path=/system', { token }),
      await call('POST', '/api/move?from=/system/readme.txt&to=/r.txt', { token }),
      await call('POST', '/api/move?from=/m2.txt&to=/system/m2.txt', { token }),
    ]
    for (const r of refused) assert.deepEqual([r.status, r.json], [403, { error: 'path' }])
  })

  test('the names of unfinished uploads cannot be taken', async () => {
    const name = '.portal-0123456789ab.part'
    const refused = [
      await put(`/${name}`, 'x'),
      await call('POST', `/api/folder?path=/${name}`, { token }),
      await call('POST', `/api/move?from=/m2.txt&to=/${name}`, { token }),
    ]
    for (const r of refused) assert.deepEqual([r.status, r.json], [400, { error: 'path' }])
    assert.equal((await put('/.portal-0123456789ag.part', 'x')).status, 200)
  })

  test('a link that leads off the card is refused', async () => {
    symlinkSync(tmpdir(), join(card, 'out'))
    assert.equal((await files('/out')).json.error, 'path')
    assert.ok(!(await files('/')).json.entries.some(e => e.name === 'out'))
  })
})

describe('live screen', () => {
  let token
  before(async () => {
    freshMinute()
    token = await pairNew()
  })
  const idle = async () => {
    for (let i = 0; i < 100 && portal.viewers; i++) await new Promise(done => setTimeout(done, 10))
    assert.equal(portal.viewers, 0)
  }
  beforeEach(idle)
  const open = () => connect(port, '/api/screen', { host, origin: `http://${host}`, cookie: `sumi=${token}` })

  // Collects binary messages until `ends` frame ends, applying them to `pixels`.
  function pictures(ws, pixels, ends, columns) {
    return new Promise((done, fail) => {
      let seen = 0
      ws.onMessage = (data, binary) => {
        assert.ok(binary)
        if (data[0] === 1) for (let x = data[1]; x < data[1] + data[2]; x++) columns?.add(x)
        const n = apply(data, pixels)
        if (n < 0) fail(new Error('a broken message'))
        seen += n
        if (seen >= ends) done()
      }
    })
  }

  test('the first picture is whole, and keys change what comes next', async () => {
    const ws = await open()
    const pixels = new Uint16Array(W * H).fill(0x0841), columns = new Set()
    await pictures(ws, pixels, 1, columns)
    assert.equal(columns.size, W)
    // The generated picture holds a 16 x 16 square at 112, 60.
    const square = pixels[(60 + 8) * W + 120]
    ws.text(JSON.stringify({ key: 0xF703, held: 0, kind: 'press' }))
    ws.text(JSON.stringify({ key: 0xF703, held: 0, kind: 'release' }))
    for (let i = 0; i < 40 && pixels[(60 + 8) * W + 130] !== square; i++) await pictures(ws, pixels, 1)
    assert.equal(pixels[(60 + 8) * W + 130], square, 'the square moved right')
    ws.close()
  })

  test('a standard WebSocket client gets the first picture too', async () => {
    const ws = new WebSocket(`ws://${host}/api/screen`, { headers: { cookie: `sumi=${token}`, origin: `http://${host}` } })
    ws.binaryType = 'arraybuffer'
    const pixels = new Uint16Array(W * H)
    await new Promise((done, fail) => {
      ws.onmessage = e => { if (apply(new Uint8Array(e.data), pixels) > 0) done() }
      ws.onclose = e => fail(new Error(`closed ${e.code}`))
    })
    ws.onclose = null
    ws.send(JSON.stringify({ key: 97, held: 0, kind: 'press' }))
    ws.close()
  })

  test('a third viewer is refused with 1013', async () => {
    const a = await open(), b = await open()
    const c = await open()
    const code = await new Promise(done => { c.onClose = done })
    assert.equal(code, 1013)
    a.close()
    b.close()
  })

  test('logging out closes the sockets of that session', async () => {
    const t = await pairNew()
    const ws = await connect(port, '/api/screen', { host, origin: `http://${host}`, cookie: `sumi=${t}` })
    const closed = new Promise(done => { ws.onClose = done })
    await call('POST', '/api/logout', { token: t })
    assert.equal(await closed, 1008)
  })
})

describe('dev mode and the log', () => {
  let token
  before(async () => {
    freshMinute()
    token = await pairNew()
  })

  test('the log starts with what came before', async () => {
    portal.log('a line from before')
    const ws = await connect(port, '/api/log', { host, origin: `http://${host}`, cookie: `sumi=${token}` })
    const lines = []
    await new Promise(done => {
      ws.onMessage = line => {
        lines.push(line)
        if (line === 'a line from after') done()
      }
      setTimeout(() => portal.log('a line from after'), 50)
    })
    assert.ok(lines.includes('a line from before'))
    assert.ok(lines.every(l => !l.includes('\n')))
    ws.close()
  })

  test('a pushed system waits for the device: yes restarts, no declines', async () => {
    assert.deepEqual((await call('GET', '/api/dev', { token })).json, { on: true })
    answer = true
    const yes = await call('POST', '/api/dev/system', { token, body: Buffer.alloc(1000) })
    assert.deepEqual([yes.status, yes.json], [200, { restart: true }])
    answer = false
    const no = await call('POST', '/api/dev/system', { token, body: Buffer.alloc(1000) })
    assert.deepEqual([no.status, no.json], [409, { error: 'declined' }])
    const big = await call('POST', '/api/dev/system', { token, body: Buffer.alloc(SLOT + 1) })
    assert.deepEqual([big.status, big.json], [413, { error: 'too_large' }])
  })

  test('with dev mode off a push is refused', async () => {
    const off = createPortal({ card, dev: false })
    await new Promise(done => off.server.listen(0, '127.0.0.1', done))
    const p = off.server.address().port, h = `127.0.0.1:${p}`
    const pairing = await new Promise(done => {
      const q = request({ host: '127.0.0.1', port: p, method: 'POST', path: '/api/pair',
        headers: { host: h, origin: `http://${h}`, 'content-type': 'application/json' } }, res => {
        let s = ''
        res.on('data', d => { s += d })
        res.on('end', () => done(JSON.parse(s)))
      })
      q.end(JSON.stringify({ code: off.code }))
    })
    const r = await new Promise(done => {
      const q = request({ host: '127.0.0.1', port: p, method: 'POST', path: '/api/dev/system',
        headers: { host: h, authorization: `Bearer ${pairing.token}`, 'content-length': 3 } }, res => {
        let s = ''
        res.on('data', d => { s += d })
        res.on('end', () => done([res.statusCode, JSON.parse(s)]))
      })
      q.end('abc')
    })
    assert.deepEqual(r, [403, { error: 'dev_off' }])
    await off.close()
  })
})

test('status follows the contract', async () => {
  freshMinute()
  const token = await pairNew()
  const s = (await call('GET', '/api/status', { token })).json
  assert.deepEqual(Object.keys(s), ['version', 'language', 'time', 'zone', 'battery', 'wifi', 'app', 'dev'])
  assert.equal(s.time, Math.floor(clock / 1000))
  assert.equal(s.app, null)
})

test('launcher lists installed apps only and accepts only a paired launch by id', async () => {
  freshMinute()
  const path = '/api/apps'
  assert.equal((await call('GET', path)).status, 401)
  assert.equal((await call('POST', path, { body: 'calculator' })).status, 401)
  const token = await pairNew()
  const { apps, next } = (await call('GET', path, { token })).json
  assert.deepEqual(apps.map(a => a.id), ['calculator', 'notes'])
  assert(apps.every(a => a.name && a.icon))
  assert.equal(next, 0)
  assert.equal((await call('GET', path + '?offset=1', { token })).json.apps[0].id, 'notes')
  assert.equal((await call('GET', path + '?offset=3', { token })).status, 400)
  for (const body of ['../calculator', 'a/b', 'snake ', 'bad\0id', '']) {
    assert.equal((await call('POST', path, { token, body })).status, 400)
  }
  assert.equal((await call('POST', path, { token, body: 'calendar' })).status, 409)
  assert.equal((await call('POST', path, { token, body: 'calculator', headers: { origin: 'https://example.com' } })).status, 403)
})

test('settings require a session, apply only a valid patch and reject stale edits', async () => {
  freshMinute()
  const path = '/api/settings'
  assert.equal((await call('GET', path)).status, 401)
  const token = await pairNew()
  const get = async () => (await call('GET', path, { token })).json
  const post = body => call('POST', path, { token, body })
  const before = await get()
  assert.equal(before.cities.length, 85)
  assert.ok(before.cities.every(name => typeof name === 'string'))
  const { version } = before
  for (const patch of [{ wifi: false }, { done: true }, { language: 'zz' }, { city: 85 },
    { brightness: 0 }, { volume: 11 }, { clock_24: 1 }, { always_on: true, screen_off: 4 }])
    assert.equal((await post({ version, ...patch })).status, 400)
  assert.deepEqual(await get(), before)
  const saved = await post({ version, brightness: 3, bluetooth: false })
  assert.equal(saved.status, 200)
  assert.deepEqual(saved.json, { ...before, version: version + 1, brightness: 3, bluetooth: false })
  assert.equal((await post({ version, volume: 8 })).status, 409)
  assert.deepEqual(await get(), saved.json)
})

test('Store requires pairing and a fresh selection, with a paged installed list and a cancellable download', async () => {
  freshMinute()
  const path = '/api/store'
  const token = await pairNew(), other = await pairNew()
  const state = () => call('GET', path, { token })
  const post = (body, key = token) => call('POST', path, { token: key, body })
  for (const url of [path, path + '/installed?offset=0', path + '/catalog'])
    assert.equal((await call('GET', url)).status, 401)
  assert.equal((await call('POST', path, { body: 'select qr' })).status, 401)
  const { offers, results } = await import('../../components/portal/web/win-store.js')
  const index = (await call('GET', path + '/catalog', { token })).json
  const apps = offers(index, 4)
  assert.equal(apps.length, 200)
  assert.equal(apps.filter(a => a.path).length, apps.length)
  const sample = index.apps.at(-1).id
  assert.match(sample, /^sample\d+$/)
  assert.equal(results(apps, new Set(), false, sample.replace('sample', 'przyklad '), 0)[0].id, sample)
  assert.equal(results(apps, new Set(['qr']), true, '', 3)[0].id, 'qr')
  for (const body of ['install qr 0', 'stop', 'close', 'close 001', 'stop 4294967296', 'select ../qr'])
    assert.equal((await post(body)).status, 400, body)
  const selected = (await post('select qr')).json
  assert.equal(selected.apps[0].card, true)
  assert.equal((await call('GET', path, { token: other })).json.state, 'busy')
  assert.equal((await post('select qr', other)).status, 503)
  const n = selected.token
  for (const op of ['install qr', 'stop', 'close'])
    assert.equal((await post(op + ' ' + (n + 1))).status, 409)
  assert.equal((await post('install reader ' + n)).status, 409)
  assert.equal((await post('install qr ' + n)).json.state, 'downloading')
  later(0.5)
  assert((await state()).json.done > 0)
  assert.equal((await post('stop ' + n)).json.why, 'stopped')
  assert.equal((await post('close ' + n)).json.state, 'closed')
  const old = (await post('select qr')).json.token
  later(91)
  assert.equal((await post('install qr ' + old)).status, 409)
  for (let i = 1; i <= 33; i++) {
    const id = 'sample' + String(i).padStart(3, '0')
    const s = (await post('select ' + id)).json
    assert.equal((await post('install ' + id + ' ' + s.token)).json.state, 'downloading')
    later(3)
    assert.equal((await state()).json.state, 'done')
  }
  const ids = async offset => (await call('GET', path + '/installed?offset=' + offset, { token })).json
  assert.equal((await ids(0)).next, 32)
  assert.deepEqual(await ids(32), { next: 0, ids: ['sample031', 'sample032', 'sample033'] })
  const last = (await post('select sample033')).json
  assert.equal((await post('remove sample033 ' + last.token)).json.state, 'writing')
  later(1)
  assert.equal((await state()).json.state, 'done')
  assert.deepEqual((await ids(32)).ids, ['sample031', 'sample032'])
})

test('Portal dictionaries match in Node, the firmware and the mock', async () => {
  const { PL, EN } = await import('../../components/portal/web/i18n.js')
  const pack = fileURLToPath(new URL('./pack.py', import.meta.url))
  const firmware = execFileSync(process.env.PYTHON || 'python3', [pack, '--i18n'])
  const response = await call('GET', '/i18n.js')
  assert.equal(response.status, 200)
  assert.deepEqual(gunzipSync(response.raw), firmware)
  // A data URL cannot resolve any relative imports, just like a standalone packed module.
  const packed = await import('data:text/javascript;base64,' + firmware.toString('base64'))
  assert.deepEqual(packed.PL, PL)
  assert.deepEqual(packed.EN, EN)
  assert.deepEqual(Object.keys(PL).sort(), Object.keys(EN).sort())
  const params = s => (s.match(/\{\w+\}/g) ?? []).sort()
  for (const key of Object.keys(EN)) {
    const values = (dict, forms) => {
      const value = dict[key]
      if (typeof value === 'string') return [value]
      if (Array.isArray(value)) return value
      assert.deepEqual(Object.keys(value).sort(), forms, key)
      for (const form of forms) {
        assert(value[form].trim(), key)
        assert.deepEqual(params(value[form]), params(value.other), key)
      }
      return [value.other]
    }
    const pl = values(PL, ['few', 'many', 'one', 'other']), en = values(EN, ['one', 'other'])
    assert.equal(pl.length, en.length, key)
    pl.forEach((v, i) => {
      assert(v.trim() && en[i].trim(), key)
      assert.deepEqual(params(v), params(en[i]), key)
    })
  }
  assert.equal(packed.t('notesCount', { n: 2 }), '2 notatki')
})

test('Store translations only fill in known, unchanged English summaries', async () => {
  const { offers } = await import('../../components/portal/web/win-store.js')
  const { PL, EN } = await import('../../components/portal/web/i18n.js')
  const qr = { id: 'qr', name: 'QR', summary: EN.shopSummary_qr, versions: [{ api: 4, size: 12, version: '1' }] }
  const summary = fields => offers({ format: 1, apps: [{ ...qr, ...fields }] }, 4)[0].summary
  assert.equal(summary({}), PL.shopSummary_qr)
  assert.equal(summary({ summary: 'Updated text' }), 'Updated text')
  assert.equal(summary({ summaries: { pl: 'Opis z katalogu' } }), 'Opis z katalogu')
})

test('USB packages use only exact official paths and bounded package metadata', async () => {
  const { packageURL } = await import('../../components/portal/web/store-package.js')
  const a = { id: 'qr', version: '1.2.3-alpha.1', size: 262144, sha256: 'a0'.repeat(32), file: 'store/qr/1.2.3-alpha.1.app' }
  assert.equal(packageURL(a), 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/' + a.file)
  for (const file of ['https://other.invalid/', '/store/', a.file + '?test', 'store/qr/../x.app', 'store/qr/%2e.app'])
    assert.equal(packageURL({ ...a, file }), null)
  for (const version of ['../../x', '1.2', '1.2.3-x/path', '1.2.3-1234567890'])
    assert.equal(packageURL({ ...a, version, file: 'store/qr/' + version + '.app' }), null)
  for (const bad of [{ id: '..' }, { sha256: 'f'.repeat(63) }, { size: 99 }, { size: 262145 }, { size: 200.5 }])
    assert.equal(packageURL({ ...a, ...bad }), null)
})

test('USB Store accepts only the selected real package, in order, and checks its SHA-256', async () => {
  const usb = createPortal({ card, now: () => clock, storeUSB: true })
  await new Promise(resolve => usb.server.listen(0, '127.0.0.1', resolve))
  const origin = 'http://127.0.0.1:' + usb.server.address().port
  try {
    const auth = await fetch(origin + '/api/pair', { method: 'POST', headers: { origin }, body: JSON.stringify({ code: usb.code }) })
    const headers = { origin, cookie: 'sumi=' + (await auth.json()).token }
    const url = origin + '/api/store'
    const command = async body => (await fetch(url, { method: body ? 'POST' : 'GET', body, headers })).json()
    const ids = async () => (await (await fetch(url + '/installed?offset=0', { headers })).json()).ids
    const put = (token, offset, body) => fetch(url + '/package?id=qr&token=' + token + '&offset=' + offset,
      { method: 'PUT', body, headers })
    assert.equal((await command('select unknown')).why, 'unknown')
    const s = await command('select qr'), n = s.token
    assert(s.usb)
    const bytes = readFileSync(new URL('../../' + s.apps[0].file, import.meta.url))
    assert.equal(bytes.length, s.apps[0].size)
    await command('install qr ' + n)
    later(3)
    assert.equal((await command()).state, 'downloading')
    assert.equal((await put(n, 1, bytes.subarray(0, 100))).status, 409)
    assert.equal((await put(n + 1, 0, bytes.subarray(0, 100))).status, 409)
    assert.equal((await put(n, 0, bytes.subarray(0, 2049))).status, 400)
    assert.equal((await put(n, 0, bytes.subarray(0, 100))).status, 200)
    assert.equal((await put(n, 0, bytes.subarray(0, 100))).status, 409)
    await command('stop ' + n)
    assert.equal((await put(n, 100, bytes.subarray(100, 200))).status, 409)
    assert(!(await ids()).includes('qr'))
    for (const damaged of [true, false]) {
      const t = (await command('select qr')).token
      await command('install qr ' + t)
      const data = Buffer.from(bytes)
      if (damaged) data[99] ^= 1
      for (let i = 0; i < bytes.length; i += 2048) {
        const part = data.subarray(i, i + 2048)
        assert.equal((await (await put(t, i, part)).json()).next, i + part.length)
      }
      later(1)
      const state = await command()
      assert.equal(state.state, damaged ? 'failed' : 'done')
      if (damaged) assert.equal(state.why, 'damaged')
      assert.equal((await ids()).includes('qr'), !damaged)
    }
  } finally { await usb.close() }
})

test('canned answers stand in for the services of apps, for a paired browser only', async () => {
  const folder = mkdtempSync(join(tmpdir(), 'portal-answers-'))
  const portal = createPortal({ card: join(folder, 'card'), answers: { hello: { list: 'One\n' } } })
  await new Promise(done => portal.server.listen(0, '127.0.0.1', done))
  const base = `http://127.0.0.1:${portal.server.address().port}`
  const post = (path, body, cookie = '') => fetch(base + path, { method: 'POST', body, headers: { origin: base, cookie } })
  try {
    assert.equal((await post('/api/service', 'hello\nlist\n0')).status, 401)
    const { token } = await (await post('/api/pair', JSON.stringify({ code: portal.code }))).json()
    const ask = async body => {
      const res = await post('/api/service', body, 'sumi=' + token)
      return [res.status, await res.text()]
    }
    assert.deepEqual(await ask('hello\nlist\n0'), [200, 'One\n'])
    assert.deepEqual(await ask('hello\nsettings\n'), [200, ''])
    for (const body of ['hello\nother\n', 'mail\nlist\n', 'constructor\nname\n', 'hello'])
      assert.deepEqual(await ask(body), [409, '{"error":"service","code":-4}'], body)
  } finally {
    await portal.close()
    rmSync(folder, { recursive: true, force: true })
  }
})
