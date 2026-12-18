// NODE_PATH may point to a separate Playwright installation.
const { chromium } = require('playwright')
const assert = require('node:assert/strict')
const http = require('node:http')
const fs = require('node:fs')

async function test(browser, url, desktop) {
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } })
  page.setDefaultTimeout(3000)
  const errors = [], sent = []
  page.on('pageerror', e => errors.push(e))
  let mode = 'ok', release
  await page.route('**/*', route => {
    const req = route.request()
    if (new URL(req.url()).origin === new URL(url).origin) return route.continue()
    if (req.method() !== 'POST') return route.abort()
    sent.push({ url: req.url(), headers: req.headers(), ...req.postDataJSON() })
    if (mode === 'fail') return route.fulfill({ status: 401, body: 'private error text' })
    if (mode === 'wait') return new Promise(resolve => { release = () => resolve(route.abort().catch(() => {})) })
    return route.fulfill({ contentType: 'text/event-stream',
      body: 'data: {"choices":[{"delta":{"content":"Żółć <img>"}}]}\r\n\r\ndata: [DONE]\n\n' })
  })
  await page.goto(url)
  const el = selector => page.locator('sumi-chat').locator(selector)
  const click = selector => el(selector).click()
  const send = async text => {
    await el('textarea').fill(text)
    await el('textarea').press('Enter')
  }
  await el('#welcome').waitFor()
  if (desktop) {
    await page.locator('.win [aria-label="Zamknij"]').click()
    await page.locator('#dock [data-app=chat]').click()
  }
  assert.equal(sent.length, 0)
  for (const [id, domain] of Object.entries({
    gpt: 'api.openai.com', google: 'generativelanguage.googleapis.com',
    anthropic: 'api.anthropic.com', ollama: '127.0.0.1', custom: 'provider.invalid'
  })) {
    if (id === 'gpt') await click('#prefs')
    else await el('#model').selectOption(id)
    assert.equal(await el('#rows b').count(), 0)
    if (id === 'custom') {
      await el('#address').fill('https://provider.invalid/v1/chat/completions')
      await el('#name').fill('test-model')
    }
    if (id !== 'ollama') {
      assert.equal(await el('#address').evaluate(e => e.readOnly), id !== 'custom')
      await el('#secret').fill('credential-' + id)
      await click('#save')
    }
    await send('Pierwsze pytanie ' + id)
    await el('.copy').waitFor()
    assert.equal(await el('.assistant').textContent(), 'Żółć <img>')
    assert.equal(await el('.assistant img').count(), 0)
    const request = sent.at(-1)
    assert.equal(new URL(request.url).hostname, domain)
    assert.equal(request.headers.authorization, id === 'ollama' ? undefined : 'Bearer credential-' + id)
    assert.equal(request.messages.length, 1)
    assert.equal(request.stream, true)
  }
  await click('#prefs')
  await el('#name').fill('other-model')
  await click('#save')
  assert.equal(await el('#rows b').count(), 0)
  await click('#prefs')
  await el('#name').fill('test-model')
  await click('#save')
  await click('#rows b')
  mode = 'fail'
  await send('Drugie pytanie')
  await el('#retry').waitFor()
  assert.equal(sent.at(-1).messages.length, 3)
  assert.doesNotMatch(await el('#notice').textContent(), /private error/)
  mode = 'ok'
  await click('#retry')
  await el('.copy').nth(1).waitFor()
  mode = 'wait'
  await send('Przerwij')
  await el('[aria-label="Zatrzymaj"]').waitFor()
  await click('#send')
  await el('#retry').waitFor()
  assert.match(await el('#notice').textContent(), /Zatrzymano/)
  release()
  mode = 'ok'
  await click('#prefs')
  await el('#address').fill('https://changed.invalid/v1/chat/completions')
  assert.equal(await el('#secret').inputValue(), '')
  await click('#theme')
  await click('#save')
  await send('Nowe pytanie')
  await el('.copy').waitFor()
  assert.equal(sent.at(-1).headers.authorization, undefined)
  assert.equal(sent.at(-1).messages.length, 1)
  assert.doesNotMatch(await page.evaluate(() => JSON.stringify(localStorage)), /credential-/)
  await page.reload()
  await el('#rows b').waitFor()
  await page.setViewportSize({ width: 375, height: 760 })
  await click('#list')
  await click('#rows b')
  await el('.assistant').waitFor()
  await click('#list')
  page.once('dialog', dialog => dialog.accept())
  await click('#rows [title="Usuń rozmowę"]')
  await el('#welcome').waitFor()
  await el('#model').selectOption('gpt')
  assert.equal(await el('#secret').inputValue(), '')
  for (const broken of ['{', '{"provider":{},"profiles":{"gpt":{"model":[]}},"chats":[null,{}]}']) {
    await page.evaluate(raw => localStorage.setItem('sumi.chat.v1', raw), broken)
    await page.reload()
    await el('#welcome').waitFor()
    assert.equal(await el('#rows b').count(), 0)
  }
  assert.deepEqual(errors, [])
  await page.close()
}

async function main() {
  const server = http.createServer((req, res) => {
    const file = req.url === '/' ? '/index.html' : req.url
    if (!['/index.html', '/chat.mjs', '/transport.mjs'].includes(file)) return res.writeHead(404).end()
    res.setHeader('content-type', file.endsWith('html') ? 'text/html' : 'text/javascript')
    res.end(fs.readFileSync(__dirname + file))
  })
  const browser = await chromium.launch()
  try {
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve))
    await test(browser, 'http://127.0.0.1:' + server.address().port, false)
    if (process.argv[2]) await test(browser, process.argv[2], true)
    console.log('Chat browser checks passed')
  } finally {
    server.close()
    await browser.close()
  }
}
main().catch(error => { console.error(error); process.exitCode = 1 })
