// The page of the Portal over Wi-Fi in a browser, against the real HTTP code over a simulated network
// (net_proxy.py): what it says, and that no password and no key leaves the page. Everything stays on
// loopback. Needs Playwright:
//
//     make build/host/net_bridge
//     node targets/s3/tests/wifi.test.cjs [folder for pictures]
//
// BROWSER=webkit runs it in WebKit.
const playwright = require('playwright')
const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')
const { join } = require('node:path')

const root = join(__dirname, '..', '..', '..')
const engine = process.env.BROWSER || 'chromium'
const SECRET = 's3cret-T0ken'

// Nobody touches the page: whatever its timers ask, 100 times as fast here, says so to the device.
async function alone(context, base) {
  const page = await context.newPage()
  await page.addInitScript(() => {
    const { setInterval, setTimeout } = window
    window.setInterval = (f, ms, ...rest) => setInterval(f, ms / 100, ...rest)
    window.setTimeout = (f, ms, ...rest) => setTimeout(f, ms >= 3000 ? ms / 100 : ms, ...rest)
  })
  let asked = []
  const note = r => { if (r.url().includes('/api/')) asked.push(r.url().slice(base.length)) }
  page.on('request', note)
  page.on('websocket', ws => asked.push(new URL(ws.url()).pathname + new URL(ws.url()).search))
  await page.goto(base)
  const icons = page.locator('.dock button:has(img[src^="/icons/"])')
  await icons.first().waitFor()
  for (const app of ['settings', 'files', 'notes', 'paint', 'terminal'])
    await page.locator(`.dock img[src="/icons/${app}.svg"]`).click()
  await page.locator('.win:has(.prefs) .pref-content:not([disabled]):not([hidden])').waitFor()
  // The screen has a window too, which asks again on its own while somebody else watches.
  await page.evaluate(async () => {
    const other = new WebSocket(`ws://${location.host}/api/screen`)
    await new Promise(done => { other.onmessage = done })
    ;(await import('/live.js')).watch(() => {})
  })
  await page.waitForTimeout(3000)
  assert.ok(asked.some(url => !url.includes('auto=1'))) // The first of each is somebody's.
  const before = asked
  asked = []
  await page.waitForTimeout(3000)
  assert.deepEqual([...new Set(asked.filter(url => !/[?&]auto=1$/.test(url)))], [])
  for (const path of ['/api/status?', '/api/files?path=%2Fnotes&', '/api/files?path=%2Fdrawings&', '/api/settings?'])
    assert.ok(asked.some(url => url.startsWith(path)), path)
  // A browser itself waits longer and longer between connections that fail.
  assert.ok([...before, ...asked].includes('/api/screen?auto=1'))
  await page.close()
}

