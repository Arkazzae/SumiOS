// The simulator with a small app made here, and every official app. Run: node --test tools/sim
import assert from 'node:assert/strict'
import { spawn, spawnSync } from 'node:child_process'
import { existsSync, lstatSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, symlinkSync, writeFileSync } from 'node:fs'
import { request } from 'node:http'
import { tmpdir } from 'node:os'
import { dirname, join, resolve } from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url)), root = resolve(here, '../..')
const sleep = ms => new Promise(done => setTimeout(done, ms))
let nextPort = 4610

// Pixel 0 is 0x1000 * version, 0x100 in Polish, 0x10 * the repeats of r and the count of k, which
// the app saves. f writes a file, b a folder whose name leads outside the card, m changes the card
// that the test prepared, o posts two notifications, x writes past the app's memory when `crash` is set.
const probe = (version, crash = false) => `#include "sumios.h"
#include "text.h"

typedef struct {
    int count, repeats, typed;
} probe_t;

static void open(void *app, int64_t now)
{
    probe_t *p = app;
    (void)now;
    os_load("count", &p->count, sizeof p->count);
}

static void close(void *app)
{
    probe_t *p = app;
    os_save("count", &p->count, sizeof p->count);
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    probe_t *p = app;
    (void)now;
    if (k->kind == OS_PRESS && k->code == 'k')
        p->count++;
    if (k->kind == OS_PRESS && k->code == OS_KEY_TAB)
        os_typing(true);
    if (k->code == 0x439 && (k->held & OS_CYRILLIC))
        p->typed |= k->kind == OS_RELEASE ? 2 : 1;
    if (k->kind == OS_PRESS && k->code == '.' && (k->held & OS_CYRILLIC))
        p->typed |= 4;
    if (k->kind == OS_PRESS && k->code == 'q' && k->held == OS_CTRL)
        p->typed |= 8;
    if (k->kind == OS_PRESS && k->code == 0x401 && (k->held & OS_CYRILLIC))
        p->typed |= 16;
    if (k->kind == OS_REPEAT && k->code == 'r')
        p->repeats++;
    if (k->kind == OS_PRESS && k->code == 'f') {
        os_file_t *f = os_open("/kept.txt", OS_WRITE);
        os_write(f, "kept", 4);
        os_close(f);
    }
    if (k->code == 'n' && k->kind != OS_REPEAT) {
        static const uint8_t notes[] = {60, 64};
        os_notes(notes, k->kind == OS_PRESS ? 2 : 0, OS_SQUARE);
    }
    if (k->kind == OS_PRESS && k->code == 'o') {
        os_notify(&(os_notice_t){.title = "Say \\"hi\\""});
        os_notify(&(os_notice_t){.title = "Later", .line = "ż", .at = 4000000000});
    }
    if (k->kind == OS_PRESS && k->code == 'b')
        os_make_folder("/..");
    if (k->kind == OS_PRESS && k->code == 'm') {
        os_remove("/old.txt");
        os_remove("/box");
        os_make_folder("/link");
        os_file_t *f = os_open("/link/x.txt", OS_WRITE);
        os_close(f);
    }
    if (k->kind == OS_PRESS && k->code == 'x' && ${+crash})
        ((char *)app)[sizeof *p] = 1;
    return k->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    probe_t *p = app;
    bool polish = text_in(os_language(), TEXT_HELLO)[0] == 'C';
    gfx_clear(s, (uint16_t)(${version} * 0x1000 + polish * 0x100 + p->repeats * 0x10 + p->count + p->typed));
    return now;
}

const os_app_t app_probe = {SUMIOS_API, sizeof(probe_t), open, close, key, draw};
`

