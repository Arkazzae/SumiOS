// The windows apps bring: the Portal's checks of every message from such a window, and how the
// mock serves the extension files as the device does. Run: node --test tools/portal/test_extensions.mjs
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { request } from 'node:http'
import { tmpdir } from 'node:os'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { after, before, describe, test } from 'node:test'
import { gunzipSync } from 'node:zlib'
import { ARG_MAX, BINARY_MAX, FILE_MAX, MESSAGE_MAX, check, extensionIdOk, grant, makeBridge, readDeclaration } from '../../components/portal/web/ext-bridge.js'
import { createPortal } from './mock.mjs'
import { EXTENSION_HEADERS, parseExtension } from './extension.mjs'

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../..')
const declared = { id: 'github', version: '1.0.0', name: 'GitHub', service: ['hosts', 'list', 'read', 'diff'],
  account: 'repo token? actions!', window: [896, 556] }
const frame = { posted: [], postMessage(m, target, transfer) { this.posted.push(transfer ? [m, target, transfer] : [m, target]) } }
const message = (data, more = {}) => ({ source: frame, origin: 'null', data, ...more })
const ask = (call, op, fields = {}) => message({ sumi: 1, call, op, ...fields })

describe('the checks of a message from an app window', () => {
  test('its own declared calls pass, with the arguments as they are', () => {
    assert.deepEqual(check(declared, frame, ask(1, 'service', { action: 'list', arg: '0' })),
      { call: 1, op: 'service', action: 'list', arg: '0' })
    assert.deepEqual(check(declared, frame, ask(2, 'ready')), { call: 2, op: 'ready' })
    assert.deepEqual(check(declared, frame, ask(3, 'account')), { call: 3, op: 'account' })
    assert.deepEqual(check(declared, frame, ask(4, 'unsaved', { value: true })), { call: 4, op: 'unsaved', value: true })
    for (const fields of [{}, { value: 1 }, { value: 'x' }, { value: true, text: 'x' }])
      assert.deepEqual(check(declared, frame, ask(5, 'unsaved', fields)), { refuse: 'denied', call: 5 })
  })

  test('a call outside the declaration is refused', () => {
    for (const action of ['send', 'star', 'logs', 'hostsx', 'LIST', ''])
      assert.deepEqual(check(declared, frame, ask(4, 'service', { action, arg: '' })), { refuse: 'denied', call: 4 }, action)
    assert.deepEqual(check({ ...declared, account: undefined }, frame, ask(5, 'account')), { refuse: 'denied', call: 5 })
  })

  test('the calls only the Portal makes are refused even when declared', () => {
    const own = ['settings', 'save', 'poll', 'cancel', 'get', 'put']
    const greedy = { ...declared, service: [...declared.service, ...own] }
    for (const action of own)
      assert.equal(check(greedy, frame, ask(6, 'service', { action, arg: '' })).refuse, 'denied', action)
  })

  test('Files, settings, pairing and other apps have no call at all', () => {
    for (const op of ['files', 'file', 'settings', 'pair', 'logout', 'apps', 'store', 'fetch', 'screen'])
      assert.deepEqual(check(declared, frame, ask(7, op, { path: '/' })), { refuse: 'denied', call: 7 }, op)
    // The app's id comes from the Portal. A message that names another one is refused.
    assert.deepEqual(check(declared, frame, ask(8, 'service', { action: 'list', arg: '', id: 'mail' })),
      { refuse: 'denied', call: 8 })
    assert.deepEqual(check(declared, frame, ask(9, 'service', { action: 'list', arg: 0 })), { refuse: 'denied', call: 9 })
  })

  test('a message from another window or origin is not even answered', () => {
    const other = { postMessage() {} }
    assert.deepEqual(check(declared, frame, message(ask(1, 'ready').data, { source: other })), { ignore: 'source' })
    assert.deepEqual(check(declared, frame, message(ask(1, 'ready').data, { source: null })), { ignore: 'source' })
    for (const origin of ['http://sumi.local', 'https://sumi.local', 'https://evil.example', '', undefined])
      assert.deepEqual(check(declared, frame, message(ask(1, 'ready').data, { origin })), { ignore: 'origin' }, String(origin))
    assert.deepEqual(check(declared, null, ask(1, 'ready')), { ignore: 'source' })
  })

  test('a message of another shape is not answered', () => {
    for (const data of [null, 'list', [1], { sumi: 2, call: 1, op: 'ready' }, { sumi: 1, call: 0, op: 'ready' },
      { sumi: 1, call: 1.5, op: 'ready' }, { sumi: 1, call: '1', op: 'ready' }, Object.create({ sumi: 1, call: 1, op: 'ready' })])
      assert.equal(check(declared, frame, message(data)).ignore, 'shape', JSON.stringify(data))
  })

  test('an oversized message is refused before anything else', () => {
    const big = 'x'.repeat(ARG_MAX + 1)
    assert.deepEqual(check(declared, frame, ask(10, 'service', { action: 'list', arg: big })), { refuse: 'too-large', call: 10 })
    assert.deepEqual(check(declared, frame, ask(11, 'files', { path: 'x'.repeat(MESSAGE_MAX) })), { refuse: 'too-large', call: 11 })
    // Bytes count, not characters: 3000 ł are 6000 bytes, 5000 are 10000.
    assert.equal(check(declared, frame, ask(12, 'service', { action: 'list', arg: 'ł'.repeat(3000) })).op, 'service')
    assert.equal(check(declared, frame, ask(13, 'service', { action: 'list', arg: 'ł'.repeat(5000) })).refuse, 'too-large')
  })

  test('only a portal.json of the app asked for is believed', () => {
    assert.equal(readDeclaration('github', declared), declared)
    assert.equal(readDeclaration('news', declared), null)
    assert.equal(readDeclaration('github', { ...declared, service: ['list', 'save'] }), null)
    assert.equal(readDeclaration('github', { ...declared, window: [1] }), null)
    assert.equal(readDeclaration('github', null), null)
  })

  test('a portal.json made by hand is checked as the build checks it', () => {
    const cases = {
      'call pattern': { service: ['List'] }, 'call twice': { service: ['list', 'list'] },
      'binary not a call': { binary: ['cover'] }, 'binary twice': { binary: ['list', 'list'] }, 'binary text': { binary: 'list' },
      'account newline': { account: 'repo\ntoken' }, 'account keep': { account: 'repo keep' },
      'account suffixes': { account: 'token?!' }, 'account nine': { account: 'a b c d e f g h i' },
      'window small': { window: [100, 100] }, 'window big': { window: [896, 5000] },
      'name not text': { name: 7 }, 'names not text': { names: { pl: 7 } }, 'names key': { names: { polski: 'G' } },
      'help long': { help: { en: 'x'.repeat(241) } }, 'example field': { examples: { host: 'x' } },
      'version': { version: '' }, 'help with no account': { account: undefined, help: { en: 'x' } },
    }
    for (const [name, change] of Object.entries(cases))
      assert.equal(readDeclaration('github', { ...declared, ...change }), null, name)
    assert.ok(readDeclaration('github', { ...declared, names: { pl: 'GitHub' }, help: { en: 'Token.' }, examples: { repo: 'a/b' } }))
  })

  const ftp = { id: 'ftp', version: '1.0.0', name: 'FTP', service: ['hosts', 'list'], folder: '/ftp', window: [896, 556] }
  const one = { profile: 0, folder: 'Praca/2026', name: 'plan.txt', size: 28 }

  test('a question about files passes only for a window that was granted a folder', () => {
    assert.deepEqual(check(ftp, frame, ask(1, 'receive', one)), { call: 1, op: 'receive', ...one })
    assert.deepEqual(check(ftp, frame, ask(2, 'send', { profile: 7, folder: '' })), { call: 2, op: 'send', profile: 7, folder: '' })
    for (const app of [declared, grant(ftp, {}), grant(ftp, undefined)]) {
      assert.equal(check(app, frame, ask(3, 'receive', one)).refuse, 'denied')
      assert.equal(check(app, frame, ask(4, 'send', { profile: 0, folder: '' })).refuse, 'denied')
    }
  })

  test('the device grants the folder, and the declaration only asks for it', () => {
    assert.equal(grant(ftp, { ftp: '/ftp' }).folder, '/ftp')
    for (const folders of [undefined, null, {}, { ftp: '/' }, { github: '/ftp' }, Object.create({ ftp: '/ftp' }), 'ftp'])
      assert.equal(grant(ftp, folders).folder, undefined, JSON.stringify(folders))
    assert.equal(grant(declared, { github: '/ftp' }).folder, undefined)
    assert.equal(readDeclaration('ftp', ftp), ftp)
    for (const folder of ['/', '/notes', '/ftp/', '/ftp/../notes', null, 7])
      assert.equal(readDeclaration('ftp', { ...ftp, folder }), null, String(folder))
    assert.equal(readDeclaration('github', { ...declared, folder: '/ftp' }), null)
  })

  test('a question about files names no card path, no other server and no file that shows as another', () => {
    const refused = fields => assert.equal(check(ftp, frame, ask(5, 'receive', { ...one, ...fields })).refuse, 'denied', JSON.stringify(fields))
    // No field for a path on the card or a server, for either question.
    for (const extra of [{ path: '/notes/a.txt' }, { to: '/notes' }, { host: 'evil.example' }, { arg: 'x' }]) refused(extra)
    for (const extra of [{ name: 'a.txt' }, { files: ['a.txt'] }, { size: 1 }])
      assert.equal(check(ftp, frame, ask(6, 'send', { profile: 0, folder: '', ...extra })).refuse, 'denied')
    // A newline would end the argument early and start another one.
    for (const name of ['', '.', '..', '.hidden', 'a/b', '../a', 'a\\b', 'a\nb', 'a\tb', 'a\0', 'a:b', 'end.', 'end ', 'a'.repeat(129),
      'ł'.repeat(65), 'gpj.\u202Eexe', 'a\u200Bb', 'a\uFEFF', 'a\u2028b', 'a\uD800', 7, null, undefined]) refused({ name })
    for (const folder of ['/', '/etc', 'a/', 'a//b', '..', 'a/../b', 'a\nb', '1\n', 7, undefined]) refused({ folder })
    for (const profile of [-1, 8, 0.5, '0', NaN, undefined]) refused({ profile })
    for (const size of [-1, FILE_MAX + 1, 1.5, '28', undefined]) refused({ size })
    const deep = Array(4).fill('d'.repeat(95)).join('/')
    assert.equal(check(ftp, frame, ask(7, 'receive', { ...one, folder: deep, name: 'abcdef' })).op, 'receive')
    assert.equal(check(ftp, frame, ask(7, 'receive', { ...one, folder: deep, name: 'abcdefg' })).refuse, 'too-large')
    assert.ok(check(ftp, frame, ask(8, 'receive', { ...one, name: 'Zażółć gęślą.txt', size: 0 })).op)
  })

  test('a window never takes the id of a Portal window or a service word', () => {
    for (const id of ['poll', 'cancel', 'files', 'settings', 'Git', 'a'.repeat(16), '', 7]) assert.equal(extensionIdOk(id), false, String(id))
    for (const id of ['docker', 'ftp', 'github', 'mail', 'nami', 'news', 'ssh', 'my-app', 'x1']) assert.equal(extensionIdOk(id), true, id)
    assert.equal(readDeclaration('poll', { ...declared, id: 'poll' }), null)
  })
})

