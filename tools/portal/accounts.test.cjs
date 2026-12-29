// Browser checks of the accounts of apps, Docker's key files, SSH's login keys and the Wi-Fi networks in Settings,
// against the mock, which keeps them as the device does. In every language, on a desktop and on two
// phones. The phone of 360 px goes through the networks and one account with the keyboard alone.
//
//   node tools/portal/accounts.test.cjs     (PORTAL_SHOTS=folder saves screenshots, BROWSER=webkit)
const playwright = require('playwright')
const assert = require('node:assert/strict')
const { mkdtempSync, rmSync } = require('node:fs')
const { tmpdir } = require('node:os')
const { join } = require('node:path')

const engine = playwright[process.env.BROWSER || 'chromium']
const pem = what => ({ name: what.toLowerCase().replace(/ /g, '-') + '.pem', mimeType: 'application/x-pem-file',
  buffer: Buffer.from(`-----BEGIN ${what}-----\nAAAA\n-----END ${what}-----\n`) })
// A key file of OpenSSH, as far as the mock reads one.
const openssh = (type, cipher = 'none') => ({ name: 'id_test', mimeType: 'application/octet-stream', buffer: Buffer.from(
  '-----BEGIN OPENSSH PRIVATE KEY-----\n' + Buffer.from(`openssh-key-v1\0 ${cipher} ${type} secret-half`).toString('base64') + '\n-----END OPENSSH PRIVATE KEY-----\n') })
const pin = 'SHA256:' + 'a'.repeat(43)
// What is typed for each service. The first name is what the list says afterwards.
const FORMS = {
  ftp: { name: 'Pracownia', host: 'ftp.example.test', user: 'ola', password: 'secret-1' },
  github: { name: 'Projekt', repo: 'ola/projekt', token: 'secret-2' },
  mail: { user: 'ola@example.test', password: 'secret-3', host: 'imap.example.test' },
  nami: { name: 'Muzyka', url: 'https://music.example.test', user: 'ola', password: 'secret-4' },
  news: { name: 'Rowery', url: 'https://example.test/feed.xml' },
  ssh: { name: 'Serwer', host: 'mini.example.test', user: 'ola', password: 'secret-5', pin },
}