// Starts sim.mjs and follows what it sends to the page.
async function start(folder) {
  const port = nextPort
  const sim = spawn(process.execPath, [join(here, 'sim.mjs'), folder, String(port)], { cwd: root })
  const s = { sim, port, state: {}, pictures: [], log: '' }
  sim.stdout.on('data', d => { s.log += d })
  sim.stderr.on('data', d => { s.log += d })
  s.until = async (ok, what, ms = 20000) => {
    for (const end = Date.now() + ms; !ok(); await sleep(20))
      if (Date.now() > end) assert.fail(`no ${what} in ${ms} ms\n${s.log}`)
  }
  await s.until(() => /http:\/\/localhost:(\d+)/.test(s.log), 'address')
  s.port = +s.log.match(/http:\/\/localhost:(\d+)/)[1]
  nextPort = s.port + 1
  await new Promise(done => request({ host: '127.0.0.1', port: s.port, path: '/stream' }, r => {
    let have = Buffer.alloc(0)
    r.on('data', d => {
      have = Buffer.concat([have, d])
      while (have.length >= 5 && have.length >= 5 + have.readUInt32LE(1)) {
        const data = have.subarray(5, 5 + have.readUInt32LE(1))
        if (have[0] === 80) s.pictures.push(data.readUInt16LE(0))
        else Object.assign(s.state, JSON.parse(data))
        have = have.subarray(5 + data.length)
      }
    })
    done()
  }).end())
  s.ask = (method, path, body = '', headers = {}) => new Promise(done => {
    const q = request({ host: '127.0.0.1', port: s.port, method, path, headers: { origin: `http://127.0.0.1:${s.port}`, ...headers } },
      r => { r.resume(); done(r.statusCode) })
    q.end(body)
  })
  s.send = line => s.ask('POST', '/do', line)
  s.press = async code => { await s.send(`key ${code} 0 0`); await s.send(`key ${code} 0 2`) }
  s.pixel = () => s.pictures.at(-1)
  s.count = async ms => { const n = s.pictures.length; await sleep(ms); return s.pictures.length - n }
  s.running = () => +[...s.log.matchAll(/runs as process (\d+)\r?\n/g)].at(-1)?.[1]
  s.end = async () => {
    const pid = s.running()
    sim.kill('SIGINT')
    await new Promise(done => sim.exitCode === null ? sim.on('exit', done) : done())
    return pid
  }
  await s.until(() => s.running() && s.state.open && s.pictures.length, 'process and picture')
  return s
}

const gone = pid => { try { process.kill(pid, 0); return false } catch { return true } }