async function test(browser, language, width, pictures) {
  const { TEXTS } = await import('../../../components/portal/text/load.mjs')
  const t = TEXTS[language]
  const proxy = spawn(process.env.PYTHON || 'python3',
    ['-BS', join(__dirname, 'net_proxy.py'), join(root, 'build/host/net_bridge'), language, 'air'], { stdio: ['ignore', 'pipe', 'inherit'] })
  try {
    const port = await new Promise((resolve, reject) => {
      proxy.stdout.once('data', data => resolve(String(data).trim()))
      proxy.once('exit', () => reject(Error('the bridge ended')))
    })
    const base = 'http://127.0.0.1:' + port
    const browserContext = await browser.newContext({ viewport: { width, height: 800 } })
    const page = await browserContext.newPage()
    page.setDefaultTimeout(20000)
    const errors = []
    page.on('pageerror', e => errors.push(String(e)))
    page.on('dialog', d => d.accept())
    const control = async (what, body = '') => (await fetch(base + '/test/' + what, { method: 'POST', body })).json()
    let shots = 0
    const look = name => pictures && page.screenshot({ path: join(pictures, `wifi-${engine}-${language}-${width}-${++shots}-${name}.png`) })
    await control('vault')

    // The pairing page says who can read along.
    await page.goto(base)
    await page.locator('.pair-form').waitFor()
    await page.getByText(t.airTitle, { exact: true }).waitFor()
    await page.getByText(t.airText, { exact: true }).waitFor()
    assert.equal(await page.getByText(t.homeTitle, { exact: true }).count(), 0)
    await look('pair')
    await page.locator('.pair-form input').first().click()
    await page.keyboard.type(await control('code'))
    if (await page.locator('.pair-form').count()) await page.keyboard.press('Enter').catch(() => {})

    // The networks are there, without a form to add one.
    await page.locator('.dock img[src="/icons/settings.svg"]').click()
    const win = page.locator('.win:has(.prefs)')
    await win.locator('.pref-content:not([disabled]):not([hidden])').waitFor()
    const tab = name => win.locator('.pref-tabs').getByRole('button', { name, exact: true })
    await tab(t.prefsTabs[2]).click()
    const nets = win.locator('.nets')
    await nets.getByText(t.e_cable, { exact: true }).waitFor()
    assert.equal(await nets.getByRole('button', { name: t.netsAdd, exact: true }).count(), 0)
    await look('networks')

    // An account can be looked at. What is typed there stays in the page.
    await tab(t.netAccounts).click()
    const panel = win.locator('.account-panel')
    await panel.getByText(t.e_cable, { exact: true }).waitFor()
    await panel.locator('.account-list button', { hasText: 'Shop' }).click()
    const input = name => panel.locator(`.account-form input[name=${name}]`)
    await input('server').fill('home.example.com')
    await input('token').fill(SECRET)
    await panel.getByRole('button', { name: t.accAgreeSave, exact: true }).click()
    await panel.locator('.account-status[data-error=true]', { hasText: t.e_cable }).waitFor()
    await look('account')
    // Not even past the page's own look at the form.
    assert.equal(await page.evaluate(async secret => {
      const { call } = await import('/service.js')
      const { post } = await import('/api.js')
      const words = []
      for (const [action, rest] of [['save', secret], ['key', '1 key\n' + secret], ['fill', 'x\n' + secret], ['agree', 'x\ntoken=' + secret], ['new', secret]])
        await call('shop', action, rest, () => true).catch(e => words.push(e.word))
      await post('/api/logout-none', {}).catch(() => {})
      return words.join()
    }, SECRET), 'cable,cable,cable,cable,cable')
    assert.equal(await control('sent', SECRET), false)
    assert.equal(await control('sent', 'GET /api/status'), true) // The frames are kept, so it could tell.

    // The folder of the vault shows the reason and no name.
    await win.locator('.wx').click()
    await page.locator('.dock img[src="/icons/files.svg"]').click()
    const files = page.locator('.win:has(.files-pane)')
    await files.locator('tr', { hasText: 'info.txt' }).locator('a[download]').waitFor({ state: 'attached' })
    await files.getByRole('button', { name: t.openFolder.replace('{name}', 'passwords'), exact: true }).click()
    await files.locator('.empty').getByText(t.e_cable, { exact: true }).waitFor()
    assert.equal(await files.locator('.crumb[aria-current=page]').textContent(), 'passwords')
    assert.equal(await files.locator('tbody tr').count(), 0)
    await look('vault')
    assert.equal(await control('seen', 'SV01'), false)
    assert.equal(await control('seen', 'vault.bin'), false)

    // The screen shows, and nothing there sends a key.
    await files.locator('.wx').click()
    await page.locator('.dock-item.wide button').click()
    const live = page.locator('.screen-pane')
    await live.locator('.live-state.on').getByText(t.screenAir, { exact: true }).waitFor()
    for (const name of ['kbdOff', 'screenPad'])
      assert.equal(await live.getByRole('button', { name: t[name], exact: true }).count(), 0)
    await look('live')
    await page.close()
    if (language === 'en' && width === 1280) await alone(browserContext, base)
    assert.deepEqual(errors, [])
    await browserContext.close()
  } finally {
    proxy.kill()
  }
}

(async () => {
  const browser = await playwright[engine].launch({ executablePath: process.env.CHROME_BIN || undefined })
  try {
    for (const language of ['en', 'pl', 'ru'])
      for (const width of [1280, 390]) await test(browser, language, width, process.argv[2])
    console.log('The page over Wi-Fi keeps passwords and keys back')
  } finally {
    await browser.close()
  }
})().catch(e => {
  console.error(e)
  process.exit(1)
})
