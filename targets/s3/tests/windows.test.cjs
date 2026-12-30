// The windows of Calendar, Flashcards, Reader, Radio, Music and Recorder in a browser, against the
// real HTTP and FAT code over the simulated cable (net_proxy.py). What each window does by itself is
// tested on the mock in tools/portal; this is about the files on the device's card. Everything stays
// on loopback and is mute. Needs Playwright:
//
//     make build/host/net_bridge
//     node targets/s3/tests/windows.test.cjs [folder for pictures]
//
// BROWSER=webkit runs it in WebKit.
const playwright = require('playwright')
const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')
const { join } = require('node:path')

const root = join(__dirname, '..', '..', '..')
const engine = process.env.BROWSER || 'chromium'

async function test(browser, language, pictures) {
  const { TEXTS } = await import('../../../components/portal/text/load.mjs')
  const { seed } = await import('../../../tools/portal/mock.mjs')
  const { mp3, id3 } = await import('../../../tools/portal/sample-sounds.mjs')
  const { mkdtempSync, readdirSync, readFileSync, rmSync } = require('node:fs')
  const t = (key, values = {}) => TEXTS[language][key].replace(/\{(\w+)\}/g, (all, k) => values[k] ?? all)
  const samples = mkdtempSync(join(require('node:os').tmpdir(), 'sumi-windows-'))
  const proxy = spawn(process.env.PYTHON || 'python3', ['-BS', join(__dirname, 'net_proxy.py'), join(root, 'build/host/net_bridge'), language],
    { stdio: ['ignore', 'pipe', 'inherit'] })
  try {
    const port = await new Promise((resolve, reject) => {
      proxy.stdout.once('data', data => resolve(String(data).trim()))
      proxy.once('exit', () => reject(Error('the bridge ended')))
    })
    const base = 'http://127.0.0.1:' + port
    const page = await browser.newPage({ viewport: { width: 1280, height: 800 } })
    page.setDefaultTimeout(20000)
    await page.addInitScript(() => {
      const { play } = HTMLMediaElement.prototype
      HTMLMediaElement.prototype.play = function () { this.muted = true; return play.call(this) }
    })
    const errors = [], failed = [], parts = []
    page.on('pageerror', e => errors.push(String(e)))
    // A window lets go of a sound, or of the rest of a file whose start was enough.
    page.on('requestfailed', r => { if (!/ABORTED|cancel/i.test(r.failure()?.errorText)) failed.push(r.url() + ' ' + r.failure()?.errorText) })
    page.on('response', r => { if (r.status() === 206) parts.push(r.headers()['content-range']) })
    const control = async (what, body = '') => (await fetch(base + '/test/' + what, { method: 'POST', body })).json()
    async function smooth(what) {
      const s = await control('stats')
      assert.deepEqual([s.unanswered, s.cut, failed, errors], [0, 0, [], []], what)
      assert(s.most <= 8, `${s.most} connections at once`)
    }
    let shots = 0
    const shot = async name => { if (pictures) await page.screenshot({ path: join(pictures, `windows-${engine}-${language}-${++shots}-${name}.png`) }) }
    // The card, past the window. A write is the device's: a minute later than anything before.
    const card = {
      async read(path) {
        const all = await page.evaluate(async path => {
          const r = await fetch('/api/file?path=' + encodeURIComponent(path))
          return r.ok ? [...new Uint8Array(await r.arrayBuffer())] : null
        }, path)
        return all && Buffer.from(all)
      },
      async write(path, data) {
        await control('later')
        const status = await page.evaluate(async ([path, data]) => (await fetch('/api/file?path=' + encodeURIComponent(path),
          { method: 'PUT', body: Uint8Array.from(atob(data), c => c.charCodeAt(0)) })).status, [path, Buffer.from(data).toString('base64')])
        assert.equal(status, 200, path)
      },
      folder: path => page.evaluate(async path => (await fetch('/api/folder?path=' + encodeURIComponent(path), { method: 'POST' })).status, path),
      names: path => page.evaluate(async path => (await (await fetch('/api/files?path=' + encodeURIComponent(path))).json()).entries?.map(e => e.name).sort(), path),
    }
    async function copy(path) {
      assert.equal(await card.folder(path), 200, path)
      for (const e of readdirSync(samples + path, { withFileTypes: true })) {
        if (e.isDirectory()) await copy(path + '/' + e.name)
        else await card.write(path + '/' + e.name, readFileSync(samples + path + '/' + e.name))
      }
    }
    const open = async id => {
      await page.locator('.dt:has(img[src="/icons/launcher.svg"])').click()
      await page.locator(`.app-tile:has(img[src="/icons/${id}.svg"])`).click()
      return page.locator('.win')
    }
    const close = () => page.locator('.wx').click()
    const button = (pane, key) => pane.getByRole('button', { name: t(key), exact: true })
    const file = (name, buffer) => ({ name, mimeType: 'application/octet-stream', buffer })

    await page.goto(base)
    await page.locator('.digit').first().fill(await control('code'))
    await page.locator('.dock').waitFor()

    // Calendar: no folder, the first event, one the device wrote meanwhile, and a swap it left unfinished.
    let pane = await open('calendar')
    await pane.getByText(t('calEmpty')).waitFor()
    await button(pane, 'calNew').click()
    await page.keyboard.type('Zażółć, 1')
    await page.keyboard.press('Enter')
    await pane.locator('.cal-event', { hasText: 'Zażółć, 1' }).first().waitFor()
    const ics = '/calendar/calendar.ics', first = String(await card.read(ics))
    assert.match(first, /^BEGIN:VCALENDAR\r\n[^]*SUMMARY:Zażółć\\, 1\r\n[^]*END:VCALENDAR\r\n$/)
    await pane.locator('.cal-event', { hasText: 'Zażółć' }).first().click()
    await pane.locator('.cal-form input').first().fill('Druga')
    await card.write(ics, first.replace('END:VCALENDAR', 'BEGIN:VEVENT\r\nUID:dev\r\nDTSTART:20270101T100000\r\nSUMMARY:Device\r\nEND:VEVENT\r\nEND:VCALENDAR'))
    await button(pane, 'save').click()
    await pane.locator('.cal-event', { hasText: 'Druga' }).first().waitFor()
    const both = String(await card.read(ics))
    assert(both.includes('SUMMARY:Device') && both.includes('SUMMARY:Druga') && !both.includes('Zażółć'))
    assert.equal(await page.evaluate(async () => (await fetch('/api/move?from=/calendar/calendar.ics&to=/calendar/calendar.new', { method: 'POST' })).status), 200)
    await page.keyboard.press('Alt+r')
    for (let i = 0; i < 40 && (await card.names('/calendar')).join() !== 'calendar.ics'; i++) await page.waitForTimeout(100)
    assert.deepEqual(await card.names('/calendar'), ['calendar.ics'])
    await shot('calendar')
    await close()
    await smooth('Calendar')

    // Flashcards: no folder, the longest name, another name, and a deck changed on the device.
    pane = await open('flashcards')
    await page.getByText(t('cardsNone')).waitFor()
    await button(pane, 'cardsNew').click()
    const title = page.locator('.note-title'), cell = side => page.locator('.card-row').first().locator('textarea').nth(side)
    const saved = () => page.locator('.note-status', { hasText: new RegExp(`^(${t('cardsSaved')}|${t('saved')})`) }).waitFor()
    await title.fill('ł'.repeat(300).slice(0, 200))
    await cell(0).fill('q')
    await cell(1).fill('ą')
    await page.keyboard.press('Control+s')
    await saved()
    assert.deepEqual(await card.names('/flashcards'), ['ł'.repeat(110) + '.tsv'])
    await title.fill('Chmury / 1')
    await page.keyboard.press('Control+s')
    await page.waitForFunction(() => document.querySelector('.note-title').value === 'Chmury - 1')
    assert.deepEqual(await card.names('/flashcards'), ['Chmury - 1.tsv'])
    assert.equal(String(await card.read('/flashcards/Chmury - 1.tsv')), 'q\tą\n')
    await cell(1).fill('mine')
    await card.write('/flashcards/Chmury - 1.tsv', 'device\tone\n')
    await page.keyboard.press('Control+s')
    const banner = page.locator('.note-banner')
    await banner.waitFor()
    assert.equal(String(await card.read('/flashcards/Chmury - 1.tsv')), 'device\tone\n')
    await banner.getByRole('button', { name: t('saveCopy') }).click()
    await banner.waitFor({ state: 'hidden' })
    assert.equal(String(await card.read(`/flashcards/Chmury - 1 (${t('copySuffix')}).tsv`)), 'q\tmine\n')
    await shot('flashcards')
    await close()
    await smooth('Flashcards')

    // Reader: what the app keeps in /books/.reader, a book that is added, and one that goes.
    seed(samples, language)
    await copy('/books')
    assert((await card.names('/books')).includes('.reader'))
    pane = await open('reader')
    await page.waitForFunction(() => document.querySelectorAll('.book canvas').length === 3)
    assert.deepEqual(await page.locator('.book-shelf h2').allInnerTexts(), [t('bookLately'), t('bookRest')])
    await page.locator('.book').first().click()
    await page.locator('.book-panel').getByText(t('bookRead', { p: 43 })).waitFor()
    const long = 'ż'.repeat(150)
    await pane.locator('input[type=file]').setInputFiles([file(long + '.txt', Buffer.from('Rozdział 1'))])
    await page.locator('.book-panel h3', { hasText: 'ż'.repeat(110) }).waitFor()
    assert.equal(String(await card.read(`/books/${'ż'.repeat(110)}.txt`)), 'Rozdział 1')
    await shot('reader')
    await button(pane, 'menuDelete').click()
    await button(pane, 'yesDelete').click()
    await page.locator('.book-panel').waitFor({ state: 'hidden' })
    assert(!(await card.names('/books')).includes('ż'.repeat(110) + '.txt'))
    await close()
    await smooth('Reader')

    // Radio: no folder, the first station, and a list changed on the device.
    pane = await open('radio')
    await page.getByText(t('radioFirst')).waitFor()
    await button(pane, 'radioAdd').click()
    const fields = page.locator('.radio-body aside input'), m3u = '/radio/stations.m3u'
    await fields.first().fill('First')
    await fields.nth(1).fill('http://first.example/')
    await page.keyboard.press('Control+s')
    await page.getByText(t('saved'), { exact: true }).waitFor()
    assert.match(String(await card.read(m3u)), /#EXTINF:-1,First\nhttp:\/\/first.example\/\n$/)
    await card.write(m3u, '#EXTM3U\r\n#OTHER\r\nhttp://other.example/\r\n')
    await fields.first().fill('Mine')
    await page.keyboard.press('Control+s')
    await banner.locator('button').last().click()
    await page.waitForFunction(() => document.querySelector('.radio-body ol strong')?.textContent.includes('other.example'))
    assert.equal(String(await card.read(m3u)), '#EXTM3U\r\n#OTHER\r\nhttp://other.example/\r\n')
    await shot('radio')
    await close()
    await smooth('Radio')

    // Music: an album with the longest names, a song that plays from the middle, and its deletion while it does.
    pane = await open('music')
    await pane.getByText(t('musicEmpty')).waitFor()
    await button(pane, 'musicNew').click()
    await page.keyboard.type('Kto - ' + 'ó'.repeat(80))
    await page.keyboard.press('Enter')
    await pane.getByText(t('musicNone')).waitFor()
    const [album] = await card.names('/music')
    assert(Buffer.byteLength(album) >= 130)
    const songs = pane.locator('.sounds li'), bar = pane.locator('.sound-bar'), song = mp3(100, 1, id3(4, 'Raz', 'Kto'))
    await pane.locator('input[type=file]').setInputFiles([file('ś'.repeat(120) + '.mp3', song), file('Dwa.mp3', mp3(5))])
    await songs.nth(1).waitFor({ timeout: 90000 })
    await pane.getByText('Raz').first().waitFor()
    const [longest] = (await card.names('/music/' + album)).filter(name => name !== 'Dwa.mp3')
    assert.match(longest, /^ś+\.mp3$/)
    assert(Buffer.byteLength(`/music/${album}/${longest}`) >= 254)
    assert((await card.read(`/music/${album}/${longest}`)).equals(song))
    // The slider moves within the track, which needs only a part of the file.
    const seek = async (at, shows) => {
      const place = bar.locator('input[type=range]')
      await page.waitForFunction(() => document.querySelector('.sound-bar input[type=range]')?.disabled === false)
      await place.evaluate((el, at) => {
        el.value = at
        for (const type of ['input', 'change']) el.dispatchEvent(new Event(type, { bubbles: true }))
      }, at)
      await bar.getByText(shows).waitFor()
      assert(parts.length, 'no part of the file was asked for')
      parts.length = 0
    }
    const raz = songs.filter({ hasText: 'Raz' })
    await raz.locator('button').first().click()
    await bar.getByText(/0:0[1-9] \/ 1:40/).waitFor()
    await seek(80, /1:2\d \/ 1:40/)
    await shot('music')
    await raz.locator('button').first().focus()
    await page.keyboard.press('Delete')
    await button(pane, 'yesDelete').click()
    await songs.nth(1).waitFor({ state: 'detached' })
    assert.deepEqual(await card.names('/music/' + album), ['Dwa.mp3'])
    await close()
    await smooth('Music')

    // Recorder: a recording that plays from the middle, and goes.
    assert.equal(await card.folder('/recordings'), 200)
    for (const name of ['S0011.wav', 'S0010.wav']) await card.write('/recordings/' + name, readFileSync(samples + '/recordings/' + name))
    pane = await open('recorder')
    const rows = pane.locator('.sounds li')
    await rows.nth(1).waitFor()
    await rows.first().locator('button').first().click()
    await bar.getByText(/0:0[1-9] \/ 0:21/).waitFor()
    await seek(17, /0:(1[7-9]|2\d) \/ 0:21/)
    await shot('recorder')
    await rows.first().locator('button').last().click()
    await button(pane, 'yesDelete').click()
    await rows.nth(1).waitFor({ state: 'detached' })
    assert.deepEqual(await card.names('/recordings'), ['S0010.wav'])
    // Without the card the window says so.
    await control('card')
    await page.keyboard.press('Alt+r')
    await pane.getByText(t('e_card')).waitFor()
    await control('card')
    await smooth('Recorder')
    console.log('ok', engine, language)
    await page.close()
  } catch (e) {
    for (const context of browser.contexts()) for (const page of context.pages()) if (pictures) await page.screenshot({ path: join(pictures, `windows-${language}-failed.png`) })
    throw e
  } finally {
    proxy.kill()
    rmSync(samples, { recursive: true, force: true })
  }
}

async function main() {
  const browser = await playwright[engine].launch({ executablePath: engine === 'chromium' ? process.env.CHROME_BIN : undefined })
  try {
    for (const language of ['en', 'pl', 'ru', 'es', 'fr', 'de']) await test(browser, language, process.argv[2])
  } finally {
    await browser.close()
  }
}

main().catch(e => {
  console.error(e)
  process.exitCode = 1
})