test('an app made here, from its first picture to the end', async t => {
  const temporary = mkdtempSync(join(tmpdir(), 'sim-')), folder = join(temporary, 'probe'), out = join(root, 'build/sim/probe')
  const card = join(out, 'card')
  mkdirSync(join(folder, 'text'), { recursive: true })
  writeFileSync(join(folder, 'text/en.json'), '{"language": "English", "hello": "Hello"}')
  writeFileSync(join(folder, 'text/pl.json'), '{"language": "Polski", "hello": "Cześć"}')
  writeFileSync(join(folder, 'text/ru.json'), '{"language": "Русский", "hello": "Привет"}')
  writeFileSync(join(folder, 'app.c'), probe(1))
  rmSync(out, { recursive: true, force: true })
  // What the owner of the folder put there, which the simulator must leave alone.
  const outside = join(temporary, 'outside')
  mkdirSync(join(card, 'box'), { recursive: true })
  mkdirSync(outside)
  writeFileSync(join(card, 'old.txt'), 'old')
  writeFileSync(join(card, 'changed.txt'), 'before')
  writeFileSync(join(card, 'a:b.txt'), 'colon')
  symlinkSync(outside, join(card, 'link'))
  const unchanged = () => {
    assert.equal(readFileSync(join(card, 'later.txt'), 'utf8'), 'later')
    assert.equal(readFileSync(join(card, 'box/later.txt'), 'utf8'), 'later')
    assert.equal(readFileSync(join(card, 'changed.txt'), 'utf8'), 'disk')
    assert.equal(readFileSync(join(card, 'a:b.txt'), 'utf8'), 'colon')
    assert.ok(lstatSync(join(card, 'link')).isSymbolicLink())
    assert.deepEqual(readdirSync(outside), [])
    assert.ok(!existsSync(join(card, 'old.txt')))
  }
  const s = await start(folder)
  const save = async (source, pixel) => {
    const pid = s.running()
    writeFileSync(join(folder, 'app.c'), source)
    // The picture arrives over HTTP and the PID on stdout, in either order.
    await s.until(() => s.running() !== pid && s.state.open && s.pixel() === pixel, 'new process and picture')
  }

  try {
    await t.test('takes requests only from its own page', async () => {
      assert.equal(s.state.build.text, '', 'warnings')
      assert.equal(await s.ask('GET', '/', '', { host: `example.com:${s.port}` }), 403)
      assert.equal(await s.ask('GET', '/stream', '', { host: 'localhost' }), 403)
      assert.equal(await s.ask('POST', '/do', 'step', { origin: 'http://example.com' }), 403)
      assert.equal(await s.ask('POST', '/do', 'step', { origin: '' }), 403)
      assert.equal(await s.ask('POST', '/do', 'shutdown'), 400)
      assert.equal(await s.send('turn 0 -369 -639'), 204)
      assert.equal(await s.send('turn 0 0'), 400)
      assert.equal(await s.send('turn 0 0 0'), 204)
      assert.equal(await s.ask('GET', '/'), 200)
    })

    await t.test('pictures arrive and a key changes them', async () => {
      assert.ok(await s.count(500) >= 15)
      await s.press(107)
      await s.until(() => s.pixel() === 0x1001, 'picture after k')
    })

    await t.test('the page hears which notes are down, and forgets them', async () => {
      await s.send('key 110 0 0')
      await s.until(() => s.state.notes?.join() === '2,60,64', 'notes')
      await s.send('key 110 0 2')
      await s.until(() => s.state.notes.join() === '2', 'the end of the notes')
      assert.deepEqual(s.state.notices, [])
      await s.press(111)
      await s.until(() => s.state.notices.length === 2, 'notifications')
      assert.deepEqual(s.state.notices[0], { title: 'Later', line: 'ż', at: 4000000000, waits: true })
      assert.equal(s.state.notices[1].title, 'Say "hi"')
      assert.equal(s.state.notices[1].waits, false)
    })

    await t.test('a pause stops time, and a step gives one picture', async () => {
      await s.send('speed 0')
      await sleep(100)
      assert.equal(await s.count(300), 0)
      await s.send('step')
      assert.equal(await s.count(300), 1)
      await s.send('speed 25')
      const slow = await s.count(1000)
      await s.send('speed 100')
      assert.ok(slow >= 10 && slow <= 17, `${slow} pictures a second at quarter speed`)
    })

    await t.test('a key held for 60 pictures, one second, repeats 8 times', async () => {
      await s.send('speed 0')
      await s.send('key 114 0 0')
      await Promise.all(Array.from({ length: 60 }, () => s.send('step')))
      await s.send('key 114 0 2')
      await s.send('speed 100')
      await s.until(() => s.pixel() === 0x1081, '8 repeats', 2000)
    })

    await t.test('the language comes from the page and restarts the app', async () => {
      assert.deepEqual(s.state.languages, ['en', 'pl', 'ru'])
      await s.send('language pl')
      await s.until(() => s.pixel() === 0x1101, 'Polish')
      assert.equal(await s.send('language de'), 400)
      await s.send('language en')
      await s.until(() => s.pixel() === 0x1001, 'English')
    })

    await t.test('the Russian layout follows the device, including shortcuts and releases', async () => {
      await s.send('language ru')
      await s.send('layout') // No text field yet.
      await s.press(9)
      await s.until(() => s.state.typing, 'text field')
      assert.equal(s.state.cyrillic, false)
      await s.send('layout')
      await s.until(() => s.state.cyrillic, 'Cyrillic')
      for (const key of ['54 0', '15 2', '0 1']) { // . on slash, Ctrl+Q, Ё
        await s.send('board ' + key + ' 0')
        await s.send('board ' + key + ' 2')
      }
      await s.send('board 15 0 0') // Й on Q, released after switching back.
      await s.send('layout')
      await s.send('board 15 0 2')
      await s.until(() => !s.state.cyrillic && s.pixel() === 0x1020, 'all five events')
      await s.send('language en')
      await s.until(() => s.pixel() === 0x1001, 'English')
    })

    await t.test('the card is kept in a folder, and names that lead outside are refused', async () => {
      await s.press(102)
      assert.equal(await s.ask('POST', '/file?path=%2Fdropped.txt', 'dropped'), 204)
      await s.until(() => existsSync(join(card, 'kept.txt')) && existsSync(join(card, 'dropped.txt')), 'files')
      assert.equal(readFileSync(join(card, 'dropped.txt'), 'utf8'), 'dropped')
      for (const path of ['/../x', '/a/..', '/.', 'x', '/a//b', '/a:b'])
        assert.equal(await s.ask('POST', `/file?path=${encodeURIComponent(path)}`, 'x'), 400, path)
      await s.press(98)
      await s.until(() => s.log.includes('/.. stays on the stage'), 'refusal')
      await s.until(() => !existsSync(join(out, 'saving')), 'save')
      assert.deepEqual(readdirSync(out).filter(f => !/^(a|b|app|card|values|text)$/.test(f)), [])
    })

    await t.test('a save changes only what the app changed', async () => {
      writeFileSync(join(card, 'later.txt'), 'later')
      writeFileSync(join(card, 'box/later.txt'), 'later')
      writeFileSync(join(card, 'changed.txt'), 'disk')
      await s.press(109)
      await s.until(() => !existsSync(join(card, 'old.txt')), 'a save')
      await s.until(() => s.log.includes('/link/x.txt is not saved'), 'refusal')
      unchanged()
    })

    await t.test('a saved value and the card survive a new build', async () => {
      await save(probe(2), 0x2001)
      assert.equal(readFileSync(join(card, 'kept.txt'), 'utf8'), 'kept')
      unchanged()
    })

    await t.test('a build error keeps the old version running', async () => {
      const pid = s.running()
      writeFileSync(join(folder, 'app.c'), probe(2) + 'int broken(void) { return }\n')
      await s.until(() => s.state.build?.ok === false, 'build error')
      assert.match(s.state.build.text, /app\.c:\d+:\d+: error/)
      assert.ok(await s.count(300) > 5)
      assert.equal(s.running(), pid)
      assert.ok(!gone(pid))
    })

    await t.test('a crash is reported with its line, and the next save repairs it', async () => {
      await save(probe(3, true), 0x3001)
      await s.press(120)
      await s.until(() => s.state.error, 'report')
      assert.match(s.state.error, /app\.c:\d+/)
      assert.equal(s.state.open, false)
      await save(probe(4), 0x4001)
      assert.equal(s.state.error, null)
    })
  } finally {
    const pid = await s.end()
    rmSync(temporary, { recursive: true })
    await t.test('no program is left after the end', () => assert.ok(gone(pid)))
  }
})

