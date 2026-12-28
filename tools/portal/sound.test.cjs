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

const WINDOWS = { radio }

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
        await page.locator(`.dt[data-shortcut=${id}]`).click()
        const pane = page.locator(`.${id}-pane`)
        await run({ page, card, portal, pane, t, button: key => pane.getByRole('button', { name: t(key), exact: true }),
          saved: () => page.getByText(t('saved'), { exact: true }).waitFor() })
        await page.setViewportSize({ width: 390, height: 844 })
        assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth))
        assert.deepEqual(errors, [])
        console.log(language, id, 'passed')
      } finally {
        await page.close()
        await portal.close()
        rmSync(card, { recursive: true, force: true })
      }
    }
  } finally { await browser.close() }
}
main().then(() => process.exit()).catch(e => { console.error(e); process.exit(1) })