describe('the bridge of one window', () => {
  function bridge(send, app = declared, transfer = async () => assert.fail('no question was expected')) {
    const sent = [], opened = [], unsaved = []
    frame.posted = []
    const b = makeBridge({ id: 'github', declared: app, frame: () => frame, hello: () => ({ language: 'pl' }),
      send: (action, arg, binary) => { sent.push([action, arg]); return send(action, arg, binary) }, account: () => opened.push(1),
      unsaved: on => unsaved.push(on), transfer })
    return { b, sent, opened, unsaved }
  }

  test('a call goes to the app\'s own service and its answer back to the frame only', async () => {
    const { b, sent } = bridge(async () => 'row\n')
    await b.handle(ask(1, 'ready'))
    await b.handle(ask(2, 'service', { action: 'read', arg: '0\tp\t43' }))
    assert.deepEqual(sent, [['read', '0\tp\t43']])
    assert.deepEqual(frame.posted, [
      [{ sumi: 1, reply: 1, value: { id: 'github', version: '1.0.0', language: 'pl' } }, '*'],
      [{ sumi: 1, reply: 2, value: 'row\n' }, '*']])
  })

  test('refused calls never reach the device', async () => {
    const { b, sent } = bridge(async () => '')
    await b.handle(ask(1, 'service', { action: 'save', arg: '[profile]\n' }))
    await b.handle(ask(2, 'files', {}))
    await b.handle(message(ask(3, 'service', { action: 'list', arg: '' }).data, { origin: 'http://127.0.0.1' }))
    assert.deepEqual(sent, [])
    assert.deepEqual(frame.posted.map(([m]) => m), [{ sumi: 1, reply: 1, error: 'denied' }, { sumi: 1, reply: 2, error: 'denied' }])
  })

  test('one call at a time, and errors carry the device\'s code', async () => {
    let finish
    const { b } = bridge(() => new Promise((_, fail) => { finish = fail }))
    const first = b.handle(ask(1, 'service', { action: 'list', arg: '0' }))
    await b.handle(ask(2, 'service', { action: 'list', arg: '0' }))
    finish(Object.assign(new Error('service'), { body: { code: -3 } }))
    await first
    assert.deepEqual(frame.posted.map(([m]) => m), [{ sumi: 1, reply: 2, error: 'busy' }, { sumi: 1, reply: 1, error: 'failed', code: -3 }])
  })

  test('only a call declared binary answers in bytes, and only up to the cap', async () => {
    const app = { ...declared, binary: ['read'] }
    let size = BINARY_MAX
    const asked = []
    const { b } = bridge(async (action, arg, binary) => {
      asked.push([action, binary])
      // The bytes of an answer can lie inside a larger buffer. The rest of it stays here.
      return binary ? new Uint8Array(new ArrayBuffer(size + 8), 4, size).fill(7) : 'text'
    }, app)
    await b.handle(ask(1, 'service', { action: 'read', arg: '' }))
    size++
    await b.handle(ask(2, 'service', { action: 'read', arg: '' }))
    await b.handle(ask(3, 'service', { action: 'list', arg: '' }))
    await b.handle(ask(4, 'service', { action: 'list', arg: '', binary: true }))
    assert.deepEqual(asked, [['read', true], ['read', true], ['list', false]])
    const [[first, target, transfer], ...rest] = frame.posted
    assert.equal(target, '*')
    assert(first.value instanceof Uint8Array && first.value.every(v => v === 7))
    assert.equal(first.value.buffer.byteLength, BINARY_MAX)
    assert.deepEqual(transfer, [first.value.buffer])
    assert.deepEqual(rest.map(([m]) => m), [{ sumi: 1, reply: 2, error: 'too-large' }, { sumi: 1, reply: 3, value: 'text' },
      { sumi: 1, reply: 4, error: 'denied' }])
  })

  test('while a question about files is open nothing else runs, and the window hears only how it ended', async () => {
    let finish
    const app = { ...declared, folder: '/ftp' }, question = { profile: 0, folder: '' }
    const { b, sent, opened } = bridge(async () => '', app, () => new Promise((done, fail) => { finish = [done, fail] }))
    const first = b.handle(ask(1, 'send', question))
    await b.handle(ask(2, 'send', question))
    await b.handle(ask(3, 'service', { action: 'list', arg: '0' }))
    await b.handle(ask(4, 'account'))
    assert.deepEqual([sent, opened], [[], []])
    finish[0]('done')
    await first
    const second = b.handle(ask(5, 'send', question))
    finish[1](Object.assign(new Error('blocked'), { word: 'blocked' }))
    await second
    const third = b.handle(ask(6, 'send', question))
    finish[1](Object.assign(new Error('secret.txt'), { body: { code: -8, file: 'secret.txt' } }))
    await third
    await b.handle(ask(7, 'account'))
    assert.equal(opened.length, 1)
    assert.deepEqual(frame.posted.map(([m]) => m), [{ sumi: 1, reply: 2, error: 'busy' }, { sumi: 1, reply: 3, error: 'busy' },
      { sumi: 1, reply: 4, error: 'busy' }, { sumi: 1, reply: 1, value: 'done' }, { sumi: 1, reply: 5, error: 'blocked' },
      { sumi: 1, reply: 6, error: 'failed', code: -8 }, { sumi: 1, reply: 7, value: true }])
  })

  test('unsaved text is noted even while a call runs, and nothing of it goes to the device', async () => {
    let finish
    const { b, sent, unsaved } = bridge(() => new Promise(done => { finish = done }))
    const first = b.handle(ask(1, 'service', { action: 'list', arg: '0' }))
    await b.handle(ask(2, 'unsaved', { value: true }))
    finish('')
    await first
    assert.deepEqual(unsaved, [true])
    assert.equal(sent.length, 1)
    b.dispose()
    await b.handle(ask(3, 'unsaved', { value: false }))
    assert.deepEqual(unsaved, [true])
  })

  test('the account form is the Portal\'s, and a closed window answers nothing', async () => {
    const { b, opened, sent } = bridge(async () => 'x')
    await b.handle(ask(1, 'account'))
    assert.equal(opened.length, 1)
    b.dispose()
    await b.handle(ask(2, 'service', { action: 'list', arg: '0' }))
    assert.deepEqual(sent, [])
    assert.equal(frame.posted.length, 1)
  })
})