// Shows which reserved services say yes: 1 os_ir, 2 os_entropy.
const reserved = `#include "sumios.h"
static void open(void *app, int64_t now) { (void)app, (void)now; }
static void close(void *app) { (void)app; }
static bool key(void *app, const os_key_t *k, int64_t now) { (void)app, (void)now; return k->code != OS_KEY_ESC; }
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    uint8_t bytes[4];
    (void)app, (void)now;
    gfx_clear(s, (uint16_t)(0x10 + os_ir(1, 2, false) + 2 * os_entropy(bytes, 4)));
    return OS_NEVER;
}
const os_app_t app_any = {SUMIOS_API, 16, open, close, key, draw};
`

test('the id comes from app.json or the folder, and a wrong one is explained', async t => {
  const temporary = mkdtempSync(join(tmpdir(), 'sim-'))
  const app = (folder, json) => {
    const path = join(temporary, folder)
    mkdirSync(path, { recursive: true })
    writeFileSync(join(path, 'app.c'), reserved)
    if (json !== undefined) writeFileSync(join(path, 'app.json'), json)
    return path
  }
  const refused = (path, why) => {
    const sim = spawnSync(process.execPath, [join(here, 'sim.mjs'), path], { cwd: root, encoding: 'utf8', timeout: 20000 })
    assert.equal(sim.status, 2, sim.stderr)
    assert.match(sim.stderr, why)
    assert.doesNotMatch(sim.stderr, /at .*sim\.mjs/)
  }
  try {
    refused(join(temporary, 'none'), /There is no folder .*none/)
    refused(app('my_app'), /The name of the folder is "my_app"\. An id has 1 to 15 .*Rename it, or add an app\.json/)
    refused(app('a-name-that-is-too-long'), /The name of the folder is/)
    refused(app('big', '{"id": "Big"}'), /The "id" in app\.json is "Big"\..*Change it/)
    refused(app('number', '{"id": 3}'), /The "id" in app\.json is 3\./)
    refused(app('empty', '{}'), /app\.json has no "id"/)
    refused(app('broken', '{"id" "a"}'), /app\.json is not valid JSON: /)
    for (const [folder, json, id, pixel] of [['2-dice', undefined, '2-dice', 0x10],
      ['with_underscores', '{"id": "my-app"}', 'my-app', 0x10], ['any', '{"id": "remote"}', 'remote', 0x11]]) {
      await t.test(id, async () => {
        const s = await start(app(folder, json))
        assert.match(s.log, new RegExp(`^${id}: http`, 'm'))
        assert.ok(existsSync(join(root, 'build/sim', id, 'app')))
        assert.equal(s.pixel(), pixel)
        await s.end()
      })
    }
  } finally {
    rmSync(temporary, { recursive: true })
  }
})

