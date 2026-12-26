// Settings of the full Portal in a browser, with the accounts of apps, against the real HTTP code over
// the simulated cable (net_proxy.py). Everything stays on loopback. Needs Playwright:
//
//     make build/host/net_bridge
//     node targets/s3/tests/settings.test.cjs [folder for pictures]
//
// BROWSER=webkit runs it in WebKit.
const playwright = require('playwright')
const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')
const { join } = require('node:path')

const root = join(__dirname, '..', '..', '..')
const engine = process.env.BROWSER || 'chromium'
const SECRET = 's3cret-T0ken'
const HIDDEN = '••••••••'
const words = {
  en: { hosts: 'Connects to api.example.com and to a server you set.', secret: 'Passwords and tokens go only to the server you set.', there: 'Connects to a.example.com.',
    changed: ['This app changed. Check it and agree again.', /^New servers: very-long-name.*:8443\.$/, 'No longer used: api.example.com.', 'New fields: region.', 'Fields that go away: Username, all.', 'The way it signs in changed.'],
    clear: 'Remove from device: API key', city: 'Tokyo' },
  pl: { hosts: 'Łączy się z api.example.com oraz z serwerem, który podasz.', secret: 'Hasła i tokeny trafią tylko do serwera, który podasz.', there: 'Łączy się z a.example.com.',
    changed: ['Ta aplikacja się zmieniła. Sprawdź ją i zgódź się ponownie.', /^Nowe serwery: very-long-name.*:8443\.$/, 'Już nieużywane: api.example.com.', 'Nowe pola: region.', /^Usuwane pola: .*, all\.$/, 'Zmienił się sposób logowania.'],
    clear: 'Usuń z urządzenia: Klucz API', city: 'Tokio' },
  ru: { hosts: 'Подключается к api.example.com и к серверу, который вы укажете.', secret: 'Пароли и токены отправляются только на сервер, который вы укажете.', there: 'Подключается к a.example.com.',
    changed: ['Это приложение изменилось. Проверьте его и дайте разрешение снова.', /^Новые серверы: very-long-name.*:8443\.$/, 'Больше не используются: api.example.com.', 'Новые поля: region.', /^Удаляемые поля: .*, all\.$/, 'Изменился способ входа.'],
    clear: 'Удалить с устройства: Ключ API', city: 'Токио' },
}