async function test(browser, language, width) {
  const { createPortal } = await import('./mock.mjs')
  const { TEXTS } = await import('../../components/portal/text/load.mjs')
  const T = TEXTS[language], card = mkdtempSync(join(tmpdir(), 'sumi-accounts-'))
  const portal = createPortal({ card: join(card, 'card'), language, networks: ['Dom', 'Biuro'] })
  await new Promise(done => portal.server.listen(0, '127.0.0.1', done))
  const base = 'http://127.0.0.1:' + portal.server.address().port, phone = width < 700
  const context = await browser.newContext({ viewport: { width, height: phone ? 844 : 800 }, reducedMotion: 'reduce', baseURL: base })
  const page = await context.newPage()
  page.setDefaultTimeout(8000)
  const errors = [], asked = []
  let agree = true
  page.on('pageerror', e => errors.push(String(e)))
  page.on('dialog', d => { asked.push(d.message()); return agree ? d.accept() : d.dismiss() })
  const get = (css, options) => page.locator(css, options), key = name => page.keyboard.press(name)
  const button = (name, root = get('.prefs')) => root.getByRole('button', { name, exact: true })
  const fill = (key, values) => t => t.replace('{' + key + '}', values)
  const field = name => get(`.acc-form [name=${name}]`)

  // Nothing is wider than its place, and no text is cut.
  async function look(name) {
    const wide = await page.evaluate(() => [...document.querySelectorAll('.prefs, .prefs *'), document.documentElement]
      .filter(e => e.clientWidth && !e.closest('svg') && !['INPUT', 'SELECT'].includes(e.tagName) && getComputedStyle(e).display !== 'inline' &&
        e.scrollWidth > e.clientWidth + 1).map(e => `${e.tagName}.${e.className} ${e.textContent.slice(0, 40)}`))
    assert.deepEqual(wide, [], `${language} ${width} ${name}`)
    if (process.env.PORTAL_SHOTS)
      await page.screenshot({ path: join(process.env.PORTAL_SHOTS, `${language}-${width}-${name}.png`), fullPage: true, animations: 'disabled' })
  }
  // Goes to an element with Tab alone. It has to be visible there and to show the focus.
  async function tab(target, most = 60) {
    for (let i = 0; i < most; i++) {
      if (await target.evaluate(e => e === document.activeElement)) {
        const seen = await target.evaluate(e => {
          const style = getComputedStyle(e), r = e.getBoundingClientRect()
          return { ring: style.outlineStyle !== 'none' && parseFloat(style.outlineWidth) > 0, there: r.width > 0 && r.bottom > 0 && r.top < innerHeight }
        })
        assert.deepEqual(seen, { ring: true, there: true }, await target.evaluate(e => e.outerHTML.slice(0, 90)))
        return
      }
      // Safari's Tab alone leaves the buttons out.
      await key(engine.name() === 'webkit' ? 'Alt+Tab' : 'Tab')
    }
    assert.fail('Tab does not reach ' + target)
  }
  const back = async () => { await button(T.accBack).click(); await get('.account-list').waitFor() }
  const openApp = async id => { await get(`.account-list [data-app=${id}]`).click(); await get('.acc-form').waitFor() }
  const state = id => get(`.account-list [data-app=${id}] .account-state`).innerText()

  async function networks(byKeys) {
    const names = () => get('.nets > .pref-group strong').allTextContents()
    const row = name => get('.nets .pref-row').filter({ hasText: name })
    const press = async target => { if (byKeys) { await tab(target); await key('Enter') } else await target.click() }
    const type = async (name, text) => { const input = get(`.nets [name=${name}]`); if (byKeys) { await tab(input); await page.keyboard.type(text) } else await input.fill(text) }
    await press(button(T.prefsTabs[2], get('.pref-tabs')))
    await row('Dom').waitFor()
    assert.deepEqual(await names(), ['Dom', 'Biuro'])
    await look('networks')
    await press(button(T.netsAdd))
    assert.equal(await get('.nets [name=ssid]').evaluate(e => e === document.activeElement), true)
    await type('ssid', 'Kawiarnia pod dębem')
    await type('key', 'short')
    await key('Enter')
    await get('.nets').getByText(T.netsKeyBad).waitFor()
    await look('networks-wrong')
    await get('.nets [name=key]').fill('')
    await type('key', 'long-enough')
    await key('Enter')
    await row('Kawiarnia').waitFor()
    assert.deepEqual(await names(), ['Dom', 'Biuro', 'Kawiarnia pod dębem'])
    assert(!(await page.content()).includes('long-enough'))
    const forget = button(fill('name', 'Biuro')(T.netsForgetA))
    agree = false
    await press(forget)
    assert.equal(asked.pop(), fill('name', 'Biuro')(T.netsForgetAsk))
    assert.equal((await names()).length, 3)
    agree = true
    await press(forget)
    await row('Biuro').waitFor({ state: 'detached' })
    asked.pop()
  }

  async function accounts(byKeys) {
    await button(T.netAccounts, get('.pref-tabs')).click()
    await get('.account-list [data-app=docker]').waitFor()
    assert.equal(await get('.account-list button').count(), 7)
    for (const text of await get('.account-list .account-state').allTextContents()) assert.equal(text, T.accNo)
    await look('accounts')
    for (const [id, values] of Object.entries(FORMS)) {
      const keys = byKeys && id === 'ftp'
      if (keys) {
        await tab(get(`.account-list [data-app=${id}]`))
        await key('Enter')
        await get('.acc-form').waitFor()
      } else await openApp(id)
      await look('form-' + id)
      for (const [name, text] of Object.entries(values)) {
        if (keys) { await tab(field(name)); await page.keyboard.type(text) } else await field(name).fill(text)
      }
      await key('Enter')
      await get('.account-list').waitFor()
      assert.equal(await state(id), values.name ?? values.user)
      await openApp(id)
      for (const [name, text] of Object.entries(values)) {
        const secret = ['password', 'token'].includes(name)
        assert.equal(await field(name).inputValue(), secret ? '' : text, id + ' ' + name)
        if (secret) assert.deepEqual([await field(name).getAttribute('type'), await field(name).getAttribute('placeholder')], ['password', T.accSaved])
      }
      await back()
    }
    for (const { password, token } of Object.values(FORMS)) for (const secret of [password, token])
      if (secret) assert(!(await page.content()).includes(secret))
    // Another server needs the password again, and a new name does not.
    await openApp('ftp')
    await field('host').fill('other.example.test')
    assert.equal(await field('password').evaluate(e => e.required), true)
    agree = false
    await button(T.accBack).click()
    assert.equal(asked.pop(), T.keyDiscard)
    assert(await get('.acc-form').isVisible())
    await field('host').fill(FORMS.ftp.host)
    await field('name').fill('Inna')
    agree = true
    await key('Enter')
    await get('.account-list').waitFor()
    assert.equal(await state('ftp'), 'Inna')
    // The only profile goes, after a question.
    await openApp('ftp')
    await button(T.netRemove).click()
    await get('.acc-form .panel-foot button', { hasText: T.netRemove }).waitFor({ state: 'hidden' })
    assert.equal(asked.pop(), fill('name', 'Inna')(T.accRemoveAsk))
    await back()
    assert.equal(await state('ftp'), T.accNo)
  }

  async function docker() {
    const profile = n => get('.acc-profile').nth(n), file = (n, kind) => profile(n).locator('input[type=file]').nth(kind)
    const line = (n, kind) => profile(n).getByRole('group', { name: T.pemKinds[kind], exact: true })
    const says = (n, kind, text) => line(n, kind).getByText(text, { exact: true }).waitFor()
    const wrong = text => get('.account-status').getByText(text).waitFor()
    await openApp('docker')
    await field('name').fill('Dom')
    await field('host').fill('nas.example.test')
    // A file for a profile that is not there yet waits for it.
    await file(0, 0).setInputFiles(pem('CERTIFICATE'))
    await says(0, 0, fill('name', 'certificate.pem')(T.pemPicked))
    await get('.acc-form [type=submit]').click()
    await get('.account-list').waitFor()
    assert.equal(await state('docker'), 'Dom')
    await openApp('docker')
    await says(0, 0, T.pemSaved)
    await says(0, 1, T.pemNone)
    await file(0, 2).setInputFiles(pem('ENCRYPTED PRIVATE KEY'))
    await wrong(fill('name', 'encrypted-private-key.pem')(T.pemLocked))
    await file(0, 2).setInputFiles(pem('CERTIFICATE'))
    await wrong(fill('name', 'certificate.pem')(T.pemNoKey))
    await file(0, 1).setInputFiles(pem('RSA PRIVATE KEY'))
    await wrong(fill('name', 'rsa-private-key.pem')(T.pemNoCert))
    await file(0, 1).setInputFiles({ ...pem('CERTIFICATE'), buffer: Buffer.alloc(3072, 65) })
    await wrong(fill('name', 'certificate.pem')(T.pemLong))
    await file(0, 2).setInputFiles(pem('RSA PRIVATE KEY'))
    await says(0, 2, T.pemSaved)
    await button(T.netAdd).click()
    await profile(1).locator('[name=name]').fill('Biuro')
    await profile(1).locator('[name=host]').fill('10.0.0.9')
    await file(1, 1).setInputFiles(pem('CERTIFICATE'))
    await look('docker')
    await get('.acc-form [type=submit]').click()
    await get('.account-list').waitFor()
    assert.equal(await state('docker'), (T.accProfiles.few ?? T.accProfiles.other).replace('{n}', 2))
    // The first profile goes with its files, and the second one keeps its own and what is typed.
    await openApp('docker')
    await profile(1).locator('[name=port]').fill('2377')
    await profile(0).locator('.acc-head button').click()
    await profile(1).waitFor({ state: 'detached' })
    assert.equal(asked.pop(), fill('name', 'Dom')(T.pemDropAsk))
    assert.deepEqual([await field('name').inputValue(), await field('port').inputValue()], ['Biuro', '2377'])
    await get('.acc-form [type=submit]').click()
    await get('.account-list').waitFor()
    await openApp('docker')
    await says(0, 0, T.pemNone)
    await says(0, 1, T.pemSaved)
    await says(0, 2, T.pemNone)
    await button(fill('name', T.pemKinds[1])(T.pemDrop)).click()
    await says(0, 1, T.pemNone)
    assert.equal(asked.pop(), fill('name', T.pemKinds[1])(T.pemAsk))
    await back()
  }

  async function ssh() {
    const profile = n => get('.acc-profile').nth(n), named = (n, name) => profile(n).locator(`[name=${name}]`)
    const press = (n, name) => button(name, profile(n)).click(), line = n => profile(n).locator('.key-line')
    const save = async () => { await get('.acc-form [type=submit]').click(); await get('.account-list').waitFor() }
    const LINE = /^ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI[A-Za-z0-9+/]{43} cardputer$/
    // The host from before has a password. With a key it can go.
    await openApp('ssh')
    const clear = () => profile(0).getByRole('switch', { name: fill('name', T.netField_password)(T.netClear) })
    assert.deepEqual([await line(0).isVisible(), await clear().isDisabled()], [false, true])
    await look('ssh-no-key')
    await press(0, T.sshKeyMake)
    await line(0).waitFor()
    const first = await line(0).innerText()
    assert.match(first, LINE)
    await profile(0).getByText(T.sshKeyAdd).waitFor()
    await look('ssh-key')
    await press(0, T.sshKeyCopy)
    await profile(0).getByText(T.sshKeyCopied).waitFor()
    assert.equal(await page.evaluate(() => String(getSelection()).trim()), first)
    await clear().click()
    // A second host with the key of a file, after those that do not work.
    await button(T.netAdd).click()
    for (const [name, text] of [['name', 'Biuro'], ['host', 'two.example.test'], ['user', 'jan'], ['pin', pin]]) await named(1, name).fill(text)
    assert.equal(await named(1, 'password').evaluate(e => e.required), true)
    for (const [file, why] of [[openssh('ssh-rsa'), 'rsa'], [openssh('ecdsa-sha2-nistp256'), 'ecdsa'], [openssh('ssh-ed25519', 'bcrypt'), 'locked'],
      [openssh('ssh-dss'), 'other'], [pem('CERTIFICATE'), 'none'], [{ ...openssh('ssh-ed25519'), buffer: Buffer.alloc(5000, 65) }, 'none']]) {
      await profile(1).locator('input[type=file]').setInputFiles(file)
      await get('.account-status').getByText(T['sshKeyNo_' + why]).waitFor()
      assert.equal(await line(1).isVisible(), false)
    }
    await profile(1).locator('input[type=file]').setInputFiles(openssh('ssh-ed25519'))
    await line(1).waitFor()
    const second = await line(1).innerText()
    assert.match(second, LINE)
    assert.equal(await named(1, 'password').evaluate(e => e.required), false)
    await save()
    // Each has its own, also when the first one goes.
    await openApp('ssh')
    assert.deepEqual([await line(0).innerText(), await line(1).innerText()], [first, second])
    assert.equal(await named(0, 'password').getAttribute('placeholder'), T.netOptional) // Nothing is stored any more.
    await profile(0).locator('.acc-head button').click()
    await profile(1).waitFor({ state: 'detached' })
    asked.pop()
    assert.equal(await line(0).innerText(), second)
    // A new address, a new port or a new fingerprint alone: the same server and the same key.
    const other = 'SHA256:' + 'b'.repeat(43)
    for (const [name, text] of [['host', 'moved.example.test'], ['port', '2222'], ['pin', other]]) {
      await named(0, name).fill(text)
      assert.deepEqual([await line(0).innerText(), await named(0, 'password').evaluate(e => e.required)], [second, false], name)
      await save()
      await openApp('ssh')
      assert.deepEqual([await line(0).innerText(), await named(0, name).inputValue()], [second, text])
    }
    await named(0, 'host').fill('two.example.test')
    await named(0, 'port').fill('')
    await save()
    await openApp('ssh')
    // Both at once is another server: the key does not go along, and comes back with either of them.
    await named(0, 'port').fill('2222')
    await named(0, 'pin').fill(pin)
    await profile(0).getByText(T.sshKeyMoved).waitFor()
    assert.equal(await line(0).isVisible(), false)
    await named(0, 'port').fill('22')
    assert.equal(await line(0).innerText(), second)
    await named(0, 'host').fill('three.example.test')
    await profile(0).getByText(T.sshKeyMoved).waitFor()
    await look('ssh-moved')
    assert.deepEqual([await line(0).isVisible(), await named(0, 'password').evaluate(e => e.required)], [false, true])
    await named(0, 'host').fill('two.example.test')
    assert.equal(await line(0).innerText(), second)
    await named(0, 'host').fill('three.example.test')
    await press(0, T.sshKeyMake)
    await line(0).waitFor()
    const third = await line(0).innerText()
    assert.notEqual(third, second)
    await save()
    await openApp('ssh')
    assert.deepEqual([await line(0).innerText(), await named(0, 'host').inputValue()], [third, 'three.example.test'])
    assert(!(await page.content()).includes('secret-half'))
    await back()
  }

  try {
    await page.goto('/')
    await get('.digit').first().fill(portal.code)
    await get('.dock').waitFor()
    await get('.dock [data-shortcut=settings]').click()
    await get('.pref-tabs button').first().waitFor()
    await look('settings')
    await networks(width === 360)
    await accounts(width === 360)
    await docker()
    await ssh()
    assert.deepEqual(asked, [])
    assert.deepEqual(errors, [])
    console.log('ok', language, width)
  } catch (e) {
    console.error(language, width, (await get('.prefs').innerText().catch(() => '')).slice(-600))
    throw e
  } finally {
    await context.close()
    await portal.close()
    rmSync(card, { recursive: true, force: true })
  }
}

async function main() {
  const { LANGUAGES } = await import('../../components/portal/text/load.mjs')
  const browser = await engine.launch({ executablePath: process.env.CHROME_BIN || undefined })
  try {
    for (const language of Object.keys(LANGUAGES)) for (const width of [1280, 390, 360]) await test(browser, language, width)
  } finally { await browser.close() }
}
main().catch(e => { console.error(e); process.exitCode = 1 })