// Shows what became of a request to a declared host and to another one, and whether the account is
// there: 0x100 with a user, 0x10 * the first answer and the second, both without their sign.
const network = `#include "sumios.h"
static void open(void *app, int64_t now) { (void)app, (void)now; }
static void close(void *app) { (void)app; }
static bool key(void *app, const os_key_t *k, int64_t now) { (void)app, (void)now; return k->code != OS_KEY_ESC; }
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    char user[8];
    os_http_t r = {.method = "GET", .url = "https://a.example/", .limit = 9, .flags = OS_HTTP_ACCOUNT};
    (void)app, (void)now;
    int first = os_http(&r);
    if (first == OS_PENDING)
        first = os_http_read(user, sizeof user, NULL);
    r.url = "https://b.example/";
    gfx_clear(s, (uint16_t)(0x100 * os_account("user", user, sizeof user) - 0x10 * first - os_http(&r)));
    return OS_NEVER;
}
const os_app_t app_net = {SUMIOS_API, 16, open, close, key, draw};
`

test('an app that declares hosts gets the refusals of a device', async () => {
  const temporary = mkdtempSync(join(tmpdir(), 'sim-')), out = join(root, 'build/sim/sim-network')
  const declare = change => writeFileSync(join(temporary, 'app.json'), JSON.stringify({ id: 'sim-network',
    network: { hosts: ['a.example'], account: 'user token', auth: { header: 'X-Key', value: '{token}' }, ...change } }))
  rmSync(out, { recursive: true, force: true })
  mkdirSync(out, { recursive: true })
  writeFileSync(join(temporary, 'app.c'), network)
  declare()
  const s = await start(temporary)
  try {
    assert.equal(s.pixel(), 0x24) // OS_UNCONFIGURED and OS_DENIED
    writeFileSync(join(out, 'account'), 'user=ann\ntoken=key\n')
    declare({ hosts: ['a.example', 'b.example'] })
    await s.until(() => s.pixel() === 0x131, 'offline, and a second request that passes')
    declare({ hosts: ['https://a.example'] })
    await s.until(() => s.state.build?.ok === false, 'refusal')
    assert.match(s.state.build.text, /"https:\/\/a\.example" is not a host such as/)
  } finally {
    await s.end()
    rmSync(temporary, { recursive: true })
  }
})

// A large app draws the last byte of its block, x writes one behind it.
const large = `#include "sumios.h"
static void open(void *app, int64_t now) { (void)app, (void)now; }
static void close(void *app) { (void)app; }
static bool key(void *app, const os_key_t *k, int64_t now)
{
    size_t size;
    char *block = os_memory(&size);
    (void)app, (void)now;
    if (k->kind == OS_PRESS)
        block[size - (k->code != 'x')] = 7;
    return k->code != OS_KEY_ESC;
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    size_t size;
    char *block = os_memory(&size);
    (void)app, (void)now;
    gfx_clear(s, (uint16_t)(0x100 + block[size - 1]));
    return OS_NEVER;
}
const os_app_t app_large = {SUMIOS_API, OS_LARGE(16, 160 * 1024), open, close, key, draw};
`

test('a large app gets a state and a block with a guard behind it', async () => {
  const folder = join(mkdtempSync(join(tmpdir(), 'sim-')), 'large')
  mkdirSync(folder)
  writeFileSync(join(folder, 'app.c'), large)
  const s = await start(folder)
  try {
    await s.until(() => s.pixel() === 0x100, 'a block of zeros')
    assert.equal(s.state.memory, 16)
    assert.equal(s.state.block, 160 * 1024)
    await s.press(97)
    await s.until(() => s.pixel() === 0x107, 'the last byte of the block')
    await s.press(120)
    await s.until(() => s.state.error, 'report')
    assert.match(s.state.error, /app\.c:10/)
  } finally {
    await s.end()
    rmSync(dirname(folder), { recursive: true })
  }
})

test('every official app opens in every language', async t => {
  const apps = join(root, 'apps')
  const languages = Object.keys(JSON.parse(readFileSync(join(root, 'components/portal/text/languages.json'), 'utf8'))).sort()
  for (const name of readdirSync(apps)) {
    if (!existsSync(join(apps, name, 'app.json'))) continue
    await t.test(name, async () => {
      const s = await start(join(apps, name))
      try {
        assert.ok(s.state.memory > 0 && s.state.memory <= 48 * 1024)
        assert.equal(s.state.settings.language, 'en')
        assert.deepEqual(s.state.languages, languages)
        for (const language of languages.filter(code => code !== 'en')) {
          await s.send('g0')
          await s.until(() => !s.state.open, 'app to close')
          const before = s.pictures.length
          assert.equal(await s.send('language ' + language), 204)
          await s.send('open')
          await s.until(() => s.state.error || (s.state.open && s.pictures.length > before), language + ' screen')
          assert.ifError(s.state.error)
          assert.equal(s.state.settings.language, language)
        }
      } finally {
        assert.ok(gone(await s.end()))
      }
    })
  }
})
