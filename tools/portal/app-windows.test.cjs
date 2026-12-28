// The windows of single apps on the mock, in Chromium. Optional, as browser.test.cjs: it needs
// Playwright, or NODE_PATH pointing at one. SUMI_SHOTS names a folder for screenshots.
const { chromium } = require('playwright')
const assert = require('node:assert/strict')
const { existsSync, mkdtempSync, readFileSync, readdirSync, rmSync, utimesSync, writeFileSync } = require('node:fs')
const { tmpdir } = require('node:os')
const { join } = require('node:path')

let TEXTS
const today = (offset = 0) => {
  const d = new Date()
  d.setDate(d.getDate() + offset)
  return `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`
}
// The device changes a file while the window is open: later than what the window read.
function touch(path, data) {
  writeFileSync(path, data)
  const later = Date.now() / 1000 + 60
  utimesSync(path, later, later)
}

// Opens a window from Applications on a card with the sample files, or on the one given.
async function visit(browser, language, id, run, { width = 1280, height = 800, card, seeded = true } = {}) {
  const { createPortal, seed } = await import('./mock.mjs')
  const folder = card ?? mkdtempSync(join(tmpdir(), 'sumi-app-'))
  if (seeded) seed(folder, language)
  const portal = createPortal({ card: folder, language })
  await new Promise(resolve => portal.server.listen(0, '127.0.0.1', resolve))
  const context = await browser.newContext({ viewport: { width, height }, locale: { en: 'en-GB', pl: 'pl-PL', ru: 'ru-RU' }[language] })
  const page = await context.newPage()
  page.setDefaultTimeout(6000)
  const errors = []
  page.on('pageerror', e => errors.push(e))
  const strings = TEXTS[language]
  const open = async () => {
    await page.locator('.dt:has(img[src="/icons/launcher.svg"])').click()
    await page.locator(`.app-tile:has(img[src="/icons/${id}.svg"])`).click()
  }
  const shot = async name => {
    if (process.env.SUMI_SHOTS) await page.screenshot({ path: join(process.env.SUMI_SHOTS, `${language}-${name}-${width}.png`) })
  }
  const button = name => page.locator('.win').getByRole('button', { name, exact: true })
  const item = key => page.getByRole('menuitem', { name: strings[key], exact: true })
  // No window ever scrolls sideways.
  const fits = async () => assert(await page.evaluate(() => {
    const wide = el => el.scrollWidth > el.clientWidth + 1 && ['auto', 'scroll'].includes(getComputedStyle(el).overflowX)
    return document.documentElement.scrollWidth <= innerWidth && ![...document.querySelectorAll('.win-body, .win-body *')].some(wide)
  }), 'scrolls sideways')
  try {
    await page.goto('http://127.0.0.1:' + portal.server.address().port)
    await page.locator('.digit').first().fill(portal.code)
    await page.locator('.dock').waitFor()
    await open()
    await run({ page, card: folder, strings, shot, button, item, fits, open, portal })
    assert.deepEqual(errors, [])
  } catch (e) {
    await page.screenshot({ path: join(tmpdir(), 'sumi-app-failed.png') })
    throw e
  } finally {
    await context.close()
    await portal.close()
    if (!card) rmSync(folder, { recursive: true, force: true })
  }
}