describe('extension files in the mock', () => {
  const card = join(mkdtempSync(join(tmpdir(), 'portal-ext-')), 'card')
  const portal = createPortal({ card })
  const carried = JSON.parse(readFileSync(join(root, 'components/portal/extensions.json')))
  let port, token
  const call = (method, path, cookie) => new Promise((done, fail) => {
    const headers = { host: `127.0.0.1:${port}` }
    if (method === 'POST') headers.origin = `http://${headers.host}`
    if (cookie) headers.cookie = `sumi=${cookie}`
    const q = request({ host: '127.0.0.1', port, method, path, headers }, res => {
      const parts = []
      res.on('data', d => parts.push(d))
      res.on('end', () => done({ status: res.statusCode, headers: res.headers, raw: Buffer.concat(parts) }))
    })
    q.on('error', fail)
    q.end(method === 'POST' ? JSON.stringify({ code: portal.code }) : undefined)
  })
  before(() => new Promise(done => portal.server.listen(0, '127.0.0.1', async () => {
    port = portal.server.address().port
    token = JSON.parse((await call('POST', '/api/pair')).raw).token
    done()
  })))
  after(async () => {
    await portal.close()
    rmSync(dirname(card), { recursive: true, force: true })
  })

  test('the list needs a session and names the carried windows first', async () => {
    assert.equal((await call('GET', '/api/extensions')).status, 401)
    const r = await call('GET', '/api/extensions', token)
    assert.deepEqual(JSON.parse(r.raw), { extensions: carried, folders: { ftp: '/ftp' } })
  })

  test('each file goes gzipped, sandboxed and framed only by the Portal', async () => {
    const r = await call('GET', '/x/github/index.html')
    assert.equal(r.status, 200)
    for (const [k, v] of Object.entries(EXTENSION_HEADERS)) assert.equal(r.headers[k.toLowerCase()], v, k)
    assert.match(r.headers['content-security-policy'], /^sandbox allow-scripts;/)
    assert.doesNotMatch(r.headers['content-security-policy'], /allow-same-origin|connect-src 'self'/)
    assert.equal(r.headers['content-encoding'], 'gzip')
    assert.equal(r.headers['content-type'], 'text/html; charset=utf-8')
    assert.match(gunzipSync(r.raw).toString(), /<script src="sumi.js">/)
    const declared = JSON.parse(gunzipSync((await call('GET', '/x/github/portal.json')).raw))
    assert.deepEqual(declared.service, ['hosts', 'list', 'read', 'diff'])
    for (const path of ['/x/github/', '/x/github/../index.html', '/x/github/missing.js', '/x/notes/index.html',
      '/x/GitHub/index.html', '/x/github/index.html/x'])
      assert.equal((await call('GET', path)).status, 404, path)
  })

  // A card file with the GitHub window's contents, made for another id.
  const card_file = (data, id) => {
    const copy = Buffer.from(data)
    copy.fill(0, 12, 28)
    copy.write(id, 12, 'latin1')
    return copy
  }

  test('a window on the card is served only for an installed app, under an id of its own', async () => {
    const data = execFileSync('python3', ['-B', join(root, 'tools/apps/portal.py'), join(root, 'apps/github'), '-'])
    assert.equal(parseExtension(data).id, 'github')
    mkdirSync(join(card, 'apps'), { recursive: true })
    writeFileSync(join(card, 'apps', 'github.portal'), data)
    writeFileSync(join(card, 'apps', 'other.portal'), data)
    writeFileSync(join(card, 'apps', 'broken.portal'), data.subarray(0, 100))
    // The mock has calculator and notes installed. Notes is one of the Portal's own windows.
    for (const id of ['calculator', 'demo', 'notes', 'ftp', 'news'])
      writeFileSync(join(card, 'apps', id + '.portal'), card_file(data, id))
    assert.deepEqual(JSON.parse((await call('GET', '/api/extensions', token)).raw), { extensions: [...carried, 'calculator'], folders: { ftp: '/ftp' } })
    assert.equal((await call('GET', '/x/calculator/app.js')).status, 200)
    for (const id of ['demo', 'notes', 'other', 'broken'])
      assert.equal((await call('GET', `/x/${id}/app.js`)).status, 404, id)
    // A carried window stays the firmware's own.
    assert.match(gunzipSync((await call('GET', '/x/news/app.js')).raw).toString(), /The News window/)
    assert.match(gunzipSync((await call('GET', '/x/ftp/app.js')).raw).toString(), /The FTP window/)
  })

  test('a path outside one file of one window is not found, and reads nothing else', async () => {
    writeFileSync(join(card, 'secret.js'), 'secret')
    for (const path of ['/x/../index.html', '/x/../secret.js', '/x/%2e%2e/secret.js', '/x/calculator/%2e%2e%2fsecret.js',
      '/x/calculator%2Fapp.js', '/x/calculator/..%2F..%2Fsecret.js', '/x/calculator/app.js%00', '/x/calculator/%00',
      '/x/' + 'a'.repeat(16) + '/app.js', '/x/calculator/' + 'a'.repeat(19) + '.js', '/x/calculator/missing.js',
      '/x/calculator/portal.json/x', '/x/calculator/', '/x/', '/x/./calculator/app.js'])
      assert.equal((await call('GET', path)).status, 404, path)
  })
})
