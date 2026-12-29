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

// Opens a window from Applications on a card with the sample files, or on the one given. The page
// is plain HTTP under a name, as on the device, where a browser offers fewer functions.
async function visit(browser, language, id, run, { width = 1280, height = 800, card, seeded = true } = {}) {
  const { createPortal, seed } = await import('./mock.mjs')
  const folder = card ?? mkdtempSync(join(tmpdir(), 'sumi-app-'))
  if (seeded) seed(folder, language)
  const portal = createPortal({ card: folder, language })
  await new Promise(resolve => portal.server.listen(0, '127.0.0.1', resolve))
  const context = await browser.newContext({ viewport: { width, height }, locale: { en: 'en-GB', pl: 'pl-PL', ru: 'ru-RU', es: 'es-ES', fr: 'fr-FR' }[language] })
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
    await page.goto('http://sumi.local:' + portal.server.address().port)
    await page.locator('.digit').first().fill(portal.code)
    await page.locator('.dock').waitFor()
    assert.equal(await page.evaluate(() => isSecureContext), false)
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

async function flashcards(browser, language) {
  const names = { pl: ['Hiszpański, kuchnia', 'Chmury'], en: ['Spanish, the kitchen', 'Clouds'] }
  const [kitchen, clouds] = names[language] ?? names.en
  await visit(browser, language, 'flashcards', async ({ page, card, strings, shot, button, item, fits }) => {
    const folder = join(card, 'flashcards'), file = name => join(folder, name + '.tsv'), read = name => readFileSync(file(name), 'utf8')
    const title = page.locator('.note-title'), rows = page.locator('.card-row'), status = page.locator('.note-status')
    const cell = (row, side) => rows.nth(row).locator('textarea').nth(side)
    const focused = async (row, side) => assert(await cell(row, side).evaluate(el => el === document.activeElement), `not in ${row}, ${side}`)
    const paste = (el, data) => el.evaluate((el, data) => {
      const clipboardData = new DataTransfer()
      clipboardData.setData('text/plain', data)
      el.dispatchEvent(new ClipboardEvent('paste', { clipboardData, bubbles: true, cancelable: true }))
    }, data)
    await rows.nth(11).waitFor()
    assert.equal(await title.inputValue(), kitchen)
    await page.locator('.note-item .ni-line', { hasText: '26' }).waitFor()
    await shot('flashcards')
    const before = read(kitchen)
    // Two cards with the keyboard alone: Tab to the answer, Enter to the next question.
    await cell(11, 0).focus()
    await page.keyboard.type('la mesa')
    assert.equal(await status.innerText(), strings.cardsNoAnswer.replace('{n}', 12))
    await page.keyboard.press('Control+s')
    await focused(11, 1)
    assert.equal(read(kitchen), before, 'half a card is not saved')
    await page.keyboard.type('stół')
    await page.keyboard.press('Enter')
    await focused(12, 0)
    await page.keyboard.type('la silla')
    await page.keyboard.press('Tab')
    await focused(12, 1)
    await page.keyboard.type('krzesło')
    await page.keyboard.press('Control+s')
    await page.getByText(strings.cardsSaved).waitFor()
    assert.equal(read(kitchen), before + 'la mesa\tstół\nla silla\tkrzesło\n')
    // A deleted card comes back with Undo, and an emptied one goes.
    await rows.nth(12).hover()
    await rows.nth(12).getByRole('button').click()
    await button(strings.undo).click()
    assert.equal(await cell(12, 1).inputValue(), 'krzesło')
    await cell(12, 0).focus()
    await page.keyboard.press('Control+Shift+Backspace')
    // Rows of a spreadsheet land after the card, answers alone fill the empty ones.
    await cell(0, 0).focus()
    await paste(cell(0, 0), 'uno\t"jeden\n(1)"\r\ndos\tdwa\r\n')
    assert.deepEqual([await cell(1, 0).inputValue(), await cell(1, 1).inputValue(), await cell(2, 1).inputValue()], ['uno', 'jeden (1)', 'dwa'])
    await focused(3, 0)
    await cell(1, 1).fill('')
    await cell(2, 1).fill('')
    await paste(cell(1, 1), 'one\ntwo\n')
    assert.deepEqual([await cell(1, 1).inputValue(), await cell(2, 1).inputValue()], ['one', 'two'])
    await title.fill('Kuchnia / 1')
    await button(strings.save).click()
    await page.getByText(strings.cardsSaved).waitFor()
    assert(!existsSync(file(kitchen)))
    const lines = before.split('\n')
    assert.equal(read('Kuchnia - 1'), [lines[0], 'uno\tone', 'dos\ttwo', ...lines.slice(1, -1), 'la mesa\tstół', ''].join('\n'))
    // The limits are said before saving.
    await paste(cell(0, 0), Array.from({ length: 256 }, (_, i) => `q${i}\ta${i}`).join('\n'))
    await page.locator('.note-progress.over').waitFor()
    await button(strings.undo).click()
    // The card changed meanwhile: nothing is lost.
    await cell(0, 1).fill('mine')
    touch(file('Kuchnia - 1'), 'device\tone\n')
    await button(strings.save).click()
    await page.locator('.note-banner').waitFor()
    assert.equal(read('Kuchnia - 1'), 'device\tone\n')
    let asked = 0
    page.once('dialog', d => { asked++; d.dismiss() })
    await page.locator('.note-item', { hasText: clouds }).click()
    assert.equal(asked, 1)
    await page.locator('.note-banner').getByRole('button', { name: strings.saveCopy }).click()
    await page.locator('.note-banner').waitFor({ state: 'hidden' })
    assert(read(`Kuchnia - 1 (${strings.copySuffix})`).includes('\tmine\n'))
    // Long answers show whole.
    await page.locator('.note-item', { hasText: clouds }).click()
    await page.waitForFunction(clouds => document.querySelector('.note-title').value === clouds, clouds)
    assert(await cell(0, 1).evaluate(el => el.offsetHeight > 50 && el.scrollHeight <= el.clientHeight + 1))
    await fits()
    // Deleting asks, and the next deck opens.
    await button(strings.cardsMore).click()
    await item('menuDelete').click()
    await button(strings.no).click()
    assert(existsSync(file(clouds)))
    await button(strings.cardsMore).click()
    await item('menuDelete').click()
    await button(strings.yesDelete).click()
    await page.waitForFunction(clouds => document.querySelector('.note-title').value !== clouds, clouds)
    assert(!existsSync(file(clouds)))
  })
  // No folder, a file that is no deck, a very long name and more decks than the app shows.
  await visit(browser, language, 'flashcards', async ({ page, card, strings, button, fits }) => {
    const folder = join(card, 'flashcards'), title = page.locator('.note-title')
    await page.getByText(strings.cardsNone).waitFor()
    await button(strings.cardsNew).click()
    await page.keyboard.type('Pierwsza')
    await page.keyboard.press('Control+s')
    await page.getByText(strings.cardsNothing).waitFor()
    await page.keyboard.type('q')
    await page.keyboard.press('Tab')
    await page.keyboard.type('a')
    await page.route('**/api/**', r => r.abort())
    await page.keyboard.press('Control+s')
    await page.getByText(strings.e_offline).waitFor()
    await page.unroute('**/api/**')
    await page.keyboard.press('Control+s')
    await page.locator('.note-item.on').waitFor()
    assert.equal(readFileSync(join(folder, 'Pierwsza.tsv'), 'utf8'), 'q\ta\n')
    writeFileSync(join(folder, 'broken.tsv'), Buffer.from([0x61, 9, 0xb1]))
    for (let i = 0; i < 33; i++) writeFileSync(join(folder, (i ? 'deck ' + i : 'long'.repeat(40)) + '.tsv'), 'a\tb\n')
    await page.keyboard.press('Alt+r')
    await page.getByText(strings.cardsManyFiles.replace('{n}', 32)).waitFor()
    await fits()
    await page.locator('.note-item[title=broken]').click()
    await page.getByText(strings.cardsUnreadable).waitFor()
    assert(await title.isDisabled() && await button(strings.save).isDisabled())
  }, { seeded: false })
  await visit(browser, language, 'flashcards', async ({ page, shot, button, strings, fits }) => {
    await page.locator('.card-row').nth(11).waitFor()
    await shot('flashcards')
    await fits()
    await button(strings.cardsSide).click()
    await shot('flashcards-list')
    await page.locator('.note-item', { hasText: clouds }).click()
    await page.locator('.card-row').nth(5).waitFor()
    await fits()
  }, { width: 390, height: 844 })
  console.log(language, 'Flashcards: typing, pasting, undo, limits, conflicts, broken decks and phone layout passed')
}

async function reader(browser, language) {
  const { sampleBooks, zip } = await import('./sample-apps.mjs')
  const samples = sampleBooks(language === 'pl'), [lake, hills] = samples, rings = samples[3]
  const drop = (page, files) => page.locator('.reader-pane').evaluate((el, files) => {
    const dataTransfer = new DataTransfer()
    for (const [name, data] of files) dataTransfer.items.add(new File([Uint8Array.from(atob(data), c => c.charCodeAt(0))], name))
    el.dispatchEvent(new DragEvent('drop', { dataTransfer, bubbles: true, cancelable: true }))
  }, files.map(([name, data]) => [name, Buffer.from(data).toString('base64')]))
  await visit(browser, language, 'reader', async ({ page, card, strings, shot, button, item, fits }) => {
    const at = name => join(card, 'books', name), panel = page.locator('.book-panel'), book = title => page.locator('.book', { has: page.locator('strong', { hasText: title }) })
    const asked = []
    page.on('request', r => { if (r.url().includes('/api/file')) asked.push(decodeURIComponent(r.url())) })
    // A title comes from the app's files, or from the book when the app has not opened it.
    await book(rings.title).locator('img').waitFor()
    await page.waitForFunction(() => document.querySelectorAll('.book canvas').length === 3)
    assert.deepEqual(await page.locator('.book-shelf h2').allInnerTexts(), [strings.bookLately, strings.bookRest])
    assert.equal(await page.locator('.book strong').first().innerText(), lake.title)
    await shot('reader')
    // The keyboard walks the shelf across its headings.
    await page.locator('.book').first().focus()
    await page.keyboard.press('ArrowRight')
    await page.keyboard.press('Enter')
    assert.equal(await panel.locator('h3').innerText(), hills.title)
    await panel.getByText(strings.bookRead.replace('{p}', 8)).waitFor()
    await panel.locator('img').waitFor()
    await page.keyboard.press('ArrowDown')
    assert(await page.locator('.book').nth(4).evaluate(el => el === document.activeElement))
    await page.keyboard.press('ArrowUp')
    assert(await page.locator('.book').nth(1).evaluate(el => el === document.activeElement))
    await panel.getByRole('link', { name: strings.menuDownload }).focus()
    await page.keyboard.press('Escape')
    assert(await panel.isHidden())
    await page.keyboard.press('Control+f')
    await page.keyboard.type(rings.author.slice(0, 6))
    await page.waitForFunction(() => document.querySelectorAll('.book').length === 1)
    await page.locator('.reader-pane input[type=search]').fill('')
    // Two books and a file that is none. The last one is shown.
    await drop(page, [['picture.gif', 'GIF'], ['notes_from_a_trip.txt', 'Day one'], ['new book.epub', rings.data]])
    await panel.locator('h3', { hasText: rings.title }).waitFor()
    await page.getByText(strings.bookFormats).waitFor()
    assert(readFileSync(at('new book.epub')).equals(rings.data) && !existsSync(at('picture.gif')))
    await book('notes from a trip').waitFor()
    // A book the app cannot open, and one with a name that is taken, ask first.
    await drop(page, [['bad.epub', 'not a book']])
    await page.getByText(strings.bookBroken).waitFor()
    await button(strings.no).click()
    await page.locator('.ask').waitFor({ state: 'hidden' })
    assert(!existsSync(at('bad.epub')))
    await drop(page, [['NEW BOOK.epub', lake.data]])
    await button(strings.yesReplace).click()
    await panel.locator('h3', { hasText: lake.title }).waitFor()
    assert(readFileSync(at('new book.epub')).equals(lake.data))
    // A failed upload says so, and the shelf stays.
    await page.route('**/api/file**', r => r.request().method() === 'PUT' ? r.abort() : r.continue())
    await drop(page, [['late.txt', 'x']])
    await page.locator('.reader-pane .msg.error', { hasText: strings.e_offline }).waitFor()
    await page.unroute('**/api/file**')
    await button(strings.menuDelete).click()
    await page.keyboard.press('Escape')
    assert(existsSync(at('new book.epub')))
    await button(strings.menuDelete).click()
    await button(strings.yesDelete).click()
    await panel.waitFor({ state: 'hidden' })
    assert(!existsSync(at('new book.epub')))
    // A large book is not sent over for its cover. Names are long, and there are hundreds.
    writeFileSync(at('huge.epub'), zip([['x', Buffer.alloc(3 << 20, 'ab'), false]]))
    writeFileSync(at('long_'.repeat(45) + '.txt'), 'x')
    for (let i = 0; i < 300; i++) writeFileSync(at(`part ${i}.txt`), 'x')
    writeFileSync(at('torn.epub'), 'torn')
    asked.length = 0
    await button(strings.bookMore).click()
    await item('prefsReload').click()
    await page.getByText(strings.bookMany.replace('{n}', 256)).waitFor()
    await book('huge').click()
    await page.waitForTimeout(300)
    assert(!asked.some(url => url.includes('huge')), 'read a large book')
    await book('torn').click()
    await panel.getByText(strings.bookBroken).waitFor()
    await book('long long').click()
    await fits()
  })
  await visit(browser, language, 'reader', async ({ page, card, strings }) => {
    await page.getByText(strings.bookNone).waitFor()
    await drop(page, [['first.epub', lake.data]])
    await page.locator('.book-panel h3', { hasText: lake.title }).waitFor()
    assert(readFileSync(join(card, 'books/first.epub')).equals(lake.data))
  }, { seeded: false })
  await visit(browser, language, 'reader', async ({ page, shot, fits }) => {
    await page.locator('.book img').first().waitFor()
    await shot('reader')
    await fits()
    await page.locator('.book').nth(1).click()
    assert(await page.locator('.book').first().isHidden())
    assert.equal(await page.evaluate(() => document.activeElement.className), 'ib book-close')
    await shot('reader-book')
    await fits()
    await page.keyboard.press('Escape')
    assert(await page.locator('.book').nth(1).evaluate(el => el === document.activeElement))
  }, { width: 390, height: 844 })
  console.log(language, 'Reader: covers, progress, keyboard, adding, replacing, deleting, large and damaged books and phone layout passed')
}

const windows = { calendar, flashcards, reader }

async function main() {
  ;({ TEXTS } = await import('../../components/portal/text/load.mjs'))
  const only = process.argv.slice(2)
  const browser = await chromium.launch({ executablePath: process.env.CHROME_BIN || undefined, args: ['--mute-audio', '--host-resolver-rules=MAP sumi.local 127.0.0.1'] })
  try {
    for (const [name, check] of Object.entries(windows)) {
      if (only.length && !only.includes(name)) continue
      for (const language of Object.keys(TEXTS)) await check(browser, language)
    }
  } finally { await browser.close() }
}
main().catch(e => { console.error(e); process.exitCode = 1 })
