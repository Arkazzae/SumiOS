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
import { LANGUAGES, TEXTS } from '../../components/portal/text/load.mjs'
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
      '/a:b', '/a?/b', '/a.', '/a /b']
    for (const p of bad) assert.deepEqual((await files(p)).json, { error: 'path' }, JSON.stringify(p))
    assert.equal((await call('GET', '/api/files?path=/%FF', { token })).json.error, 'path')
    assert.equal((await call('GET', '/api/files', { token })).json.error, 'path')
    assert.equal((await files('/nothing')).json.error, 'missing')
    assert.equal((await files('/notes/Weekend.txt')).json.error, 'path')
    assert.equal((await call('GET', '/api/files?path=/&path=/notes', { token })).json.error, 'bad_request')
    assert.equal((await files('/' + 'x'.repeat(255))).json.error, 'bad_request')
    assert.equal((await files('/' + 'x'.repeat(254))).json.error, 'missing')
    assert.equal((await call('DELETE', '/api/file?path=/', { token })).status, 400)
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

  test('sends a part of a file as the device does', async () => {
    await put('/notes/range.txt', '0123456789')
    const part = (path, headers) => call('GET', `/api/file?path=${path}`, { token, headers })
    for (const [range, from, to] of [['bytes=0-1', 0, 1], ['bytes=0-', 0, 9], ['Bytes=3-3 ', 3, 3], ['bytes=8-20', 8, 9],
      ['bytes=-4', 6, 9], ['bytes=-40', 0, 9], ['bytes=9-99999999999999999999', 9, 9]]) {
      const r = await part('/notes/range.txt', { Range: range })
      assert.deepEqual([r.status, r.raw.toString(), r.headers['content-range'], r.headers['accept-ranges'], r.headers['content-length']],
        [206, '0123456789'.slice(from, to + 1), `bytes ${from}-${to}/10`, 'bytes', String(to - from + 1)], range)
    }
    for (const range of ['bytes=10-', 'bytes=-0', 'bytes=99999999999-']) {
      const r = await part('/notes/range.txt', { Range: range })
      assert.deepEqual([r.status, r.json, r.headers['content-range']], [416, { error: 'bad_request' }, 'bytes */10'], range)
    }
    for (const range of ['bytes=5-4', 'bytes=1-2,4-5', 'bytes=-', 'bytes=', 'items=0-1', '0-1', 'bytes=1-2x', 'bytes=--1']) {
      const r = await part('/notes/range.txt', { Range: range })
      assert.deepEqual([r.status, r.raw.length, r.headers['accept-ranges']], [200, 10, undefined], range)
    }
    assert.equal((await part('/notes/range.txt', { Range: 'bytes=0-1', 'If-Range': '"a"' })).status, 200)
    await put('/notes/none.txt', '')
    assert.equal((await part('/notes/none.txt', { Range: 'bytes=0-' })).headers['content-range'], 'bytes */0')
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
    assert.deepEqual((await call('POST', '/api/service', { token, body: 'mail\nlist\n' })).json, { error: 'service', code: -2 })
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
        if (!binary) return assert.deepEqual(JSON.parse(data), { screen: 'on' })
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
      ws.onmessage = e => { if (typeof e.data !== 'string' && apply(new Uint8Array(e.data), pixels) > 0) done() }
      ws.onclose = e => fail(new Error(`closed ${e.code}`))
    })
    ws.onclose = null
    ws.send(JSON.stringify({ key: 97, held: 0, kind: 'press' }))
    ws.close()
  })

  test('a second viewer is refused with 1013', async () => {
    const a = await open(), b = await open()
    const code = await new Promise(done => { b.onClose = done })
    assert.equal(code, 1013)
    a.close()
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
  assert.deepEqual(Object.keys(s), ['version', 'language', 'time', 'zone', 'battery', 'usb', 'wifi', 'app', 'dev'])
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
  assert.deepEqual(apps.map(a => a.id), ['calculator', 'notes', 'level'])
  assert(apps.every(a => a.name && a.icon && /^\d+\.\d+\.\d+/.test(a.version)))
  assert.equal(next, 0)
  assert.equal((await call('GET', path + '?offset=1', { token })).json.apps[0].id, 'notes')
  assert.equal((await call('GET', path + '?offset=4', { token })).status, 400)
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

test('Store takes the catalogue as it is published and only offers what this system runs', async () => {
  const { offers, results } = await import('../../components/portal/web/win-store.js')
  const { setLanguage } = await import('../../components/portal/web/i18n.js')
  const index = JSON.parse(readFileSync(new URL('../../sumios.json', import.meta.url)))
  const apps = offers(index, 4)
  assert.equal(apps.length, index.apps.length)
  assert(apps.every(a => a.path && a.file && a.sha256))
  const snake = version => ({ format: 1, apps: [{ id: 'snake', name: 'Snake', names: { pl: 'Wąż' }, versions: version }] })
  const v = (version, api) => ({ version, api, size: 9 })
  assert.equal(offers(snake([v('3', 5), v('2', 4), v('1', 3)]), 4)[0].version, '2')
  assert.equal(offers(snake([v('3', 5), v('1', 3)]), 4)[0].version, '3') // To say that it needs a newer system.
  const sdk = { ...v('4', 4), needs: 142 }
  assert.equal(offers(snake([sdk]), 4, 141)[0].incompatible, true)
  assert.equal(offers(snake([sdk]), 4, 142)[0].incompatible, false)
  const fallback = offers(snake([sdk, v('3', 4)]), 4, 141)[0]
  assert.equal(fallback.version, '3')
  assert.equal(fallback.newerSystem, true)
  assert.deepEqual(offers(snake([]), 4), [])
  for (const wrong of [null, {}, { format: 2, apps: [] }, { format: 1, apps: {} }]) assert.throws(() => offers(wrong, 4))
  await setLanguage('pl', TEXTS.pl)
  assert.equal(results(offers(index, 4), 'waz')[0]?.id, 'snake')
  await setLanguage('en')
  assert.equal(results(apps, 'SNA')[0].id, 'snake')
  assert.deepEqual(results(apps, 'nosuchapp'), [])
  // A category finds its apps too, after those with the word in their name.
  const servers = apps.filter(a => a.category === 'servers').map(a => a.id)
  assert(servers.length)
  assert.deepEqual(results(apps, 'servers').map(a => a.id).filter(id => servers.includes(id)).sort(), servers.sort())
})

test('Store puts every app on a shelf that has a name', async () => {
  const { CATEGORIES, offers } = await import('../../components/portal/web/win-store.js')
  const index = JSON.parse(readFileSync(new URL('../../sumios.json', import.meta.url)))
  const apps = offers(index, 6)
  assert.deepEqual([...new Set(apps.map(a => a.category))].sort(), [...CATEGORIES].sort())
  for (const id of CATEGORIES) assert(TEXTS.en['shopCat_' + id], id)
  const one = more => offers({ format: 1, apps: [{ id: 'a', name: 'A', versions: [{ version: '1', api: 1, size: 9 }], ...more }] }, 1)[0].category
  assert.equal(one({ category: 'sound' }), 'sound')
  assert.equal(one({ category: 'from-later' }), 'tools')
  assert.equal(one({}), '') // An index from before the categories.
})

test('Store orders versions as the Cardputer does', async () => {
  const { compareVersions } = await import('../../components/portal/web/win-store.js')
  const order = ['1.0.0-alpha.9', '1.0.0-alpha.10', '1.0.0-beta.1', '1.0.0', '1.0.1', '1.2.0', '1.10.0', '2.0.0-rc.1', '2.0.0']
  for (const [i, a] of order.entries()) {
    for (const [j, b] of order.entries()) assert.equal(Math.sign(compareVersions(a, b)), Math.sign(i - j), `${a} ${b}`)
  }
})

test('Store picks a ground from a picture that white text stays readable on', async () => {
  const { ground } = await import('../../components/portal/web/win-store.js')
  const picture = (...colours) => Uint8ClampedArray.from(Array(300).fill(colours).flat(2))
  const light = hex => [1, 3, 5].map(at => parseInt(hex.slice(at, at + 2), 16) / 255)
    .map(c => c <= .03928 ? c / 12.92 : ((c + .055) / 1.055) ** 2.4).reduce((sum, c, i) => sum + c * [.2126, .7152, .0722][i], 0)
  assert.deepEqual(ground(picture([0, 0, 0, 255], [240, 240, 240, 255])), ['#262930', '#1d2026']) // No colour in it.
  for (const colour of [[255, 230, 0], [30, 120, 255], [0, 255, 120], [255, 60, 160], [150, 90, 40], [255, 255, 90]]) {
    const two = ground(picture([...colour, 255], [0, 0, 0, 255]))
    assert.equal(two.length, 2)
    for (const c of two) assert(1.05 / (light(c) + .05) >= 7, `${colour} gives ${c}`)
  }
})

test('Every published app has its icon in colour for the Store', async () => {
  const response = await call('GET', '/app-icons.json')
  assert.equal(response.status, 200)
  assert.match(response.headers['content-type'], /application\/json/)
  const packed = execFileSync(process.env.PYTHON || 'python3', [fileURLToPath(new URL('./pack.py', import.meta.url)), '--show', 'app-icons.json'])
  assert.deepEqual(gunzipSync(response.raw), packed)
  const icons = JSON.parse(packed)
  const index = JSON.parse(readFileSync(new URL('../../sumios.json', import.meta.url)))
  for (const { id } of index.apps) assert.match(icons[id] ?? '', /^<svg [^]+<\/svg>$/, id)
})

test('Portal texts match in Node, the firmware and the mock', async () => {
  const pack = fileURLToPath(new URL('./pack.py', import.meta.url))
  const python = process.env.PYTHON || 'python3'
  const firmware = path => execFileSync(python, [pack, '--show', path])
  const module = firmware('i18n.js')
  const paths = Object.keys(TEXTS).filter(lang => lang !== 'en').map(lang => `text/${lang}.json`)
  for (const path of ['i18n.js', ...paths]) {
    const response = await call('GET', '/' + path)
    assert.equal(response.status, 200)
    assert.match(response.headers['content-type'], path === 'i18n.js' ? /javascript/ : /application\/json/)
    assert.deepEqual(gunzipSync(response.raw), firmware(path), path)
  }
  // English is in the module, and languages.json is no language.
  for (const path of ['en', 'languages']) assert.equal((await call('GET', `/text/${path}.json`)).status, 404)
  // A data URL cannot resolve any relative imports, just like a standalone packed module.
  const packed = await import('data:text/javascript;base64,' + module.toString('base64'))
  assert.deepEqual(packed.EN, TEXTS.en)
  assert.deepEqual(packed.LANGUAGES, LANGUAGES)
  assert.equal(packed.language(), 'en')

  // The browser fetches the other languages, and English stands in when that fails.
  const real = globalThis.fetch
  let fails = 1, asked = []
  globalThis.fetch = async url => {
    asked.push(url)
    if (fails-- > 0) throw Error('offline')
    return { ok: true, json: async () => JSON.parse(firmware(url.slice(1))) }
  }
  try {
    await packed.setLanguage('pl')
    assert.deepEqual([packed.language(), packed.t('notesCount', { n: 2 })], ['pl', '2 notatki'])
    await packed.setLanguage('ru')
    assert.deepEqual([packed.language(), packed.locale(), packed.t('settings')], ['ru', 'ru-RU', 'Настройки'])
    assert.deepEqual([1, 2, 5, 11, 21, 22, 1.5].map(n => packed.t('notesCount', { n })),
      ['1 заметка', '2 заметки', '5 заметок', '11 заметок', '21 заметка', '22 заметки', '1.5 заметки'])
    assert.equal(packed.size(1536), '1,5 КБ')
    assert.deepEqual(asked, ['/text/pl.json', '/text/pl.json', '/text/ru.json'])
    fails = 3
    await packed.setLanguage('pl')
    assert.deepEqual([packed.language(), packed.t('settings')], ['en', 'Settings'])
    asked = []
    for (const l of ['en', 'xx', 'toString']) {
      await packed.setLanguage(l)
      assert.equal(packed.language(), 'en')
    }
    assert.deepEqual(asked, [])
  } finally { globalThis.fetch = real }
})

test('Every language has the same texts, placeholders and shapes', () => {
  const params = s => (s.match(/\{\w+\}/g) ?? []).sort()
  const { en, ...others } = TEXTS
  for (const [lang, own] of Object.entries(others)) {
    assert.deepEqual(Object.keys(own).sort(), Object.keys(en).sort(), lang)
    for (const key of Object.keys(en)) {
      const at = lang + '.' + key
      const values = (dict, lang) => {
        const value = dict[key]
        if (typeof value === 'string') return [value]
        if (Array.isArray(value)) return value
        // French and Spanish have a form of their own from a million on. The page takes `other` there.
        const rules = new Intl.PluralRules(LANGUAGES[lang].locale)
        const forms = new Set(['other', ...Array.from({ length: 1000 }, (_, n) => rules.select(n))])
        assert.deepEqual(Object.keys(value).sort(), [...forms].sort(), at)
        for (const form of Object.values(value)) {
          assert(form.trim(), at)
          assert.deepEqual(params(form), params(value.other), at)
        }
        return [value.other]
      }
      const shape = v => Array.isArray(v) ? 'array' : typeof v
      assert.equal(shape(own[key]), shape(en[key]), at)
      const theirs = values(own, lang), english = values(en, 'en')
      assert.equal(theirs.length, english.length, at)
      theirs.forEach((v, i) => {
        assert(v.trim() && english[i].trim(), at)
        assert.deepEqual(params(v), params(english[i]), at)
      })
    }
  }
})

test('Every app window has its texts in every language', () => {
  const root = new URL('../../', import.meta.url)
  const params = s => (s.match(/\{\w+\}/g) ?? []).sort()
  const shape = texts => Object.fromEntries(Object.entries(texts).sort().map(([k, s]) => [k, params(s)]))
  const check = (texts, what) => {
    for (const lang of Object.keys(LANGUAGES)) {
      assert(texts[lang], `${what} has no ${lang}`)
      assert.deepEqual(shape(texts[lang]), shape(texts.en), `${what} ${lang}`)
    }
  }
  const source = readFileSync(new URL('sdk/portal/ui.js', root), 'utf8')
  check(new Function('return ' + /const COMMON = (\{[^]*?\n  \})\n/.exec(source)[1])(), 'ui.js')
  for (const id of JSON.parse(readFileSync(new URL('components/portal/extensions.json', root), 'utf8'))) {
    const app = readFileSync(new URL(`apps/${id}/portal/app.js`, root), 'utf8')
    check(new Function('return ' + /const TEXTS = (\{[^]*?\n\})\n/.exec(app)[1])(), id)
  }
})

test('Store translations only fill in known, unchanged English summaries', async () => {
  const { offers } = await import('../../components/portal/web/win-store.js')
  const { setLanguage } = await import('../../components/portal/web/i18n.js')
  const qr = { id: 'qr', name: 'QR', summary: TEXTS.en.shopSummary_qr, versions: [{ api: 4, size: 12, version: '1' }] }
  const summary = fields => offers({ format: 1, apps: [{ ...qr, ...fields }] }, 4)[0].summary
  try {
    for (const lang of Object.keys(TEXTS)) {
      await setLanguage(lang, TEXTS[lang])
      assert.equal(summary({}), TEXTS[lang].shopSummary_qr)
      assert.equal(summary({ summary: 'Updated text' }), 'Updated text')
      assert.equal(summary({ summaries: { [lang]: 'From the catalogue' } }), 'From the catalogue')
    }
  } finally { await setLanguage('en') }
})

test('Store names the author of an app and calls one without any official', async () => {
  const { offers } = await import('../../components/portal/web/win-store.js')
  const app = fields => ({ id: '2048', name: '2048', summary: '', versions: [{ api: 4, size: 12, version: '1' }], ...fields })
  const author = fields => offers({ format: 1, apps: [app(fields)] }, 4)[0]?.author
  assert.equal(author({}), '')
  assert.equal(author({ author: 'KikyTokamuro' }), 'KikyTokamuro')
  assert.equal(author({ author: 'ż'.repeat(15) + 'x' }), 'ż'.repeat(15) + 'x')
  for (const wrong of ['', 'ż'.repeat(16), null, 7, ['Ola'], undefined])
    assert.deepEqual(offers({ format: 1, apps: [app({ author: wrong })] }, 4), [])
})

test('USB dev Store pins a refresh to one commit and falls back on a failed lookup', async t => {
  const pack = fileURLToPath(new URL('./pack.py', import.meta.url))
  const js = execFileSync(process.env.PYTHON || 'python3', [pack, '--show', 'store-package.js'],
    { env: { ...process.env, S3_STORE_CHANNEL: 'dev' } })
  const store = await import('data:text/javascript;base64,' + js.toString('base64'))
  const repo = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/'
  const sha = '0123456789abcdef0123456789abcdef01234567'
  const a = { id: 'qr', version: '1.0.0', file: 'store/qr/1.0.0.app', size: 100, sha256: '01'.repeat(32) }
  const paths = []
  let tip = { ref: 'refs/heads/dev', object: { type: 'commit', sha } }
  t.mock.method(globalThis, 'fetch', async (url, opts) => {
    assert.equal(opts.credentials, 'omit')
    assert.equal(opts.redirect, 'error')
    assert.equal(opts.cache, 'no-store')
    paths.push(url)
    if (url.startsWith('https://api.github.com/')) return tip ? Response.json(tip) : new Response('', { status: 403 })
    return new Response(new Uint8Array(url.endsWith('.sig') ? 66 : 100))
  })
  const release = await import('../../components/portal/web/store-package.js')
  assert.equal(release.storeRoot(await release.revision()), repo + 'HEAD/')
  assert.equal(paths.length, 0)
  const first = await store.revision()
  assert.match(paths.shift(), /^https:\/\/api\.github\.com\/repos\/Arkazzae\/SumiOS\/git\/ref\/heads\/dev\?refresh=\d+$/)
  assert.equal(store.storeRoot(first), repo + sha + '/')
  const list = repo + sha + '/updates/dev/sumios-apps.list'
  await store.signedList(undefined, first)
  tip.object.sha = 'b'.repeat(40)
  await store.download(a, undefined, first)
  assert.deepEqual(paths, [list, list + '.sig', repo + sha + '/' + a.file])
  assert.equal(store.storeRoot(await store.revision()), repo + tip.object.sha + '/')
  tip.object.sha = '/' + sha.slice(1)
  assert.equal(store.storeRoot(await store.revision()), repo + 'dev/')
  tip = null
  assert.equal(store.storeRoot(await store.revision()), repo + 'dev/')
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

test('Store installs only the package of its list, in order, for one browser at a time', async () => {
  freshMinute()
  const path = '/api/store', token = await pairNew(), other = await pairNew()
  const state = async (key = token) => (await call('GET', path, { token: key })).json
  const post = (body, key = token) => call('POST', path, { token: key, body })
  const put = (id, n, offset, body, key = token) =>
    call('PUT', path + '/package?id=' + id + '&token=' + n + '&offset=' + offset, { token: key, body })
  const ids = async () => (await call('GET', '/api/apps', { token })).json.apps.map(a => a.id)
  assert.equal((await call('GET', path)).status, 401)
  assert.equal((await call('POST', path, { body: 'select snake' })).status, 401)
  for (const body of ['install snake 0', 'stop', 'stop 001', 'stop 4294967296', 'select ../snake', 'close 1', 'status'])
    assert.equal((await post(body)).status, 400, body)
  assert.deepEqual((({ state, why }) => [state, why])((await post('select unknown')).json), ['failed', 'unknown'])
  const s = (await post('select snake')).json, n = s.token, [a] = s.apps
  assert.deepEqual([s.usb, a.state, a.to_card], [true, 'new', true])
  const bytes = readFileSync(new URL('../../' + a.file, import.meta.url))
  assert.equal(bytes.length, a.size)
  assert.equal((await post('install snake ' + (n + 1))).status, 409)
  assert.equal((await put('snake', n, 0, bytes.subarray(0, 100))).status, 409)
  assert.equal((await post('install snake ' + n)).json.state, 'downloading')
  assert.equal((await post('install snake ' + n)).status, 503)
  assert.deepEqual([(await state()).state, (await state(other)).state], ['downloading', 'busy'])
  assert.equal((await put('snake', n, 1, bytes.subarray(0, 100))).status, 409)
  assert.equal((await put('snake', n + 1, 0, bytes.subarray(0, 100))).status, 409)
  assert.equal((await put('snake', n, 0, bytes.subarray(0, 100), other)).status, 409)
  assert.equal((await put('snake', n, 0, bytes.subarray(0, 2049))).status, 400)
  assert.equal((await put('snake', n, 0, bytes.subarray(0, 100))).status, 200)
  assert.equal((await put('snake', n, 0, bytes.subarray(0, 100))).status, 409)
  assert.equal((await post('stop ' + n, other)).status, 409)
  assert.equal((await post('stop ' + n)).json.why, 'stopped')
  assert.equal((await put('snake', n, 100, bytes.subarray(100, 200))).status, 409)
  await post('install snake ' + n)
  later(31)
  assert.equal((await state()).why, 'cut')
  for (const damaged of [true, false]) {
    await post('install snake ' + n)
    const data = Buffer.from(bytes)
    if (damaged) data[99] ^= 1
    let last
    for (let i = 0; i < bytes.length; i += 2048) last = await put('snake', n, i, data.subarray(i, i + 2048))
    assert.deepEqual(last.json, damaged ? { error: 'conflict' } : { next: bytes.length })
    assert.deepEqual((({ state, why }) => [state, why])(await state()), damaged ? ['failed', 'damaged'] : ['done', ''])
    assert.equal((await ids()).includes('snake'), !damaged)
  }
  const there = (await post('select snake')).json
  assert.equal(there.apps[0].state, 'installed')
  assert.equal((await post('remove snake ' + there.token)).json.state, 'done')
  assert(!(await ids()).includes('snake'))
})

test('Wi-Fi networks are listed without passwords, added, changed and forgotten', async () => {
  const token = await pairNew(), hex = s => Buffer.from(s).toString('hex')
  const list = async () => (await call('GET', '/api/networks', { token })).json
  const add = body => call('POST', '/api/networks', { token, body })
  const forget = q => call('DELETE', '/api/networks' + q, { token })
  assert.equal((await call('GET', '/api/networks')).status, 401)
  assert.equal((await call('POST', '/api/networks', { token, headers: { origin: 'http://evil.example' }, body: { name: 'a' } })).json.error, 'origin')
  assert.equal((await call('GET', '/api/settings', { token })).json.networks, true)
  assert.deepEqual(await list(), { max: 8, networks: [] })
  assert.deepEqual((await add({ name: 'Zażółć', password: 'long-enough' })).json, {})
  assert.deepEqual((await add({ name: 'Open' })).json, {})
  const both = [{ id: hex('Zażółć'), name: 'Zażółć', locked: true }, { id: hex('Open'), name: 'Open', locked: false }]
  assert.deepEqual((await list()).networks, both)
  assert.equal((await add({ name: 'Open', password: 'now-it-is-locked' })).status, 200)
  assert.deepEqual((await list()).networks, [both[0], { ...both[1], locked: true }], 'a known name keeps its place')
  for (const body of [{ name: '' }, { name: 'ż'.repeat(17) }, { name: 'a', password: 'seven77' }, { name: 'a', password: 'x'.repeat(64) }]) {
    const r = await add(body)
    assert.deepEqual([r.status, r.json.error], [400, 'network'])
  }
  for (const body of [{}, { name: 1 }, { name: 'a', password: 1 }, '{', { name: 'a', more: 'x'.repeat(512) }])
    assert.equal((await add(body)).json.error, 'bad_request')
  for (let i = 0; i < 6; i++) await add({ name: 'n' + i })
  const ninth = await add({ name: 'ninth' })
  assert.deepEqual([ninth.status, ninth.json.error], [409, 'full'])
  assert.equal((await add({ name: 'n5', password: 'long-enough' })).status, 200, 'a full list still takes a new password')
  assert.equal((await forget('')).json.error, 'bad_request')
  for (const id of ['zz', hex('nobody'), '']) assert.deepEqual([(await forget('?id=' + id)).status, (await forget('?id=' + id)).json.error], [404, 'missing'])
  assert.equal((await forget('?id=' + both[0].id)).status, 200)
  assert.equal((await list()).networks[0].name, 'Open')
})

describe('accounts of the services', () => {
  const pem = what => `-----BEGIN ${what}-----\nAAAA\n-----END ${what}-----\n`
  let token
  before(async () => { token = await pairNew() })
  const ask = async (id, action, rest = '') => {
    const r = await call('POST', '/api/service', { token, body: [id, action, rest].join('\n') })
    return r.status === 200 ? r.raw.toString() : r.json.code
  }
  const about = async id => (await call('GET', '/api/apps?accounts=1', { token })).json.apps.find(a => a.id === id)
  const profile = values => '[profile]\n' + Object.entries(values).map(([k, v]) => `${k}=${v}\n`).join('')

  test('a saved secret is never sent back and stays only with its server', async () => {
    const ftp = { name: 'Work', host: 'ftp.example.test', port: '', user: 'ola', password: 'secret', root: '/', implicit: '0', upload: '1' }
    const { password, ...open } = ftp, kept = { ...open, password: '', keep: '0' }
    assert.equal((await about('ftp')).profiles, 0)
    assert.equal(await ask('ftp', 'list', '0\n'), -2)
    assert.equal(await ask('ftp', 'save', profile(ftp)), '')
    const said = await ask('ftp', 'settings')
    assert.equal(said, profile({ stored: '1', ...open }))
    assert(!said.includes(password))
    assert.deepEqual(await about('ftp'), { id: 'ftp', name: (await about('ftp')).name, account: 'service', profiles: 1, label: 'Work' })
    assert.equal(await ask('ftp', 'save', profile({ ...kept, name: 'Home', upload: '0' })), '')
    assert.equal(await ask('ftp', 'save', profile({ ...kept, host: 'other.example.test' })), -8)
    assert.equal(await ask('ftp', 'save', profile({ ...kept, implicit: '1' })), -8)
    assert.equal(await ask('ftp', 'save', profile({ ...open, password: '' })), -4)
    assert.equal(await ask('ftp', 'save', profile({ ...ftp, port: '70000' })), -4)
    assert.equal(await ask('ftp', 'save', profile({ ...ftp, root: 'x'.repeat(4096) })), -6)
    assert.match(await ask('ftp', 'hosts'), /^Home\tFTPS\n$/)
    assert.equal(await ask('ftp', 'save', ''), '')
    assert.equal(await ask('ftp', 'settings'), '')
  })

  test('Docker\'s files stay with their profile when another one goes', async () => {
    const hosts = ['a', 'b', 'c'].map(name => profile({ name, host: name + '.example.test', port: '', control: '0' })).join('')
    const keys = async () => JSON.parse(await ask('docker', 'keys')).keys
    const none = { ca: false, crt: false, key: false }
    assert.equal(await ask('docker', 'save', hosts), '')
    assert.deepEqual(await keys(), Array(8).fill(none))
    assert.equal(await ask('docker', 'key', '2 ca\n' + pem('CERTIFICATE')), '')
    assert.equal(await ask('docker', 'key', '3 key\n' + pem('RSA PRIVATE KEY')), '')
    for (const rest of ['1 ca\n' + pem('PRIVATE KEY'), '1 key\n' + pem('CERTIFICATE'), '1 key\n' + pem('ENCRYPTED PRIVATE KEY'),
      '1 key\n' + pem('RSA PRIVATE KEY').replace('AAAA', 'Proc-Type: 4,ENCRYPTED\nAAAA'), '9 ca\n' + pem('CERTIFICATE'), '1 pem\n', '1 ca'])
      assert.equal(await ask('docker', 'key', rest), -4, rest)
    assert.equal(await ask('docker', 'key', '1 ca\n' + pem('CERTIFICATE').padEnd(3072, '\n')), -6)
    assert.equal(await ask('docker', 'key', '1 ca\n' + pem('CERTIFICATE').padEnd(3071, '\n')), '')
    assert.equal(await ask('docker', 'drop', '1'), '')
    assert.deepEqual((await keys()).slice(0, 3), [{ ...none, ca: true }, { ...none, key: true }, none])
    assert.match(await ask('docker', 'hosts'), /^b\t.*\nc\t.*\n$/)
    for (const rest of ['3', '0', 'x', '']) assert.equal(await ask('docker', 'drop', rest), -4)
    assert.equal(await ask('docker', 'key', '1 ca\n'), '', 'an empty file takes it away')
    assert.deepEqual((await keys())[0], none)
    assert.equal(await ask('mail', 'keys'), -2)
  })
})
