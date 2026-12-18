const { chromium } = require('playwright')
const assert = require('node:assert/strict')
const { pathToFileURL } = require('node:url')

async function test(browser, path) {
  const page = await browser.newPage()
  page.setDefaultTimeout(3000)
  const errors = [], sent = []
  page.on('pageerror', e => errors.push(e))
  const vpn = page.locator('sumi-vpn')
  const el = selector => vpn.locator(selector)
  const origin = 'http://127.0.0.1:39123'
  let fail = false
  await page.route('**/*', route => {
    const req = route.request()
    const url = new URL(req.url())
    if (url.protocol === 'file:') return route.continue()
    if (url.origin !== origin) return route.abort()
    if (url.pathname === '/') return route.fulfill({ path, contentType: 'text/html' })
    if (fail) return route.fulfill({ status: 503 })
    if (url.pathname === '/vpn/status') return route.fulfill({ json: {
      control: true, probe: true, token: 'fixture', profiles: [
        { id: 'tailscale', name: 'Tailscale', state: 'unknown', actions: ['open'] },
        { id: 'demo', name: 'Test <img>', state: 'connected', actions: ['disconnect'] }
      ]
    } })
    sent.push([url.pathname, req.headers()['x-vpn-token'], req.postDataJSON()])
    return route.fulfill({ json: { ok: true } })
  })
  await page.goto(pathToFileURL(path).href + '#vpn')
  await vpn.getByText('Tryb offline').waitFor()
  if (await page.locator('#desk').count()) {
    await page.locator('.title button').last().click()
    await page.locator('#desk [data-glyph=vpn]').click()
    await page.locator('.title button').last().click()
    await page.keyboard.press('Control+k')
    await page.fill('#query', 'tailscale')
    await page.keyboard.press('Enter')
    await vpn.waitFor()
    await page.locator('.title button').last().click()
    await page.locator('#dock [data-app=settings]').click()
    await page.locator('main a[href="http://sumi.local/"]').waitFor()
  }
  await page.goto(origin + '/#vpn')
  await vpn.getByText('Połączono').waitFor()
  assert.equal((await vpn.evaluate(e => e.shadowRoot.textContent)).includes('Test <img>'), false)
  await el('summary').click()
  await el('input').uncheck()
  assert.equal(await el('#subtitle').innerText(), 'Test <img>')
  await el('input').check()
  for (const [width, height] of [[1440,900],[320,520],[820,390],[390,844],[1200,750]]) {
    await page.setViewportSize({width,height})
    await el('summary').scrollIntoViewIfNeeded()
    assert(await vpn.evaluate(e => e.scrollWidth <= e.clientWidth))
  }
  await page.locator('.title button').nth(1).click()
  await el('#test').click()
  await vpn.getByText('Połączenie TLS działa.').waitFor()
  await el('#buttons button').click() // dismiss confirmation
  assert.deepEqual(sent, [['/vpn/probe','fixture',{}]])
  page.once('dialog', dialog => dialog.accept())
  await el('#buttons button').click()
  await vpn.getByText(/przyjęte/).waitFor()
  assert.deepEqual(sent[1], ['/vpn/action','fixture',{id:'demo',action:'disconnect'}])
  fail = true
  await el('#refresh').click()
  await vpn.getByText('Brak odczytu').waitFor()
  assert.deepEqual(errors, [])
  await page.close()
}

async function main() {
  const browser = await chromium.launch()
  try {
    for (const path of process.argv.slice(2)) await test(browser, path)
  } finally { await browser.close() }
}
main().catch(error => { console.error(error); process.exitCode = 1 })
