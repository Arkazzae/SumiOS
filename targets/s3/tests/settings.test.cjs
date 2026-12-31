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
const words = {
  de: { hosts: 'Verbindet sich mit api.example.com und einem von dir festgelegten Server.', secret: 'Passwörter und Token gehen nur an den von dir festgelegten Server.', there: 'Verbindet sich mit a.example.com.',
    changed: ['Diese App hat sich geändert. Prüfe sie und stimme erneut zu.', /^Neue Server · very-long-name.*:8443$/, 'Nicht mehr verwendet · api.example.com', 'Neue Felder · region', 'Entfallende Felder · Benutzername, all', 'Das Anmeldeverfahren hat sich geändert.'],
    clear: 'API-Schlüssel vom Gerät entfernen', city: 'Tokio' },
  en: { hosts: 'Connects to api.example.com and to a server you set.', secret: 'Passwords and tokens go only to the server you set.', there: 'Connects to a.example.com.',
    changed: ['This app changed. Check it and agree again.', /^New servers: very-long-name.*:8443\.$/, 'No longer used: api.example.com.', 'New fields: region.', 'Fields that go away: Username, all.', 'The way it signs in changed.'],
    clear: 'Remove from device: API key', city: 'Tokyo' },
  pl: { hosts: 'Łączy się z api.example.com oraz z serwerem, który podasz.', secret: 'Hasła i tokeny trafią tylko do serwera, który podasz.', there: 'Łączy się z a.example.com.',
    changed: ['Ta aplikacja się zmieniła. Sprawdź ją i zgódź się ponownie.', /^Nowe serwery: very-long-name.*:8443\.$/, 'Już nieużywane: api.example.com.', 'Nowe pola: region.', /^Usuwane pola: .*, all\.$/, 'Zmienił się sposób logowania.'],
    clear: 'Usuń z urządzenia: Klucz API', city: 'Tokio' },
  ru: { hosts: 'Подключается к api.example.com и к серверу, который вы укажете.', secret: 'Пароли и токены отправляются только на сервер, который вы укажете.', there: 'Подключается к a.example.com.',
    changed: ['Это приложение изменилось. Проверьте его и дайте разрешение снова.', /^Новые серверы: very-long-name.*:8443\.$/, 'Больше не используются: api.example.com.', 'Новые поля: region.', /^Удаляемые поля: .*, all\.$/, 'Изменился способ входа.'],
    clear: 'Удалить с устройства: Ключ API', city: 'Токио' },
  es: { hosts: 'Se conecta a api.example.com y a un servidor que indiques.', secret: 'Las contraseñas y los tokens solo se envían a estos servidores: el servidor que indiques.', there: 'Se conecta a a.example.com.',
    changed: ['Esta app ha cambiado. Revísala y vuelve a darle permiso.', /^Servidores nuevos: very-long-name.*:8443\.$/, 'Ya no se usan: api.example.com.', 'Campos nuevos: region.', /^Campos que desaparecen: .*, all\.$/, 'Ha cambiado la forma de iniciar sesión.'],
    clear: 'Eliminar del dispositivo: Clave API', city: 'Tokio' },
  fr: { hosts: 'Se connecte à api.example.com et à un serveur de votre choix.', secret: 'Les mots de passe et les jetons ne sont envoyés qu’à votre serveur.', there: 'Se connecte à a.example.com.',
    changed: ['Cette app a changé. Vérifiez-la et donnez de nouveau votre accord.', /^Nouveaux serveurs : very-long-name.*:8443\.$/, 'Serveurs abandonnés : api.example.com.', 'Nouveaux champs : region.', /^Champs supprimés : .*, all\.$/, 'Son mode de connexion a changé.'],
    clear: 'Supprimer de l’appareil : Clé API', city: 'Tokyo' },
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

    // Only what this device has: no switch for the radio, but the networks it knows.
    const field = name => win.locator(`.pref-content [name=${name}]`)
    const status = text => win.locator('.pref-actions [role=status]', { hasText: text }).waitFor()
    const visible = () => win.locator('.pref-content [name]:visible').evaluateAll(all => all.map(e => e.name))
    assert.deepEqual(await visible(), ['brightness', 'volume', 'face', 'icon_style', 'screen_off', 'always_on'])
    assert.deepEqual(await field('face').locator('option').allTextContents(), t.prefsFaces.filter((_, i) => i !== 7))
    assert.deepEqual(await win.locator('.pref-tabs button:visible').allInnerTexts(),
      [...t.prefsTabs, t.look, t.keyTab, t.netAccounts, t.dev])
    assert.deepEqual([await field('brightness').inputValue(), await field('volume').inputValue(), await field('screen_off').inputValue()], ['7', '5', '1'])
    await fits('display')
    await tab(t.prefsTabs[2]).focus()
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

    // The networks. Names and passwords at their limits, and none of the passwords comes back.
    const nets = win.locator('.nets'), nameOf = i => nets.locator('.pref-group strong').nth(i)
    const names = () => nets.locator('.pref-group strong').allTextContents()
    const count = n => nets.locator('.nets-head', { hasText: t.netsCount.replace('{n}', n).replace('{max}', 8) }).waitFor()
    const says = text => nets.locator('.msg.error', { hasText: text }).waitFor()
    const type = async (name, key) => {
      if (!await nets.locator('[name=ssid]').count()) await press(t.netsAdd)
      await nets.locator('[name=ssid]').fill(name)
      await nets.locator('[name=key]').fill(key)
      await press(t.netsSave)
    }
    const forget = name => press(t.netsForgetA.replace('{name}', name))
    const long = 'Ł'.repeat(16)
    await tab(t.prefsTabs[2]).click()
    await count(0)
    await nets.getByText(t.netsNone).waitFor()
    await type(long + 'x', SECRET)
    await says(t.netsNameBad)
    await type(long, 'short 7')
    await says(t.netsKeyBad)
    await type(long, SECRET + '-'.repeat(63 - SECRET.length))
    await count(1)
    await type('Kawiarnia "pod dębem" \\ <b>', '')
    await count(2)
    await control('joined') // On the device: a name that is no text, and 32 bytes of 1.
    await page.reload()
    await settings()
    await tab(t.prefsTabs[2]).click()
    await count(4)
    assert.deepEqual((await names()).slice(0, 2), [long, 'Kawiarnia "pod dębem" \\ <b>'])
    await fits('networks')
    // A network that is there gets the new password and keeps its place.
    await type(long, 'other-' + SECRET)
    await nets.locator('[name=ssid]').waitFor({ state: 'detached' })
    await count(4)
    assert.equal(await nameOf(0).textContent(), long)
    // Flash that takes nothing changes nothing.
    await control('full')
    await type('Biuro', SECRET)
    await nets.locator('.msg.error:not(:empty)').waitFor()
    await press(t.cancel)
    await forget(long)
    await nets.locator('.msg.error:not(:empty)').waitFor()
    await control('full')
    assert.equal((await names()).length, 4)
    for (let i = 5; i <= 8; i++) {
      await type('Dom ' + i, SECRET)
      await count(i)
    }
    assert.equal(await nets.getByRole('button', { name: t.netsAdd, exact: true }).count(), 0)
    await fits('networks-full')
    // The names that are no text can be forgotten too.
    for (let left = 7; left >= 0; left--) {
      await nets.locator('.pref-group .pref-row button').nth(left > 5 ? 2 : 0).click()
      await count(left)
    }
    await nets.getByText(t.netsNone).waitFor()
    assert.equal(await control('seen', SECRET), false)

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
      assert.equal(await input(name).getAttribute('placeholder'), t.accSaved)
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
    assert.equal(await input('token').getAttribute('placeholder'), t.accSaved)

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
    assert.equal(await input('token').getAttribute('placeholder'), t.accSaved)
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
    assert.equal(await input('token').getAttribute('placeholder'), t.accSaved)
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

    // A service has its fields and a word of help, with its profiles.
    await open('Mail')
    await form.getByText(t.accHelp_mail, { exact: true }).waitFor()
    assert.equal(await input('name').count(), 0) // Its address names it.
    await fits('mail')
    await form.getByRole('button', { name: t.cancel, exact: true }).click()
    await list('Nami')
    await open('Nami')
    for (const [name, value] of Object.entries({ name: 'Dom', url: 'https://music.example.com', user: 'ann', password: SECRET })) await input(name).fill(value)
    await form.getByRole('button', { name: t.save, exact: true }).click()
    await list('Nami')
    await open('Nami')
    assert.equal(await input('password').inputValue(), '')
    assert.equal(await input('password').getAttribute('placeholder'), t.accSaved)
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
    await form.getByRole('button', { name: t.cancel, exact: true }).click()
    await list('Nami')

    // Docker's files, on the device that has the app.
    await control('update')
    await page.reload()
    await settings()
    await tab(t.netAccounts).click()
    await list('Docker')
    const state = () => row('Docker').locator('.account-state').textContent()
    assert.equal(await state(), t.accNo)
    const pem = (what, body = SECRET.replace(/[^A-Za-z0-9]/g, 'A').padEnd(64, 'A') + '\n') => ({ name: 'file.pem', mimeType: 'application/x-pem-file',
      buffer: Buffer.from(`-----BEGIN ${what}-----\n${body}-----END ${what}-----\n`) })
    const profile = n => form.locator('.acc-profile').nth(n)
    const place = (n, kind) => profile(n).getByRole('group', { name: t.pemKinds[kind], exact: true })
    const pick = (n, kind, file) => profile(n).locator('input[type=file]').nth(kind).setInputFiles(file)
    const there = (n, kind, text) => place(n, kind).getByText(text, { exact: true }).waitFor()
    const bad = text => panel.locator('.account-status[data-error=true]', { hasText: text }).waitFor()
    const save = () => form.getByRole('button', { name: t.save, exact: true }).click()
    await open('Docker')
    await profile(0).locator('[name=name]').fill('Dom')
    await profile(0).locator('[name=host]').fill('nas.example.com')
    await pick(0, 0, pem('CERTIFICATE'))
    await there(0, 0, t.pemPicked.replace('{name}', 'file.pem'))
    await save()
    await list('Docker')
    assert.equal(await state(), 'Dom')
    await open('Docker')
    await there(0, 0, t.pemSaved)
    await there(0, 2, t.pemNone)
    // The largest file there is, and one whose fault only the device sees.
    const room = 3071 - pem('PRIVATE KEY', '').buffer.length - 1
    const lines = ('A'.repeat(64) + '\n').repeat(Math.floor(room / 65))
    await pick(0, 2, pem('PRIVATE KEY', lines + '\n'.repeat(room + 1 - lines.length)))
    await there(0, 2, t.pemSaved)
    await pick(0, 1, pem('CERTIFICATE', '!!!!\n'))
    await bad(t.netDenied)
    await there(0, 1, t.pemNone)
    await press(t.netAdd)
    await profile(1).locator('[name=name]').fill('Biuro')
    await profile(1).locator('[name=host]').fill('10.0.0.9')
    await pick(1, 1, pem('CERTIFICATE'))
    await fits('docker')
    await save()
    await list('Docker')
    assert.equal(await state(), (t.accProfiles.few ?? t.accProfiles.other).replace('{n}', 2))
    // Without the card nothing is saved, and the form says so.
    await open('Docker')
    await control('card')
    await pick(1, 2, pem('PRIVATE KEY'))
    await bad(t.e_card)
    await control('card')
    // The first goes with its files, and the second keeps its own.
    await profile(0).locator('.acc-head button').click()
    await profile(1).waitFor({ state: 'detached' })
    await idle()
    await form.getByRole('button', { name: t.cancel, exact: true }).click()
    await list('Docker')
    assert.equal(await state(), 'Biuro')
    await open('Docker')
    await there(0, 0, t.pemNone)
    await there(0, 1, t.pemSaved)
    await there(0, 2, t.pemNone)
    assert.equal(await control('seen', 'PRIVATE KEY--'), false)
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
    for (const language of ['en', 'pl', 'ru', 'es', 'fr', 'de']) for (const width of [360, 1280]) await test(browser, language, width, process.argv[2])
  } finally {
    await browser.close()
  }
}

main().catch(e => {
  console.error(e)
  process.exitCode = 1
})
