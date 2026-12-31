// The Store of the full Portal in a browser: what is installed, taking an app away, adding one from a
// file on the card and installing one from the catalogue, against the real HTTP code over the simulated
// cable (net_proxy.py). Everything stays on loopback, the catalogue too. Needs Playwright:
//
//     make build/host/net_bridge
//     node targets/s3/tests/store.test.cjs [folder for pictures] [languages]
//
// BROWSER=webkit runs it in WebKit.
const playwright = require('playwright')
const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')
const { createHash } = require('node:crypto')
const { join } = require('node:path')

const root = join(__dirname, '..', '..', '..')
const engine = process.env.BROWSER || 'chromium'
const upstream = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/'

async function test(browser, language, width, pictures) {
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
    const page = await browser.newPage({ viewport: { width, height: 800 } })
    page.setDefaultTimeout(20000)
    const errors = []
    page.on('pageerror', e => errors.push(String(e)))
    const control = async (what, body = '') => (await fetch(base + '/test/' + what, { method: 'POST', body })).json()
    // The catalogue is there from the last part on.
    const published = new Map()
    const publish = async (id, name, version, author) => {
      const body = Buffer.from(await control('package', id), 'base64')
      const file = `store/${id}/${version}.app`, sha256 = createHash('sha256').update(body).digest('hex')
      published.set(file, { body })
      const { json } = published.get('sumios.json') ?? { json: { format: 1, apps: [] } }
      json.apps.push({ id, name, summary: '', author, versions: [{ version, api: 4, size: body.length, file, sha256 }] })
      published.set('sumios.json', { json })
    }
    await page.route(url => url.origin !== base, route => {
      const url = route.request().url(), answer = url.startsWith(upstream) && published.get(url.slice(upstream.length))
      if (url === upstream + 'apps/showcase.json') return route.fulfill({ status: 404 }) // There are no pictures then.
      if (!url.startsWith(upstream) || (published.size && !answer)) errors.push(url)
      return answer ? route.fulfill({ headers: { 'Access-Control-Allow-Origin': '*' }, ...answer }) : route.abort()
    })
    // A request of the page itself, with its session.
    const ask = (method, path, body) => page.evaluate(async ([method, path, body]) => {
      const bytes = body?.base64 ? Uint8Array.from(atob(body.base64), c => c.charCodeAt(0)) : body
      const r = await fetch('/api/' + path, { method, body: bytes })
      if (!r.ok) throw Error(path + ' ' + r.status)
      return r.headers.get('Content-Type').includes('json') ? r.json() : r.text()
    }, [method, path, body])
    const put = async (path, name) => ask('PUT', 'file?path=' + path, { base64: await control('package', name) })
    const win = page.locator('.win:has(.shop)'), files = page.locator('.win:has(.files-pane)')
    // A text of the page, with something in the place of each placeholder.
    const like = text => RegExp(text.replace(/[.*+?^$()|[\]\\]/g, '\\$&').replace(/\{\w+\}/g, '.+'))
    const press = name => win.locator('.shop-main').getByRole('button', { name, exact: true }).click()
    const state = text => win.locator('.shop-main', { hasText: like(text) }).waitFor()
    const alert = text => win.locator('.shop-note[role=alert]', { hasText: like(text) }).waitFor()
    const said = (text, name = '') => win.locator('.shop-toast:not([hidden])', { hasText: like(text.replace('{name}', name)) }).waitFor()
    const rows = () => win.locator('.shop-row strong').allInnerTexts()
    const go = page => win.locator(`[data-key="nav-${page}"]`).click()
    const dialog = win.locator('.shop-ask')
    // Asks to take the app away, from the list of what is installed.
    const take = async id => {
      await go('mine')
      await win.locator(`[data-key="rm-${id}"]:enabled`).click()
    }
    const agree = () => dialog.locator('.danger').click()
    const refuse = async () => {
      await dialog.getByRole('button', { name: w.cancel, exact: true }).click()
      await dialog.waitFor({ state: 'detached' })
    }
    const dock = async icon => {
      await page.locator(`.dock [data-shortcut=${icon}]`).click()
    }
    let shots = 0
    async function fits(name) {
      if (pictures) await page.screenshot({ path: join(pictures, `store-${engine}-${language}-${width}-${++shots}-${name}.png`) })
      const wide = await win.evaluate(win => [...win.querySelectorAll('.shop *:not(.shop-nav, .shop-nav *, .shop-notice span)')].filter(e => e.getClientRects().length &&
        (e.getBoundingClientRect().right > (e.closest('.shop-ask') ? innerWidth : win.getBoundingClientRect().right) + 0.5 ||
          (!['INPUT', 'SELECT', 'OPTION'].includes(e.tagName) && e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== 'inline')))
        .map(e => e.tagName + '.' + e.className + ' ' + e.textContent.slice(0, 40)))
      assert.deepEqual(wide, [], `${language} ${width} ${name}`)
    }
    const open = async (page, name) => {
      await go(page)
      await win.locator('.shop-open', { hasText: name }).click()
      await win.locator('.shop-head h2', { hasText: name }).waitFor()
    }
    // The menu of a file in Files. The search leaves its row alone, as a menu closes when the list scrolls.
    const item = name => page.getByRole('menuitem', { name, exact: true })
    async function menu(name) {
      if (!await page.locator('.win.active:has(.files-pane)').count()) await dock('files')
      await files.getByRole('button', { name: w.prefsReload, exact: true }).click()
      await files.locator('.file-toolbar:not([inert])').waitFor()
      await files.locator('input[type=search]').fill(name)
      await files.getByRole('button', { name: w.fileActions.replace('{name}', name), exact: true }).click()
    }
    async function install(name) {
      await menu(name)
      await item(w.shopInstall + '…').click()
    }

    await page.goto(base)
    await page.locator('.pair-form').waitFor()
    await page.locator('.pair-form input').first().click()
    await page.keyboard.type(await control('code'))
    if (await page.locator('.pair-form').count()) await page.keyboard.press('Enter').catch(() => {})
    await page.locator('.clock').waitFor()

    // What is on the device, on a computer without the internet.
    await dock('store')
    await win.locator('.shop-row').first().waitFor()
    assert.deepEqual(await rows(), ['Mail', 'Nami', 'News', 'Shop', 'Weather'])
    assert.equal(await win.locator('.shop-nav button').count(), 1)
    await win.locator('.shop-notice[role=alert]', { hasText: w.shopOffline }).waitFor()
    await fits('list')
    await open('mine', 'Weather')
    await state(w.shopVersion + '1.0.0')
    assert.equal(await win.locator('.shop-act').count(), 0) // No app opens from here.
    await fits('app')

    // An app without an account. Cancelling leaves it.
    await take('weather-of-15ch')
    await dialog.getByText(like(w.shopDelete)).waitFor()
    assert(!(await dialog.innerText()).includes(w.shopAccount))
    await fits('question')
    await refuse()
    assert.equal((await rows()).length, 5)
    await take('weather-of-15ch')
    await agree()
    await said(w.shopRemoved, 'Weather')
    await fits('removed')
    assert.deepEqual(await rows(), ['Mail', 'Nami', 'News', 'Shop'])

    // Adding from a file: checked first, then written, then only recognised.
    await put('/large.app', 'large')
    await put('/shop.app', 'shop')
    await put('/other.app', 'other')
    await ask('PUT', 'file?path=/broken.app', 'not an app')
    await ask('PUT', 'file?path=/notes.txt', 'no app')
    await install('large.app')
    await state(w.shopLocal)
    await state(w.shopVersion + ' 1.0.0, large')
    await fits('new')
    await press(w.cancel)
    assert.deepEqual((await ask('GET', 'apps?offset=0')).apps.length, 4)
    await install('large.app')
    await press(w.shopInstall)
    await said(w.shopReady, 'Large')
    await win.locator('.shop-have').waitFor()
    await go('mine')
    assert.deepEqual(await rows(), ['Large', 'Mail', 'Nami', 'News', 'Shop'])
    await install('large.app')
    await state(w.shopInstalled)
    await install('broken.app')
    await alert(w.shopDamaged)
    await fits('damaged')
    await install('other.app')
    await alert(w.shopUnknown)
    await fits('unknown')
    await menu('notes.txt')
    await item(w.menuDownload).waitFor()
    assert.equal(await item(w.shopInstall + '…').count(), 0)
    await page.keyboard.press('Escape')

    // An update with other servers keeps the account, and nobody agrees for the owner.
    const { digest } = await ask('POST', 'service', 'shop\naccess')
    await ask('POST', 'service', `shop\nagree\n${digest}\nserver=home.example.com\ntoken=t`)
    const agreed = async () => (await ask('GET', 'apps?accounts=1')).apps.find(a => a.id === 'shop').agreed
    assert.equal(await agreed(), true)
    await install('shop.app')
    await state(w.shopHave + '1.0.0')
    await fits('update')
    await press(w.shopUpdate)
    await said(w.shopReady, 'Shop')
    assert.equal(await agreed(), false)
    assert.equal((await ask('POST', 'service', 'shop\naccess')).state, 'changed')

    // Without the card an account would stay behind. With it, both go.
    await control('card')
    for (const id of ['news', 'shop']) {
      await take(id)
      await said(w.shopNoCard)
      assert.equal(await dialog.count(), 0)
    }
    await fits('no-card')
    await control('card')
    await take('shop')
    await dialog.getByText(w.shopAccount).waitFor()
    await fits('account')
    await agree()
    await said(w.shopRemoved, 'Shop')
    assert.equal((await ask('GET', 'apps?accounts=1')).apps.some(a => a.id === 'shop'), false)
    assert.deepEqual(await rows(), ['Large', 'Mail', 'Nami', 'News'])

    // The owner's own certificates stay, and are only mentioned when there are any.
    await put('/docker.app', 'docker')
    await install('docker.app')
    await press(w.shopInstall)
    await said(w.shopReady, 'Docker')
    await take('docker')
    await dialog.waitFor()
    assert(!(await dialog.innerText()).includes(w.shopLeft))
    await refuse()
    await control('docker')
    await take('docker')
    await dialog.getByText(w.shopLeft).waitFor()
    await fits('certificates')
    await agree()
    await said(w.shopRemoved, 'Docker')

    // From the catalogue, onto the card and into flash. It has no categories and nothing featured, as
    // one from before them.
    await publish('shop', 'Shop', '1.1.0', 'W'.repeat(31))
    await publish('large', 'Large', '1.0.0')
    await control('list')
    await win.locator('.shop-find .ib').click()
    await win.locator('[data-key="nav-all"]').waitFor()
    assert.equal(await win.locator('.shop-nav button').count(), 3)
    await go('all')
    assert.deepEqual(await rows(), ['Large', 'Mail', 'Nami', 'News', 'Shop'])
    await fits('all')
    await open('all', 'Large')
    await state(w.shopOfficial)
    await state(w.shopVersion + '1.0.0')
    // The device alone knows Mail, and not who made it.
    await open('all', 'Mail')
    assert.equal(await win.getByText(w.shopOfficial).count(), 0)
    await open('all', 'Shop')
    await state(w.shopBy.replace('{name}', 'W'.repeat(31)))
    await fits('catalogue')
    await win.locator('.shop-act.big').click()
    await said(w.shopReady, 'Shop')
    await fits('installed')
    assert.match((await ask('GET', 'files?path=/apps')).entries.map(e => e.name).join(' '), /^sumi-shop-[0-9a-f]{8}\.app$/)
    assert.equal((await ask('POST', 'service', 'shop\naccess')).state, 'new')
    // Stopped in the middle, there is nothing.
    await take('large')
    await agree()
    await said(w.shopRemoved, 'Large')
    await open('all', 'Large')
    const travels = () => page.waitForFunction(() => parseInt(document.querySelector('.shop-act i')?.style.width) > 0)
    await win.locator('.shop-act.big').click()
    await travels()
    await fits('transfer')
    await win.locator('[data-key="halt"]').click()
    await said(w.shopEnded, 'Large')
    const { state: end, why } = await ask('GET', 'store')
    assert.deepEqual([end, why], ['failed', 'stopped'])
    assert.equal((await ask('GET', 'apps?offset=0')).apps.some(a => a.id === 'large'), false)

    // While an app is open on the device nothing is written, and the page says why. An app that opens
    // meanwhile ends the transfer.
    await take('news')
    await dialog.waitFor()
    await control('open')
    await agree()
    await said(w.e_app)
    await fits('app-open')
    await control('close')
    await open('all', 'Large')
    await win.locator('.shop-act.big').click()
    await travels()
    await control('open')
    await alert(w.e_app)
    await fits('failed')
    assert.deepEqual(await ask('GET', 'store').then(s => [s.state, s.why]), ['failed', 'app'])
    await control('close')
    assert.equal((await ask('GET', 'apps?offset=0')).apps.some(a => a.id === 'large'), false)

    // The launcher has the same list, and no app opens from here.
    await dock('launcher')
    await page.locator('.launcher').getByRole('button', { name: w.launcherDevice, exact: true }).click()
    await page.locator('.launcher .app-tile[data-device=news]').click()
    await page.locator('.launcher-status', { hasText: w.launcherPortal }).waitFor()
    if (pictures) await page.screenshot({ path: join(pictures, `store-${engine}-${language}-${width}-${++shots}-launcher.png`) })
    assert.equal(await page.locator('.launcher-message button:visible').count(), 0)

    assert.deepEqual(errors, [])
    console.log('ok', engine, language, width)
    await page.close()
  } finally {
    proxy.kill()
  }
}

async function main() {
  const browser = await playwright[engine].launch({ executablePath: process.env.CHROME_BIN })
  try {
    const languages = process.argv[3] ? process.argv.slice(3) : ['en', 'pl', 'ru', 'es', 'fr', 'de']
    for (const language of languages) for (const width of [1280, 360]) await test(browser, language, width, process.argv[2])
  } finally {
    await browser.close()
  }
}

main().catch(e => {
  console.error(e)
  process.exitCode = 1
})