async function test(browser, language, width, pictures) {
  const { TEXTS } = await import('../../../components/portal/text/load.mjs')
  const t = TEXTS[language], w = words[language]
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
    page.on('dialog', d => d.accept())
    const control = async (what, body = '') => (await fetch(base + '/test/' + what, { method: 'POST', body })).json()
    const win = page.locator('.win:has(.prefs)')
    const press = name => win.getByRole('button', { name, exact: true }).click()
    const tab = name => win.locator('.pref-tabs').getByRole('button', { name, exact: true })
    let shots = 0
    // Nothing is cut or wider than the window, whatever is shown.
    async function fits(name) {
      if (pictures) await page.screenshot({ path: join(pictures, `settings-${engine}-${language}-${width}-${++shots}-${name}.png`) })
      const wide = await win.evaluate(win => [...win.querySelectorAll('.pref-main *')].filter(e => e.getClientRects().length &&
        (e.getBoundingClientRect().right > win.getBoundingClientRect().right + 0.5 ||
          (!['INPUT', 'SELECT', 'OPTION'].includes(e.tagName) && e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== 'inline')))
        .map(e => e.tagName + '.' + e.className + ' ' + e.textContent.slice(0, 40)))
      assert.deepEqual(wide, [], `${language} ${width} ${name}`)
    }

    await page.goto(base)
    await page.locator('.pair-form').waitFor()
    await page.locator('.pair-form input').first().click()
    await page.keyboard.type(await control('code'))
    if (await page.locator('.pair-form').count()) await page.keyboard.press('Enter').catch(() => {})
    const settings = async () => {
      await page.locator('.dock img[src="/icons/settings.svg"]').click()
      await win.locator('.pref-content:not([disabled]):not([hidden])').waitFor()
    }
    await settings()

    // Only what this device has: no radio, and so no tab for it.
    const field = name => win.locator(`.pref-content [name=${name}]`)
    const status = text => win.locator('.pref-actions [role=status]', { hasText: text }).waitFor()
    const visible = () => win.locator('.pref-content [name]:visible').evaluateAll(all => all.map(e => e.name))
    assert.deepEqual(await visible(), ['brightness', 'volume', 'face', 'icon_style', 'screen_off', 'always_on'])
    assert.deepEqual(await field('face').locator('option').allTextContents(), t.prefsFaces.filter((_, i) => i !== 7))
    assert.deepEqual(await win.locator('.pref-tabs button:visible').allInnerTexts(),
      [...t.prefsTabs.slice(0, 2), t.keyTab, t.netAccounts, t.dev])
    assert.deepEqual([await field('brightness').inputValue(), await field('volume').inputValue(), await field('screen_off').inputValue()], ['7', '5', '1'])
    await fits('display')
    // The arrow keys pass over the tab that is not there.
    await tab(t.prefsTabs[1]).focus()
    await page.keyboard.press('ArrowDown')
    assert.equal(await tab(t.keyTab).getAttribute('aria-pressed'), 'true')
    await page.keyboard.press('ArrowUp')
    assert.deepEqual(await visible(), ['clock_24', 'city', 'language'])
    await field('clock_24').uncheck()
    await field('city').selectOption(w.city)
    await fits('time')
    await tab(t.prefsTabs[0]).click()
    await field('brightness').fill('3')
    await field('face').selectOption(t.prefsFaces[8])
    await field('icon_style').selectOption('2')
    // The always-on clock needs a screen that turns off.
    await field('always_on').check()
    assert.equal(await field('screen_off').evaluate(e => e.options[4].disabled), true)
    await field('always_on').uncheck()
    await field('screen_off').selectOption('4')
    assert.equal(await field('always_on').isDisabled(), true)
    await press(t.save)
    await status(t.saved)
    await fits('saved')
    await page.reload()
    await settings()
    assert.deepEqual([await field('brightness').inputValue(), await field('screen_off').inputValue()], ['3', '4'])
    assert.deepEqual([await field('face').inputValue(), await field('icon_style').inputValue()], ['8', '2'])
    assert.equal(await field('clock_24').isChecked(), false)
    assert.equal(await field('city').evaluate(e => e.selectedOptions[0].text), w.city)
    // Somebody turned the volume down on the device.
    await control('volume')
    await field('volume').fill('9')
    await press(t.save)
    await status(t.prefsConflict)
    await fits('conflict')
    await press(t.prefsReload)
    await status(t.prefsReady)
    assert.equal(await field('volume').inputValue(), '4')
    await control('clock')
    await field('face').selectOption('0')
    await press(t.save)
    await status(t.prefsConflict)
    await press(t.prefsReload)
    await status(t.prefsReady)
    assert.deepEqual([await field('face').inputValue(), await field('clock_24').isChecked()], ['8', true])
    // The small launcher has no such settings.
    await control('small')
    await page.reload()
    await settings()
    assert.deepEqual(await visible(), ['brightness', 'volume', 'screen_off'])
    await field('screen_off').selectOption('0')
    await press(t.save)
    await status(t.saved)
    await control('small')
    await page.reload()
    await settings()
    // A search finds only what is there.
    await win.locator('.pref-search input').fill('blue')
    await win.locator('.pref-results [role=status]', { hasText: t.prefsNone }).waitFor()
    await win.locator('.pref-search input').fill('')

    // The accounts.
    await tab(t.netAccounts).click()
    const panel = win.locator('.account-panel'), form = panel.locator('.account-form')
    const row = name => panel.locator('.account-list button', { hasText: name })
    const idle = () => page.waitForFunction(() => document.querySelector('.account-status')?.textContent === '')
    const paragraphs = () => form.locator(':scope > p').allTextContents()
    const input = name => form.locator(`input[name=${name}]`)
    async function list(name) {
      await row(name).waitFor()
      await idle()
    }
    async function open(name) {
      await row(name).click()
      await form.locator('h2', { hasText: name }).waitFor()
      await idle()
    }
    await list('Shop')
    assert.equal(await panel.locator('.account-list button').count(), 5)
    assert.equal(await panel.locator('small', { hasText: t.accNew }).count(), 1) // Not Weather, whose servers are fixed.
    await fits('list')

    // The first word, with a secret.
    await open('Shop')
    assert.deepEqual(await paragraphs(), [w.hosts, w.secret])
    for (const name of [t.accForget, t.accWithdraw]) assert.equal(await form.getByRole('button', { name }).count(), 0)
    await fits('new')
    await press(t.accAgreeSave)
    assert.equal(await input('server').evaluate(e => e.validity.valueMissing), true)
    await input('server').fill('https://home.example.com')
    assert.equal(await input('server').evaluate(e => e.validity.patternMismatch), true)
    await input('server').fill('home.example.com:8443')
    await input('user').fill('<b>Łucja</b>')
    await input('token').fill(SECRET)
    await input('key').fill('k3y')
    await input('all').check()
    await press(t.accAgreeSave)
    await list('Shop')
    assert.equal(await row('Shop').locator('small').count(), 0)

    // It comes back without the secrets, and they stay when left alone.
    await open('Shop')
    assert.equal(await input('server').inputValue(), 'home.example.com:8443')
    assert.equal(await input('user').inputValue(), '<b>Łucja</b>')
    assert.equal(await input('all').isChecked(), true)
    for (const name of ['token', 'key']) {
      assert.equal(await input(name).inputValue(), '')
      assert.equal(await input(name).getAttribute('placeholder'), HIDDEN)
    }
    await fits('kept')
    // Another server wants every secret again.
    await input('server').fill('other.example.com')
    for (const name of ['token', 'key']) assert.equal(await input(name).evaluate(e => e.validity.valueMissing), true)
    await input('server').fill('home.example.com:8443')
    await panel.getByLabel(w.clear).check()
    assert.equal(await input('key').isDisabled(), true)
    await form.getByRole('button', { name: t.save, exact: true }).click()
    await list('Shop')
    await open('Shop')
    assert.equal(await input('key').getAttribute('placeholder'), t.netOptional)
    assert.equal(await input('token').getAttribute('placeholder'), HIDDEN)

    // The app changes while its form is open, and nothing is saved for the new one unseen.
    await control('update')
    await form.getByRole('button', { name: t.save, exact: true }).click()
    const moved = panel.locator('.account-status[data-error=true]', { hasText: t.accMoved })
    await moved.waitFor()
    // It is in sight, though the button was at the end of a long form.
    assert(await moved.evaluate(e => e.getBoundingClientRect().top >= e.parentElement.getBoundingClientRect().top))
    await fits('moved')
    // A new version asks again and says what is new. What was typed stays.
    await form.getByRole('button', { name: t.cancel, exact: true }).click()
    await list('Shop')
    await row('Shop').locator('small', { hasText: t.accNew }).waitFor()
    await open('Shop')
    const said = await paragraphs()
    w.changed.forEach((text, i) => typeof text === 'string' ? assert.equal(said[i], text) : assert.match(said[i], text))
    assert.equal(said.length, w.changed.length + 2)
    assert.equal(await input('server').inputValue(), 'home.example.com:8443')
    assert.equal(await input('token').getAttribute('placeholder'), HIDDEN)
    await fits('changed')
    await press(t.accAgreeSave)
    await list('Shop')
    assert.equal(await row('Shop').locator('small').count(), 0)
    // The word can be taken back, and what was typed stays.
    await open('Shop')
    await press(t.accWithdraw)
    await row('Shop').locator('small', { hasText: t.accNew }).waitFor()
    await idle()
    await open('Shop')
    assert.equal(await input('server').inputValue(), 'home.example.com:8443')
    assert.equal(await input('token').getAttribute('placeholder'), HIDDEN)
    await press(t.accForget)
    await row('Shop').locator('small', { hasText: t.accNew }).waitFor()
    await idle()

    // An official app without an account may connect until the owner takes it back. It has nothing to forget.
    const buttons = async names => {
      for (const name of [t.accAgree, t.accWithdraw, t.accForget, t.save])
        assert.equal(await form.getByRole('button', { name, exact: true }).count(), names.includes(name) ? 1 : 0, name)
    }
    for (let i = 0; i < 2; i++) {
      await open('Weather')
      assert.deepEqual(await paragraphs(), [w.there, t.accOfficial])
      await buttons([t.accWithdraw])
      await fits('official')
      await press(t.accWithdraw)
      await row('Weather').locator('small', { hasText: t.accNew }).waitFor()
      await idle()
      await open('Weather')
      assert.deepEqual(await paragraphs(), [w.there])
      await buttons([t.accAgree])
      await fits('plain')
      await press(t.accAgree)
      await list('Weather')
      assert.equal(await row('Weather').locator('small').count(), 0)
    }

    // A service has the form and the help of its own window, with its profiles.
    await open('Mail')
    assert(await form.locator('.svc-help').first().textContent())
    await fits('mail')
    await form.getByRole('button', { name: t.cancel, exact: true }).click()
    await list('Nami')
    await open('Nami')
    for (const [name, value] of Object.entries({ name: 'Dom', url: 'https://music.example.com', user: 'ann', password: SECRET })) await input(name).fill(value)
    await form.getByRole('button', { name: t.save, exact: true }).click()
    await list('Nami')
    await open('Nami')
    assert.equal(await input('password').inputValue(), '')
    assert.equal(await input('password').getAttribute('placeholder'), HIDDEN)
    await fits('service')
    await input('name').fill('Dom 2')
    await form.getByRole('button', { name: t.save, exact: true }).click()
    await list('Nami')
    await open('Nami')
    assert.equal(await input('name').inputValue(), 'Dom 2')
    await input('url').fill('https://other.example.com')
    assert.equal(await input('password').evaluate(e => e.validity.valueMissing), true)
    assert.equal(await control('seen', 'home.example.com'), true)
    assert.equal(await control('seen', SECRET), false)

    // Without a card an account cannot be shown, nor can the list say who agreed. An official app with
    // fixed servers needs none.
    await control('card')
    await form.getByRole('button', { name: t.cancel, exact: true }).click()
    await list('Nami')
    assert.equal(await panel.locator('small', { hasText: t.accNew }).count(), 0)
    for (const name of ['Nami', 'Shop']) {
      await row(name).click()
      await panel.locator('.account-status[data-error=true]', { hasText: t.e_card }).waitFor()
      assert.equal(await form.isVisible(), false)
    }
    await fits('no-card')
    await open('Weather')
    await press(t.accWithdraw)
    await row('Weather').locator('small', { hasText: t.accNew }).waitFor()
    await idle()
    await open('Weather')
    await press(t.accAgree)
    await list('Weather')
    assert.equal(await row('Weather').locator('small').count(), 0)
    await control('card')
    await open('Nami')
    await form.getByRole('button', { name: t.cancel, exact: true }).click()
    await list('Nami')
    await row('Shop').locator('small', { hasText: t.accNew }).waitFor()
    // While an app is open on the device, accounts and consent wait.
    await control('open')
    await row('Nami').click()
    await panel.locator('.account-status[data-error=true]', { hasText: t.e_app }).waitFor()
    assert.equal(await form.isVisible(), false)
    await fits('app-open')
    await control('close')
    await open('Nami')
    assert.deepEqual(errors, [])
    console.log('ok', engine, language, width)
    await page.close()
  } finally {
    proxy.kill()
  }
}

async function main() {
  const browser = await playwright[engine].launch({ executablePath: engine === 'chromium' ? process.env.CHROME_BIN : undefined })
  try {
    for (const language of ['en', 'pl', 'ru']) for (const width of [360, 1280]) await test(browser, language, width, process.argv[2])
  } finally {
    await browser.close()
  }
}

main().catch(e => {
  console.error(e)
  process.exitCode = 1
})
