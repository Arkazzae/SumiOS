// The Store of the full Portal in a browser: what is installed, taking an app away, adding one from a
// file on the card and installing one from the catalogue, against the real HTTP code over the simulated
// cable (net_proxy.py). Everything stays on loopback, the catalogue too. Needs Playwright:
//
//     make build/host/net_bridge
//     node targets/s3/tests/store.test.cjs [folder for pictures]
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
    const press = name => win.locator('.shop-content').getByRole('button', { name, exact: true }).click()
    const state = text => win.locator('.shop-content', { hasText: text }).waitFor()
    const alert = text => win.locator('.shop-state [role=alert]', { hasText: text }).waitFor()
    const rows = () => win.locator('.shop-row strong').allInnerTexts()
    const dock = async icon => {
      await page.locator(`.dock img[src="/icons/${icon}.svg"]`).click()
    }
    let shots = 0
    async function fits(name) {
      if (pictures) await page.screenshot({ path: join(pictures, `store-${engine}-${language}-${width}-${++shots}-${name}.png`) })
      const wide = await win.evaluate(win => [...win.querySelectorAll('.shop *:not(.sr, .shop-row .quiet)')].filter(e => e.getClientRects().length &&
        (e.getBoundingClientRect().right > win.getBoundingClientRect().right + 0.5 ||
          (!['INPUT', 'SELECT', 'OPTION'].includes(e.tagName) && e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== 'inline')))
        .map(e => e.tagName + '.' + e.className + ' ' + e.textContent.slice(0, 40)))
      assert.deepEqual(wide, [], `${language} ${width} ${name}`)
    }
    // Back to the list, which a phone shows in place of the app.
    const list = async () => {
      const back = win.locator('.shop-back')
      if (await back.isVisible()) await back.click()
    }
    const open = async name => {
      await list()
      await win.locator('.shop-row', { hasText: name }).click()
    }
    const manage = async name => {
      await open(name)
      await press(w.shopManage + '…')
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
    assert.deepEqual(await win.locator('.shop-tabs [aria-pressed]:visible').allInnerTexts().then(all => all.length), 1)
    await win.locator('.shop-list', { hasText: w.shopOffline }).waitFor()
    await fits('list')
    await open('Weather')
    assert.equal(await win.getByRole('button', { name: w.shopRun, exact: true }).count(), 0)
    await fits('app')

    // An app without an account. Cancelling leaves it.
    await press(w.shopManage + '…')
    await state(w.shopDelete)
    await state(w.shopHave + ' · 1.0.0')
    assert.equal(await win.getByText(w.shopAccount).count(), 0)
    await fits('question')
    await press(w.cancel)
    await manage('Weather')
    await press(w.shopRemove)
    await state(w.shopDone)
    await fits('removed')
    await list()
    assert.deepEqual(await rows(), ['Mail', 'Nami', 'News', 'Shop'])

    // Adding from a file: checked first, then written, then only recognised.
    await put('/large.app', 'large')
    await put('/shop.app', 'shop')
    await put('/other.app', 'other')
    await ask('PUT', 'file?path=/broken.app', 'not an app')
    await ask('PUT', 'file?path=/notes.txt', 'no app')
    await install('large.app')
    await state(w.shopLocal)
    await state(w.shopVersion + ' 1.0.0 · large')
    await fits('new')
    await press(w.cancel)
    assert.deepEqual((await ask('GET', 'apps?offset=0')).apps.length, 4)
    await install('large.app')
    await press(w.shopInstall)
    await state(w.shopDone)
    await list()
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
    await state(w.shopHave + ' · 1.0.0')
    await fits('update')
    await press(w.shopUpdate)
    await state(w.shopDone)
    assert.equal(await agreed(), false)
    assert.equal((await ask('POST', 'service', 'shop\naccess')).state, 'changed')

    // Without the card an account would stay behind. With it, both go.
    await control('card')
    for (const name of ['News', 'Shop']) {
      await manage(name)
      await alert(w.shopNoCard)
      assert.equal(await win.getByRole('button', { name: w.shopRemove, exact: true }).count(), 0)
    }
    await fits('no-card')
    await control('card')
    await manage('Shop')
    await state(w.shopAccount)
    await fits('account')
    await press(w.shopRemove)
    await state(w.shopDone)
    assert.equal((await ask('GET', 'apps?accounts=1')).apps.some(a => a.id === 'shop'), false)
    await list()
    assert.deepEqual(await rows(), ['Large', 'Mail', 'Nami', 'News'])

    // The owner's own certificates stay, and are only mentioned when there are any.
    await put('/docker.app', 'docker')
    await install('docker.app')
    await press(w.shopInstall)
    await state(w.shopDone)
    await press(w.shopManage + '…')
    await state(w.shopDelete)
    assert.equal(await win.getByText(w.shopLeft).count(), 0)
    await press(w.cancel)
    await control('docker')
    await press(w.shopManage + '…')
    await state(w.shopLeft)
    await fits('certificates')
    await press(w.shopRemove)
    await state(w.shopDone)

    // From the catalogue, onto the card and into flash.
    await publish('shop', 'Shop', '1.1.0', 'W'.repeat(31))
    await publish('large', 'Large', '1.0.0')
    await control('list')
    await list()
    await win.getByRole('button', { name: w.shopRefresh, exact: true }).first().click()
    await win.locator('.shop-row', { hasText: 'Shop' }).waitFor()
    assert.deepEqual(await rows(), ['Large', 'Mail', 'Nami', 'News', 'Shop'])
    await open('Large')
    await state(w.shopOfficial + ' · ' + w.shopVersion + ' 1.0.0 · large')
    // The device alone knows Mail, and not who made it.
    await open('Mail')
    assert.equal(await win.getByText(w.shopOfficial).count(), 0)
    await open('Shop')
    await state('W'.repeat(31) + ' · ' + w.shopVersion + ' 1.1.0 · shop')
    await fits('catalogue')
    await press(w.shopInstall + '…')
    await state(w.shopSD)
    await fits('offer')
    await press(w.shopInstall)
    await state(w.shopDone)
    await fits('installed')
    assert.match((await ask('GET', 'files?path=/apps')).entries.map(e => e.name).join(' '), /^sumi-shop-[0-9a-f]{8}\.app$/)
    assert.equal((await ask('POST', 'service', 'shop\naccess')).state, 'new')
    // Stopped in the middle, there is nothing.
    await manage('Large')
    await press(w.shopRemove)
    await state(w.shopDone)
    await press(w.shopInstall + '…')
    await press(w.shopInstall)
    await win.locator('progress[value]:not([value="0"])').waitFor()
    await fits('transfer')
    await press(w.shopStop)
    await alert(w.shopUSBStopped)
    const { state: end, why } = await ask('GET', 'store')
    assert.deepEqual([end, why], ['failed', 'stopped'])
    assert.equal((await ask('GET', 'apps?offset=0')).apps.some(a => a.id === 'large'), false)

    // While an app is open on the device nothing is written, and the page says why. An app that opens
    // meanwhile ends the transfer.
    await manage('News')
    await state(w.shopDelete)
    await control('open')
    await press(w.shopRemove)
    await alert(w.e_app)
    await fits('app-open')
    await control('close')
    await open('Large')
    await press(w.shopInstall + '…')
    await press(w.shopInstall)
    await win.locator('progress[value]:not([value="0"])').waitFor()
    await control('open')
    await alert(w.e_app)
    assert.deepEqual(await ask('GET', 'store').then(s => [s.state, s.why]), ['failed', 'app'])
    await control('close')
    assert.equal((await ask('GET', 'apps?offset=0')).apps.some(a => a.id === 'large'), false)

    // The launcher has the same list, and no app opens from here.
    await dock('launcher')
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
    for (const language of ['en', 'pl', 'ru', 'es', 'fr', 'de']) for (const width of [1280, 360]) await test(browser, language, width, process.argv[2])
  } finally {
    await browser.close()
  }
}

main().catch(e => {
  console.error(e)
  process.exitCode = 1
})
