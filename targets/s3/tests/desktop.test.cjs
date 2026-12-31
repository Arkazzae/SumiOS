// The full Portal in a browser, against the real HTTP, TCP and FAT code over the simulated cable
// (net_proxy.py), where each connection of the browser is one on the device. Everything stays on
// loopback. Needs Playwright:
//
//     make build/host/net_bridge
//     node targets/s3/tests/desktop.test.cjs [folder for pictures]
//
// BROWSER=webkit runs it in WebKit, which opens and reuses connections in its own way.
const playwright = require('playwright')
const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')
const { createHash } = require('node:crypto')
const { readFileSync } = require('node:fs')
const { join } = require('node:path')

const root = join(__dirname, '..', '..', '..')
const engine = process.env.BROWSER || 'chromium'
const sha = bytes => createHash('sha256').update(bytes).digest('hex')

async function test(browser, language, pictures) {
  const { TEXTS } = await import('../../../components/portal/text/load.mjs')
  const w = TEXTS[language]
  const proxy = spawn(process.env.PYTHON || 'python3', ['-BS', join(__dirname, 'net_proxy.py'), join(root, 'build/host/net_bridge'), language],
    { stdio: ['ignore', 'pipe', 'inherit'] })
  try {
    const port = await new Promise((resolve, reject) => {
      proxy.stdout.once('data', data => resolve(String(data).trim()))
      proxy.once('exit', () => reject(Error('the bridge ended')))
    })
    const base = 'http://127.0.0.1:' + port
    const page = await browser.newPage({ viewport: { width: 1440, height: 900 }, acceptDownloads: true })
    page.setDefaultTimeout(20000)
    const errors = [], failed = []
    page.on('pageerror', e => errors.push(String(e)))
    page.on('requestfailed', r => failed.push(r.url() + ' ' + r.failure()?.errorText))
    const control = async (what, body = '') => (await fetch(base + '/test/' + what, { method: 'POST', body })).json()
    const close = pane => page.locator(`.win:has(.${pane}) .wx`).click()
    let shots = 0
    const shot = async name => { if (pictures) await page.screenshot({ path: join(pictures, `desktop-${engine}-${language}-${++shots}-${name}.png`) }) }
    // Every connection was taken at once, none was cut, and no request failed.
    async function smooth(what) {
      const s = await control('stats')
      assert.deepEqual([s.unanswered, s.cut, failed, errors], [0, 0, [], []], what)
      return s
    }
    // The dock fetches the icon of a window that is not pinned when it opens.
    const desktop = async () => {
      await page.locator('.clock').waitFor()
      await page.waitForFunction(() => /\d/.test(document.querySelector('.clock')?.textContent) &&
        document.body.textContent.includes('67%') && [...document.images].every(i => (i.loading === 'lazy' && !i.offsetWidth) || (i.complete && i.naturalWidth)))
      assert.equal(await page.locator('.dock img[src="/icons/files.svg"]').isVisible(), true)
    }

    // The whole desktop loads, three times over, and says what the device says.
    await page.goto(base)
    await page.locator('.pair-form').waitFor()
    assert.equal(await page.title(), 'SumiOS · ' + w.pairing)
    await shot('pair')
    await page.locator('.pair-form input').first().click()
    await page.keyboard.type(await control('code'))
    if (await page.locator('.pair-form').count()) await page.keyboard.press('Enter').catch(() => {})
    await desktop()
    await shot('desktop')
    const first = await smooth('the first load')
    for (let i = 0; i < 2; i++) {
      await page.waitForLoadState('networkidle') // A reload cancels what is still on its way.
      await page.reload()
      await desktop()
    }
    const loaded = await smooth('reloads')
    assert(loaded.most <= 8, `${loaded.most} connections at once`)
    console.log(engine, language, `${first.requests} requests to the desktop, ${loaded.requests} with two reloads, at most ${loaded.most} at once`)

    // Files.
    await page.locator('.dock img[src="/icons/files.svg"]').click()
    const pane = page.locator('.files-pane')
    const button = key => pane.getByRole('button', { name: w[key], exact: true })
    const name = text => pane.locator('.files .name').filter({ hasText: text })
    const names = () => pane.locator('.files .name:visible').allInnerTexts()
    const picker = pane.locator('input[type=file]')
    const free = () => pane.locator('.file-toolbar:not([inert])').waitFor()
    const message = key => pane.locator('.msg.error', { hasText: w[key] }).waitFor()
    const file = (name, buffer) => ({ name, mimeType: 'application/octet-stream', buffer: Buffer.from(buffer) })
    const onCard = path => page.evaluate(async path => {
      const bytes = new Uint8Array(await crypto.subtle.digest('SHA-256', await (await fetch('/api/file?path=' + encodeURIComponent(path))).arrayBuffer()))
      return [...bytes].map(b => b.toString(16).padStart(2, '0')).join('')
    }, path)
    await name('DOCS').waitFor()
    assert.deepEqual(await names(), ['DOCS', 'EMPTY.TXT', 'info.txt'])
    await name('info.txt').click()
    await pane.locator('.file-preview pre', { hasText: 'Witaj, SumiOS!' }).waitFor()
    await shot('files')
    await button('close').click()

    await button('newFolder').click()
    await pane.locator('.inline input').fill('Zdjęcia')
    await pane.locator('.inline input').press('Enter')
    await name('Zdjęcia').waitFor()
    await free()
    await name('Zdjęcia').click()
    await pane.locator('.crumbs', { hasText: 'Zdjęcia' }).waitFor()
    await free()
    const small = Buffer.from('<b>Łódź</b>'), newer = Buffer.from('Nowsza wersja')
    await picker.setInputFiles(file('Łąka.txt', small))
    await name('Łąka.txt').waitFor()
    await free()
    assert.equal(await onCard('/Zdjęcia/Łąka.txt'), sha(small))
    await picker.setInputFiles(file('Łąka.txt', newer))
    await button('no').click()
    await free()
    assert.equal(await onCard('/Zdjęcia/Łąka.txt'), sha(small))
    await picker.setInputFiles(file('Łąka.txt', newer))
    await button('yesReplace').click()
    await pane.locator('.msg:not(.error)', { hasText: /1/ }).waitFor()
    await free()
    assert.equal(await onCard('/Zdjęcia/Łąka.txt'), sha(newer))
    await name('Łąka.txt').press('F2')
    await pane.locator('.inline input').fill('łąka 2.txt')
    await pane.locator('.inline input').press('Enter')
    await name('łąka 2.txt').waitFor()
    await free()

    // A large file, there and back.
    const large = readFileSync(join(root, 'build/host/net_bridge')).subarray(0, 700000)
    await picker.setInputFiles(file('large.bin', large))
    await name('large.bin').waitFor({ timeout: 90000 })
    await free()
    const [download] = await Promise.all([page.waitForEvent('download'),
      pane.locator('tr', { hasText: 'large.bin' }).locator('a[download]').click()])
    assert.equal(sha(readFileSync(await download.path())), sha(large))
    assert.equal(download.suggestedFilename(), 'large.bin')
    // One that does not fit is refused before it is sent.
    let sent = 0
    page.on('request', r => { sent += r.url().includes('huge.bin') })
    await picker.setInputFiles(file('huge.bin', Buffer.alloc(2200000)))
    await message('e_full')
    await free()
    assert.equal(sent, 0)
    assert.deepEqual((await names()).sort(), ['large.bin', 'łąka 2.txt'])

    // Deleting asks, and a folder with something inside stays.
    await button('keyParent').click()
    await name('Zdjęcia').waitFor()
    await free()
    await name('Zdjęcia').press('Delete')
    await button('yesDelete').click()
    await message('e_not_empty')
    await free()
    await name('info.txt').press('Delete')
    await button('yesDelete').click()
    await name('info.txt').waitFor({ state: 'detached' })
    await free()

    // A folder that comes in pieces is whole in the window.
    await page.evaluate(async () => {
      const send = (method, path, body) => fetch('/api/' + path, { method, body }).then(r => { if (!r.ok) throw Error(r.status) })
      await send('POST', 'folder?path=/many')
      for (let i = 0; i < 230; i++) await send('PUT', 'file?path=/many/' + `${1000 + i} ` + 'abcdefghij'.repeat(5), 'x')
    })
    await button('prefsReload').click()
    await name('many').click()
    await name('1229').waitFor()
    assert.equal(await pane.locator('.files .name').count(), 230)
    await free()
    await shot('many')
    // And in the Terminal, which asks from a worker of its own.
    await page.locator('.dock img[src="/icons/terminal.svg"]').click()
    await page.locator('.term-input').fill('ls /many')
    await page.locator('.term-input').press('Enter')
    await page.locator('.term-output', { hasText: '1229 ' }).waitFor()
    assert.equal((await page.locator('.term-output').innerText()).match(/\b1\d{3} abcdefghij/g).length, 230)
    await shot('terminal')
    await page.locator('.term-input').press('Escape')
    await page.locator('.terminal').waitFor({ state: 'detached' })
    await smooth('files')

    // Notes and Paint make their folder and save there, twice.
    await page.locator('.dock img[src="/icons/notes.svg"]').click()
    const notes = page.locator('.notes-pane')
    await notes.locator('.note-sheet:not([inert])').waitFor()
    for (const text of ['Zażółć\n- [ ] mleko', 'Zażółć\n- [x] mleko']) {
      await notes.locator('.note-title').fill('Zakupy')
      await notes.locator('.note-text').fill(text)
      await notes.getByRole('button', { name: w.save, exact: true }).click()
      await notes.locator('.note-status', { hasText: new RegExp('^' + w.saved) }).waitFor()
      assert.equal(await onCard('/notes/Zakupy.txt'), sha(text))
    }
    await shot('notes')
    await close('notes-pane')
    await page.locator('.dock img[src="/icons/paint.svg"]').click()
    const paint = page.locator('.paint-pane')
    await page.waitForFunction(() => document.querySelector('.paint-name')?.value)
    await paint.locator('.paint-name').fill('kot')
    await paint.getByRole('button', { name: w.saveDevice, exact: true }).click()
    await paint.locator('.paint-status', { hasText: '/drawings/kot.bmp' }).waitFor()
    await shot('paint')
    await close('paint-pane')
    await smooth('notes and paint')

    // The card is pulled out and put back.
    await control('card')
    await button('prefsReload').click()
    await message('e_card')
    await shot('no-card')
    await control('card')
    await button('prefsReload').click()
    await name('1229').waitFor()
    await free()
    const upload = page.waitForRequest(r => r.method() === 'PUT')
    await picker.setInputFiles(file('cut.bin', Buffer.concat(Array(12).fill(large)))) // Longer than the pull takes.
    await upload
    await page.waitForTimeout(150)
    await control('card')
    await message('e_card')
    await control('card')
    await button('prefsReload').click()
    await free()
    await name('1229').waitFor()
    assert.equal(await name('cut.bin').count(), 0)
    assert.equal(await onCard('/Zdjęcia/large.bin'), sha(large))
    await smooth('the card')

    // The Cardputer's own screen, live, and its keys.
    await page.locator('.dock-item.wide button').click()
    const live = page.locator('.screen-pane')
    // What net_bridge draws: a white square that the arrows move.
    const lit = (x, y) => page.waitForFunction(([x, y]) =>
      document.querySelector('.screen-pane canvas').getContext('2d').getImageData(x, y, 1, 1).data.join() === '255,255,255,255', [x, y])
    await live.locator('.live-state.on').waitFor()
    await lit(113, 61)
    await live.getByRole('button', { name: w.kbdOff, exact: true }).click()
    await page.keyboard.press('ArrowRight')
    await page.keyboard.press('ArrowDown')
    await lit(135, 83)
    await shot('live')
    await control('private')
    await live.getByText(w.screenPrivate, { exact: true }).waitFor()
    assert.equal(await live.getByRole('button', { name: w.kbdOff, exact: true }).isEnabled(), false)
    await shot('live-private')
    await control('private')
    await live.locator('.live-state.on').waitFor()
    await control('dark')
    await live.getByText(w.screenDark, { exact: true }).waitFor()
    await control('dark')
    await live.locator('.live-state.on').waitFor()
    await close('screen-pane')
    // Only one may watch. The window says so while somebody else does.
    await page.evaluate(() => new Promise(done => {
      window.other = new WebSocket(`ws://${location.host}/api/screen`)
      window.other.onmessage = done
    }))
    await page.locator('.dock-item.wide button').click()
    await live.getByText(w.busyLong, { exact: true }).waitFor()
    await close('screen-pane')
    await page.evaluate(() => window.other.close())
    await smooth('the live screen')

    await page.locator('.tb-status').click()
    await page.locator('.panel-state').getByRole('button', { name: w.logout, exact: true }).click()
    await page.locator('.pair-form').waitFor()

    // Without a clock the device takes the computer's, once, and the page shows it.
    await control('unset')
    let offers = 0
    page.on('request', r => { offers += r.url().includes('/api/time') })
    await page.locator('.pair-form input').first().click()
    await page.keyboard.type(await control('code'))
    if (await page.locator('.pair-form').count()) await page.keyboard.press('Enter').catch(() => {})
    await desktop()
    await page.waitForFunction(async () => Math.abs((await (await fetch('/api/status')).json()).time - Date.now() / 1000) < 60)
    await page.waitForFunction(() => document.querySelector('.clock').textContent.includes(
      String(new Date(Date.now() + 3600000).getUTCHours()).padStart(2, '0')))
    await page.waitForTimeout(1000)
    assert.equal(offers, 1)
    const end = await smooth('the end')
    console.log('ok', engine, language, `${end.requests} requests, at most ${end.most} at once`)
    await page.close()
  } finally {
    proxy.kill()
  }
}

async function main() {
  const browser = await playwright[engine].launch({ executablePath: process.env.CHROME_BIN })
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
