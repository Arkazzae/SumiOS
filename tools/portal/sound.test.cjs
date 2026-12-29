// Optional, as browser.test.cjs. The windows with stations and sounds, against the mock.
const { chromium } = require('playwright')
const assert = require('node:assert/strict')
const { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } = require('node:fs')
const { tmpdir } = require('node:os')
const { join } = require('node:path')

const PORT = Number(process.env.PORT) || 8094
const LONG = 'Bardzo długa nazwa, która nie mieści się w żadnym wierszu '.repeat(4).trim()

async function radio({ page, card, t, button, saved }) {
  const file = join(card, 'radio/stations.m3u'), rows = page.locator('.radio-body ol li')
  const names = () => page.locator('.radio-body ol strong').allInnerTexts()
  const fields = page.locator('.radio-body aside input')
  const before = readFileSync(file, 'latin1'), order = await rows.first().waitFor().then(names)
  // Up and down by the keys, then a drag that Esc takes back and one that stays.
  await rows.nth(2).locator('button').click()
  await page.keyboard.press('Alt+ArrowUp')
  assert.deepEqual((await names()).slice(0, 3), [order[0], order[2], order[1]])
  await page.keyboard.press('Alt+ArrowDown')
  assert.deepEqual(await names(), order)
  const drag = async (from, to) => {
    const a = await rows.nth(from).locator('> span').boundingBox(), b = await rows.nth(to).boundingBox()
    await page.mouse.move(a.x + 8, a.y + 20)
    await page.mouse.down()
    await page.mouse.move(b.x + 200, b.y + b.height / 2, { steps: 6 })
  }
  await drag(0, 3)
  assert.equal((await names())[3], order[0])
  await page.keyboard.press('Escape')
  await page.mouse.up()
  assert.deepEqual(await names(), order)
  await drag(0, 3)
  await page.mouse.up()
  assert.equal((await names())[3], order[0])
  await button('undo').click()
  assert.deepEqual(await names(), order)
  assert.equal(readFileSync(file, 'latin1'), before)
  // A station without a good address is not saved.
  await button('radioAdd').click()
  await page.keyboard.type('Zażółć')
  await fields.nth(1).fill('example.com')
  await button('save').click()
  assert.equal(await page.locator('.radio-body aside .error').innerText(), t('radioBad'))
  assert.equal(readFileSync(file, 'latin1'), before)
  await fields.nth(1).fill('http://example.com/a.mp3')
  await page.keyboard.press('Control+s')
  await saved()
  const added = before + '#EXTINF:-1,' + Buffer.from('Zażółć').toString('latin1') + '\nhttp://example.com/a.mp3\n'
  assert.equal(readFileSync(file, 'latin1'), added)
  // Someone else's change is not lost.
  writeFileSync(file, '#EXTM3U\r\n#OTHER\r\nhttp://other.example/\r\n')
  await fields.first().fill('Mine')
  await page.keyboard.press('Control+s')
  await page.locator('.note-banner button').last().click()
  await page.waitForFunction(() => document.querySelectorAll('.radio-body ol li').length === 1)
  await fields.first().fill('Other')
  await page.keyboard.press('Control+s')
  await saved()
  assert.equal(readFileSync(file, 'latin1'), '#EXTM3U\r\n#OTHER\r\n#EXTINF:-1,Other\r\nhttp://other.example/\r\n')
  // Many stations, long names.
  writeFileSync(file, Array.from({ length: 300 }, (_, i) => `#EXTINF:-1,${i} ${LONG}\nhttp://example.com/${i}\n`).join(''))
  await page.keyboard.press('Alt+r')
  await rows.nth(299).waitFor({ state: 'attached' })
  assert.equal(await page.locator('.radio-body li:not([data-note=""])').count(), 1)
  // No file and no folder yet.
  rmSync(join(card, 'radio'), { recursive: true })
  await page.keyboard.press('Alt+r')
  await page.getByText(t('radioFirst')).waitFor()
  await button('radioAdd').click()
  await page.keyboard.type('First')
  await fields.nth(1).fill('http://first.example/')
  await page.keyboard.press('Control+s')
  await saved()
  assert(existsSync(file))
}