async function calendar(browser, language) {
  const read = card => readFileSync(join(card, 'calendar/calendar.ics'), 'latin1')
  await visit(browser, language, 'calendar', async ({ page, card, strings, shot, button, fits }) => {
    const pane = page.locator('.cal-pane'), title = pane.getByRole('textbox', { name: strings.calTitle }), save = button(strings.save)
    await pane.locator('.cal-event').first().waitFor()
    await shot('calendar')
    const before = read(card)
    // A new event, with the keyboard alone from the chosen day.
    await pane.locator('[aria-selected=true]').focus()
    await page.keyboard.press('ArrowRight')
    assert.equal(await page.locator('.cal-day:focus').getAttribute('aria-selected'), 'true')
    await page.keyboard.press('Control+Enter')
    assert(await title.evaluate(el => el === document.activeElement))
    assert(await save.isDisabled())
    await page.keyboard.type('Szachy, z Tomkiem')
    await pane.locator('[type=time]').nth(0).fill('17:15')
    await pane.locator('[type=time]').nth(0).dispatchEvent('change')
    assert.equal(await pane.locator('[type=time]').nth(1).inputValue(), '18:15', 'the length stays')
    await pane.locator('[type=date]').nth(1).fill(today(-3))
    await pane.getByText(strings.calBackwards).waitFor()
    assert(await save.isDisabled())
    await pane.locator('[type=date]').nth(1).fill(today(1))
    await page.keyboard.press('Control+s')
    await pane.locator('.cal-event', { hasText: 'Szachy, z Tomkiem' }).first().waitFor()
    const added = read(card), start = added.indexOf('END:VCALENDAR') - (added.length - before.length)
    assert.equal(added.slice(0, start) + added.slice(start + added.length - before.length), before)
    assert.match(added, new RegExp(`SUMMARY:Szachy\\\\, z Tomkiem\\r\\nDTSTART:${today(1).replaceAll('-', '')}T171500\\r\\n`))
    // Typed text is not lost by a click elsewhere or the close button.
    await pane.locator('.cal-event', { hasText: 'Szachy' }).first().click()
    await title.fill('Szachy w klubie')
    let asked = 0
    page.on('dialog', d => { asked++; d.dismiss() })
    await pane.locator('.cal-day').first().click()
    await page.locator('.wx').click()
    assert.equal(asked, 2)
    assert.equal(await title.inputValue(), 'Szachy w klubie')
    // The device adds an event meanwhile. Both changes stay.
    touch(join(card, 'calendar/calendar.ics'), Buffer.from(added.replace('END:VCALENDAR',
      'BEGIN:VEVENT\r\nUID:dev\r\nDTSTART:20270101T100000\r\nSUMMARY:Device\r\nEND:VEVENT\r\nEND:VCALENDAR'), 'latin1'))
    await save.click()
    await pane.locator('.cal-event', { hasText: 'Szachy w klubie' }).first().waitFor()
    assert(read(card).includes('SUMMARY:Device') && read(card).includes('SUMMARY:Szachy w klubie'))
    // The device deletes the event that is being changed. The text stays, and is saved as new.
    await pane.locator('.cal-event', { hasText: 'Szachy' }).first().click()
    await title.fill('Szachy u mnie')
    touch(join(card, 'calendar/calendar.ics'), Buffer.from(before, 'latin1'))
    await save.click()
    await pane.locator('.msg.error').waitFor()
    assert.equal(await pane.locator('.msg').innerText(), strings.calGone)
    await save.click()
    const mine = pane.locator('.cal-event', { hasText: 'Szachy u mnie' }).first()
    await mine.waitFor()
    // Deleting asks first. Esc is no.
    await mine.click()
    await button(strings.menuDelete).click()
    await page.keyboard.press('Escape')
    assert(await title.isVisible())
    await button(strings.menuDelete).click()
    await button(strings.yesDelete).click()
    await pane.locator('.cal-form').waitFor({ state: 'detached' })
    assert.equal(await mine.count(), 0)
    assert.equal(read(card), before)
    // An event of another file is only shown.
    await pane.locator('.cal-event', { hasText: '.ics' }).first().click()
    assert(await title.isDisabled())
    assert.equal(await save.count(), 0)
    await fits()
  })
  // No folder yet: the first event makes it and the file.
  await visit(browser, language, 'calendar', async ({ page, card, strings, button }) => {
    await page.locator('.cal-pane').getByText(strings.calEmpty).waitFor()
    await button(strings.calNew).click()
    await page.keyboard.type('First')
    await page.keyboard.press('Enter')
    await page.locator('.cal-event', { hasText: 'First' }).first().waitFor()
    assert.match(read(card), /^BEGIN:VCALENDAR\r\n[^]*END:VCALENDAR\r\n$/)
    // A swap the device could not finish: calendar.new is the only whole file.
    const { renameSync } = require('node:fs')
    renameSync(join(card, 'calendar/calendar.ics'), join(card, 'calendar/calendar.new'))
    await page.keyboard.press('Alt+r')
    await page.waitForTimeout(400)
    assert.deepEqual(readdirSync(join(card, 'calendar')), ['calendar.ics'])
    // The cable is out: the text stays in the form.
    await button(strings.calNew).click()
    await page.keyboard.type('Second')
    await page.route('**/api/**', r => r.abort())
    await page.keyboard.press('Enter')
    await page.locator('.cal-pane').getByText(strings.e_offline).waitFor()
    assert.equal(await page.locator('.cal-form input').first().inputValue(), 'Second')
    await page.unroute('**/api/**')
    await page.keyboard.press('Control+s')
    await page.locator('.cal-event', { hasText: 'Second' }).first().waitFor()
  }, { seeded: false })
  await visit(browser, language, 'calendar', async ({ page, shot, button, strings, fits }) => {
    await page.locator('.cal-event').first().waitFor()
    await shot('calendar')
    await fits()
    await button(strings.calNew).click()
    await shot('calendar-new')
    await fits()
  }, { width: 390, height: 844 })
  console.log(language, 'Calendar: adding, changing, deleting, concurrent edits, read-only files and phone layout passed')
}

const windows = { calendar }

async function main() {
  ;({ TEXTS } = await import('../../components/portal/text/load.mjs'))
  const only = process.argv.slice(2)
  const browser = await chromium.launch({ executablePath: process.env.CHROME_BIN || undefined, args: ['--mute-audio'] })
  try {
    for (const [name, check] of Object.entries(windows)) {
      if (only.length && !only.includes(name)) continue
      for (const language of Object.keys(TEXTS)) await check(browser, language)
    }
  } finally { await browser.close() }
}
main().catch(e => { console.error(e); process.exitCode = 1 })
