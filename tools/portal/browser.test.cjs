// Optional. Run with Node and Playwright installed, or point NODE_PATH at Playwright.
const { chromium } = require('playwright')
const assert = require('node:assert/strict')
const { mkdtempSync, rmSync } = require('node:fs')
const { tmpdir } = require('node:os')
const { join } = require('node:path')

async function test(browser, language, storeFlash) {
  const { createPortal } = await import('./mock.mjs')
  const card = mkdtempSync(join(tmpdir(), 'sumi-card-'))
  const portal = createPortal({ card, language, storeFlash, screen: process.env.PORTAL_TEST_APP || 'test' })
  await new Promise(resolve => portal.server.listen(0, '127.0.0.1', resolve))
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } })
  page.setDefaultTimeout(5000)
  const calls = [], errors = []
  page.on('pageerror', e => errors.push(e))
  page.on('request', r => {
    const { hostname, pathname } = new URL(r.url())
    assert.equal(hostname, '127.0.0.1')
    if (pathname.startsWith('/api/store')) calls.push(r.postData() ?? pathname)
  })
  const one = selector => page.locator(selector).first()
  const click = selector => one(selector).click()
  const wait = selector => one(selector).waitFor()
  const shot = async name => {
    if (process.env.PORTAL_SHOTS)
      await page.screenshot({ path: join(process.env.PORTAL_SHOTS, language + '-' + name + '.png') })
  }
  const store = 'button:has(img[src="/icons/store.svg"])'
  const settings = 'button:has(img[src="/icons/settings.svg"])'
  const search = text => one('.shop-search input').fill(text)
  const confirm = '.shop-actions button:last-child'
  const ready = '.shop-state > button.white'
  try {
    await page.goto('http://127.0.0.1:' + portal.server.address().port)
    await one('.digit').fill(portal.code)
    await wait(store)
    await wait('.pill .pill-part')
    assert.doesNotMatch(await one('.pill').innerText(), /USB/)
    if (process.env.PORTAL_TEST_APP)
      await page.waitForFunction(() => document.querySelector('.tile-screen .tile-head span').textContent.includes('·'),
        null, { timeout: 45000 })
    assert.deepEqual(calls, [])
    const catalogue = page.waitForResponse('**/api/store/catalog')
    await click(store)
    await wait('.shop-row')
    await shot('desktop')
    assert.equal(await one('.shop-pager span').textContent(), '1 / 13')
    const opened = calls.length
    await click('.shop-pager button:last-child')
    assert.equal(await one('.shop-pager span').textContent(), '2 / 13')
    await one('.shop-search select').selectOption({ index: 2 })
    const { apps } = await (await catalogue).json()
    await search(apps.at(-1).id)
    assert.equal(await page.locator('.shop-row').count(), 1)
    await click('.shop-row')
    assert.equal(calls.length, opened)
    console.log(language, opened, 'initial requests, 0 to page, sort, search and show details')
    await click(ready)
    await wait(confirm)
    assert.match(await one('.shop-state').innerText(), storeFlash ? /Internal storage/ : /microSD/)
    assert.doesNotMatch(await one('.shop-state').innerText(), /null/)
    await click('.shop-actions button')
    await wait(ready)
    assert.match(calls.at(-1), /^close /)
    await search('reader')
    await click(ready)
    await wait(confirm)
    await shot('confirm')
    await click(confirm)
    await wait('.shop-state progress')
    await click(settings)
    await wait('.pref-tabs')
    await click('.pref-tabs button:nth-child(2)')
    await wait('.shop-state progress')
    await shot('windows')
    await click(store)
    await wait(ready)
    assert.match(await one('.shop-state').innerText(), /Gotowe|Done/)
    await click(ready)
    await click('.shop-actions .danger')
    await wait(ready)
    assert.equal(await one('.shop-tabs button:nth-child(2) span').innerText(), '2')
    await search('calculator')
    await click(ready)
    await wait(confirm)
    assert.match(await one(confirm).innerText(), /Aktualizuj|Update/)
    await click(confirm)
    await wait('.shop-state progress')
    await click('.shop-state button')
    await wait('.shop-state [role=alert]')
    assert.match(await one('.shop-state').innerText(), /Przerwano|stopped/)
    await click('.shop-state button')
    await wait(ready)
    await click(ready)
    await click(confirm)
    await wait(ready)
    await click(ready)
    await wait('.shop-actions .danger')
    await click('.shop-actions button')
    await wait(ready)
    await search('')
    await one('.shop-search select').selectOption({ index: 0 })
    await click(settings)
    await click('.win:has(.prefs) .wx')
    await page.setViewportSize({ width: 375, height: 812 })
    await page.locator('.win:has(.shop)').evaluate(e => e.scrollIntoView({ block: 'center' }))
    await shot('mobile')
    await click('.shop-row')
    await click(ready)
    await wait(confirm)
    await shot('mobile-detail')
    assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth))
    await click('.shop-actions button')
    await click('.shop-back')
    await wait('.shop-row')
    await click('.win:has(.shop) .wx')
    await page.route('**/api/store/catalog', route => route.abort())
    await click(store)
    await wait('.shop-loading[role=alert]')
    assert.deepEqual(errors, [])
    console.log(language, 'install, remove, stop, update, independent window, mobile and offline passed')
  } finally {
    await page.close()
    await portal.close()
    rmSync(card, { recursive: true, force: true })
  }
}