async function music({ page, card, t, button, pane, portal }) {
  const { mp3, id3 } = await import('./sample-sounds.mjs')
  const songs = pane.locator('.sounds li'), albums = pane.locator('.music-body > ul li'), bar = pane.locator('.sound-bar')
  const file = (name, buffer) => ({ name, mimeType: 'audio/mpeg', buffer }), send = files => pane.locator('input[type=file]').setInputFiles(files)
  const album = async name => { await albums.filter({ hasText: name }).locator('button').click(); await pane.locator('h2', { hasText: name }).waitFor() }
  await album('Low Tide')
  await songs.nth(4).getByText('1:48').waitFor()
  assert.equal(await songs.count(), 5)
  await pane.getByText('9:13').waitFor()
  // It plays, goes on to the next and survives a look at another album.
  await songs.nth(1).locator('button').first().click()
  await bar.getByText(/0:0[1-9] \/ 2:01/).waitFor()
  await bar.getByRole('button', { name: t('soundNext') }).click()
  await bar.getByText('Salt on the Window').waitFor()
  assert.equal(await songs.nth(2).locator('button').first().getAttribute('aria-current'), 'true')
  await album('Mierzeja')
  assert(await bar.isVisible())
  await album('Low Tide')
  await bar.getByRole('button', { name: t('soundPause') }).click()
  await bar.getByRole('button', { name: t('soundPlay') }).waitFor()
  // Deleting the file that plays asks first, then lets it go.
  await songs.nth(2).locator('button').first().focus()
  await page.keyboard.press('Delete')
  await button('no').click()
  assert(existsSync(join(card, 'music/Nora Vale - Low Tide/03 Salt on the Window.mp3')))
  await page.keyboard.press('Delete')
  await button('yesDelete').click()
  await songs.nth(4).waitFor({ state: 'detached' })
  assert(!existsSync(join(card, 'music/Nora Vale - Low Tide/03 Salt on the Window.mp3')))
  assert(!await bar.isVisible())
  // A new album, a file that is not music, a song, and the same name again.
  await button('musicNew').click()
  await page.keyboard.type('Kto - Coś: nowego')
  await page.keyboard.press('Enter')
  await pane.getByText(t('musicNone')).waitFor()
  const added = join(card, 'music/Kto - Coś- nowego/Jeden.mp3')
  await send([file('photo.jpg', Buffer.from('x')), file('Jeden.mp3', mp3(20, 1, id3(4, 'Raz', 'Kto')))])
  await pane.getByText('Raz').waitFor()
  assert.equal(await pane.locator('.msg').innerText(), t('musicOnly'))
  const before = readFileSync(added)
  await send([file('jeden.MP3', mp3(30))])
  await button('no').click()
  await page.waitForTimeout(200)
  assert(readFileSync(added).equals(before))
  await send([file('jeden.MP3', mp3(30))])
  await button('yesReplace').click()
  await songs.getByText('0:30').waitFor()
  assert(readFileSync(added).equals(mp3(30)))
  // More than the app lists, and only the rows in view are read, never a whole file.
  for (let i = 0; i < 60; i++) writeFileSync(join(card, 'music/Kto - Coś- nowego', `${String(i).padStart(2, '0')} ${LONG.slice(0, 60)}.mp3`), mp3(40, i + 1))
  const reads = []
  page.on('request', r => r.url().includes('/api/file?') && reads.push(r.url()))
  await page.keyboard.press('Alt+r')
  await songs.nth(60).waitFor({ state: 'attached' })
  await songs.nth(1).getByText('0:40').waitFor()
  await page.waitForTimeout(600)
  assert(reads.length < 25, String(reads.length))
  const over = await pane.locator('.sounds .over').count()
  await pane.getByText(t('musicOver', { n: 61 - over, all: 61 })).waitFor()
  assert(over >= 29)
  // Nothing on the card yet.
  rmSync(join(card, 'music'), { recursive: true })
  await page.keyboard.press('Alt+r')
  await pane.getByText(t('musicEmpty')).waitFor()
  await send([file('First.mp3', mp3(5))])
  await songs.getByText('0:05').waitFor()
  assert(existsSync(join(card, 'music/First.mp3')))
}

async function recorder({ page, card, t, button, pane }) {
  const { wav } = await import('./sample-sounds.mjs')
  const rows = pane.locator('.sounds li'), bar = pane.locator('.sound-bar'), first = join(card, 'recordings/S0012.wav')
  await rows.nth(5).waitFor()
  assert(await rows.first().getByText('0:09').isVisible())
  await rows.first().locator('button').first().click()
  await bar.getByText(/0:0[1-9] \/ 0:09/).waitFor()
  await page.keyboard.press('ArrowDown')
  assert(await rows.nth(1).locator('button').first().evaluate(el => el === document.activeElement))
  const saved = page.waitForEvent('download')
  await rows.first().locator('a').click()
  assert.equal((await saved).suggestedFilename(), 'S0012.wav')
  await rows.first().locator('button').last().click()
  await page.keyboard.press('Escape')
  assert(existsSync(first))
  await rows.first().locator('button').last().click()
  await button('yesDelete').click()
  await rows.nth(5).waitFor({ state: 'detached' })
  assert(!existsSync(first) && !await bar.isVisible())
  // More than the app lists.
  for (let i = 100; i < 200; i++) writeFileSync(join(card, 'recordings', `S0${i}.wav`), wav(1))
  await page.keyboard.press('Alt+r')
  await rows.nth(105).waitFor({ state: 'attached' })
  assert.equal(await pane.locator('.sounds li').nth(64).innerText(), t('recorderOver', { n: 64 }))
  rmSync(join(card, 'recordings'), { recursive: true })
  await page.keyboard.press('Alt+r')
  await pane.getByText(t('recorderNone')).waitFor()
}

const WINDOWS = Object.fromEntries(Object.entries({ radio, music, recorder }).filter(([id]) => !process.argv[2] || id === process.argv[2]))

async function main() {
  const { createPortal, seed } = await import('./mock.mjs')
  const { TEXTS } = await import('../../components/portal/text/load.mjs')
  const browser = await chromium.launch({ headless: true, executablePath: process.env.CHROME_BIN, args: ['--mute-audio'] })
  try {
    for (const language of Object.keys(TEXTS)) for (const [id, run] of Object.entries(WINDOWS)) {
      const card = mkdtempSync(join(tmpdir(), 'sumi-card-'))
      seed(card, language)
      const portal = createPortal({ card, language }), errors = []
      await new Promise(resolve => portal.server.listen(PORT, '127.0.0.1', resolve))
      const page = await browser.newPage({ viewport: { width: 1280, height: 800 } })
      page.setDefaultTimeout(8000)
      page.on('pageerror', e => errors.push(e))
      page.on('request', r => assert.equal(new URL(r.url()).hostname, '127.0.0.1'))
      const t = (key, values = {}) => TEXTS[language][key].replace(/\{(\w+)\}/g, (all, k) => values[k] ?? all)
      try {
        await page.goto('http://127.0.0.1:' + PORT)
        await page.locator('.digit').first().fill(portal.code)
        await page.locator('.dt[data-shortcut=launcher]').click()
        await page.locator(`.app-tile:has(img[src="/icons/${id}.svg"])`).click()
        const pane = page.locator(`.${id}-pane`)
        await run({ page, card, portal, pane, t, button: key => pane.getByRole('button', { name: t(key), exact: true }),
          saved: () => page.getByText(t('saved'), { exact: true }).waitFor() })
        await page.setViewportSize({ width: 390, height: 844 })
        assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth))
        assert.deepEqual(errors, [])
        console.log(language, id, 'passed')
      } catch (e) {
        if (process.env.PORTAL_SHOTS) await page.screenshot({ path: join(process.env.PORTAL_SHOTS, `${language}-${id}-failed.png`) })
        throw e
      } finally {
        await page.close()
        await portal.close()
        rmSync(card, { recursive: true, force: true })
      }
    }
  } finally { await browser.close() }
}
main().then(() => process.exit()).catch(e => { console.error(e); process.exit(1) })