async function testUSB(browser, language, storeFlash) {
  const { createPortal } = await import('./mock.mjs')
  const { readFileSync } = require('node:fs')
  const root = join(__dirname, '../..')
  const card = mkdtempSync(join(tmpdir(), 'sumi-usb-'))
  const portal = createPortal({ card, language, storeFlash, storeUSB: true })
  await new Promise(resolve => portal.server.listen(0, '127.0.0.1', resolve))
  const origin = 'http://sumi.local:' + portal.server.address().port
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } })
  page.setDefaultTimeout(7000)
  const upstream = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/'
  const index = JSON.parse(readFileSync(join(root, 'sumios.json')))
  const version = id => index.apps.find(a => a.id === id).versions[0]
  const files = new Map(['qr', 'calculator'].map(id => [upstream + version(id).file, readFileSync(join(root, version(id).file))]))
  const errors = [], external = [], writes = []
  page.on('pageerror', e => errors.push(e))
  const live = process.env.PORTAL_PUBLIC === '1' && language === 'pl'
  const headers = { 'Access-Control-Allow-Origin': '*' }
  let scenario = 'valid', attempts = 0, busy = true
  const delay = ms => new Promise(resolve => setTimeout(resolve, ms))
  const shot = async name => {
    if (process.env.PORTAL_USB_SHOTS)
      await page.screenshot({ path: join(process.env.PORTAL_USB_SHOTS, language + '-usb-' + name + '.png') })
  }
  await page.route('**/*', async route => {
    const r = route.request(), url = new URL(r.url())
    if (url.origin === origin) {
      if (url.pathname === '/api/store/package') {
        attempts++
        if (busy) {
          busy = false
          return route.fulfill({ status: 503, json: { error: 'busy' } })
        }
        await delay(scenario === 'stop' ? 350 : 90)
        writes.push({ offset: Number(url.searchParams.get('offset')), data: r.postDataBuffer() })
      }
      return route.continue()
    }
    external.push(r)
    if (r.url() === upstream + 'sumios.json') {
      if (live) return route.continue()
      // HEAD has advanced but the firmware only trusts the earlier Calculator.
      const newer = structuredClone(index)
      newer.apps.find(a => a.id === 'calculator').versions[0].version = '9.0.0'
      newer.apps.find(a => a.id === 'notes').versions[0].sha256 = 'f'.repeat(64)
      return route.fulfill({ headers, json: newer })
    }
    const original = files.get(r.url())
    if (!original) {
      errors.push('unexpected external request')
      return route.abort()
    }
    if (scenario === 'cancel') {
      await delay(800)
      return route.abort()
    }
    if (live && scenario === 'valid') return route.continue()
    const body = Buffer.from(original)
    if (scenario === 'bad') body[100] ^= 1
    return route.fulfill({ headers, body })
  })
  const one = selector => page.locator(selector).first()
  const click = selector => one(selector).click()
  const ready = '.shop-state > button.white', confirm = '.shop-actions button:last-child'
  const search = text => one('.shop-search input').fill(text)
  const problem = async re => {
    await one('.shop-state [role=alert]').waitFor()
    assert.match(await one('.shop-state').innerText(), re)
    await click('.shop-state button')
    await one(ready).waitFor()
  }
  try {
    await page.goto(origin)
    assert.equal(await page.evaluate(() => window.isSecureContext || !!window.crypto.subtle), false)
    await one('.digit').fill(portal.code)
    await click('button:has(img[src="/icons/store.svg"])')
    await one('.pill .pill-part:text-is("USB")').waitFor()
    assert.equal(await page.locator('.pill .pill-part').count(), 2) // USB and battery
    assert.deepEqual(await page.evaluate(async () => [
      (await (await fetch('/api/status')).json()).wifi,
      (await (await fetch('/api/settings')).json()).wifi,
    ]), [null, false])
    await search('qr')
    await click(ready)
    await one(confirm).waitFor()
    const label = await one('.shop-state').innerText()
    assert.match(label, /USB/)
    assert.match(label, storeFlash ? /Internal storage/ : /microSD/)
    assert(label.includes(version('qr').version))
    await shot('confirm')
    const response = page.waitForResponse(r => r.url() === upstream + version('qr').file, { timeout: 30000 })
    await click(confirm)
    assert.equal((await response).status(), 200)
    await one('progress[value]:not([value="0"])').waitFor()
    assert.match(await one('.shop-state').innerText(), /Przesyłam przez USB|Sending over USB/)
    await shot('transfer')
    await one(ready).waitFor()
    assert.match(await one('.shop-state').innerText(), /Gotowe|Done/)
    assert.equal(attempts, writes.length + 1)
    assert.deepEqual(Buffer.concat(writes.map(x => x.data)), files.get(upstream + version('qr').file))
    writes.forEach((v, i) => assert.equal(v.offset, i * 2048))
    assert.equal(external.length, 2)
    for (const r of external) {
      const h = await r.allHeaders()
      for (const k of ['authorization', 'cookie', 'referer']) assert(!(k in h))
    }
    console.log(language, live ? 'real GitHub' : 'repository', version('qr').file, writes.length, 'chunks verified')
    await click(ready)
    await click('.shop-actions .danger')
    await one(ready).waitFor()
    assert.equal(await one('.shop-tabs button:nth-child(2) span').innerText(), '2')
    const before = attempts
    scenario = 'cancel'
    await click(ready)
    await click(confirm)
    await click('.shop-state button')
    await problem(/Przerwano|stopped/)
    scenario = 'bad'
    await click(ready)
    await click(confirm)
    await problem(/zweryfikować|verify/)
    assert.equal(attempts, before)
    scenario = 'stop'
    await click(ready)
    await click(confirm)
    await one('progress[value]:not([value="0"])').waitFor()
    await click('.shop-state button')
    await problem(/Przerwano|stopped/)
    assert.equal(await one('.shop-tabs button:nth-child(2) span').innerText(), '2')
    scenario = 'update'
    await search('calculator')
    await click(ready)
    await one(confirm).waitFor()
    assert((await one('.shop-state').innerText()).includes(version('calculator').version))
    await click(confirm)
    await one(ready).waitFor()
    assert.match(await one('.shop-state').innerText(), /Gotowe|Done/)
    if (!live) {
      await search('notes')
      await click(ready)
      await problem(/nie rozpoznaje|does not recognise/)
    }
    assert.deepEqual(errors, [])
    console.log(language, 'USB removal, fetch cancellation, damaged package, transfer cancellation, update passed')
  } finally {
    await page.close()
    await portal.close()
    rmSync(card, { recursive: true, force: true })
  }
}

async function main() {
  // Exercise ordinary device HTTP without Web Crypto. All device traffic stays on loopback.
  const browser = await chromium.launch({ headless: true, args: ['--host-resolver-rules=MAP sumi.local 127.0.0.1'] })
  try {
    await testUSB(browser, 'pl', false)
    await testUSB(browser, 'en', true)
    await test(browser, 'pl', false)
    await test(browser, 'en', true)
  } finally { await browser.close() }
}
main().catch(e => { console.error(e); process.exitCode = 1 })
