// The account forms of the USB Portal's own page in a browser, against the real HTTP code over the
// simulated cable (net_proxy.py). Everything stays on loopback. Needs Playwright:
//
//     make build/host/net_bridge
//     node targets/s3/tests/portal.test.cjs [folder for pictures]
const { chromium } = require('playwright')
const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')
const { join } = require('node:path')

const root = join(__dirname, '..', '..', '..')
const SECRET = 's3cret-T0ken'
const words = {
  en: { accounts: 'App accounts', open: 'Open', agree: 'Agree and save', yes: 'Agree', save: 'Save', forget: 'Forget this account', pending: 'Not agreed yet',
    hosts: 'Connects to api.example.com and to a server you set.', secret: 'Passwords and tokens go only to the server you set.', there: 'Connects to a.example.com.',
    changed: ['This app changed. Check it and agree again.', /^New servers: very-long-name.*:8443\.$/, 'No longer used: api.example.com.', 'New fields: region.', 'Fields that go away: Username, all.', 'The way it signs in changed.'],
    clear: 'Remove from device: API key', denied: 'Access denied. Check the profile and permissions.' },
  pl: { accounts: 'Konta aplikacji', open: 'Otwórz', agree: 'Zgadzam się, zapisz', yes: 'Zgadzam się', save: 'Zapisz', forget: 'Zapomnij to konto', pending: 'Bez zgody',
    hosts: 'Łączy się z api.example.com oraz z serwerem, który podasz.', secret: 'Hasła i tokeny trafią tylko do serwera, który podasz.', there: 'Łączy się z a.example.com.',
    changed: ['Ta aplikacja się zmieniła. Sprawdź ją i zgódź się ponownie.', /^Nowe serwery: very-long-name.*:8443\.$/, 'Już nieużywane: api.example.com.', 'Nowe pola: region.', /^Usuwane pola: .*, all\.$/, 'Zmienił się sposób logowania.'],
    clear: 'Usuń z urządzenia: Klucz API' },
}

async function test(browser, language, width, pictures) {
  const proxy = spawn(process.env.PYTHON || 'python3', ['-BS', join(__dirname, 'net_proxy.py'), join(root, 'build/host/net_bridge'), language],
    { stdio: ['ignore', 'pipe', 'inherit'] })
  try {
    const port = await new Promise((resolve, reject) => {
      proxy.stdout.once('data', data => resolve(String(data).trim()))
      proxy.once('exit', () => reject(Error('the bridge ended')))
    })
    const base = 'http://127.0.0.1:' + port, w = words[language]
    const page = await browser.newPage({ viewport: { width, height: 800 } })
    page.setDefaultTimeout(7500)
    const errors = []
    page.on('pageerror', e => errors.push(String(e)))
    page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push(m.text()) })
    page.on('dialog', d => d.accept())
    const control = async (what, body = '') => (await fetch(base + '/test/' + what, { method: 'POST', body })).json()
    const press = name => page.getByRole('button', { name, exact: true }).click()
    const idle = () => page.waitForFunction(() => !document.querySelector('#msg').textContent)
    const paragraphs = () => page.locator('#account > p').allTextContents()
    const row = name => page.locator('#apps .row', { hasText: name })
    let shots = 0
    // Nothing is cut or wider than the screen, whatever is shown.
    async function fits(name) {
      const wide = await page.evaluate(() => {
        const found = [...document.querySelectorAll('main *')].filter(e => e.getClientRects().length &&
          (e.getBoundingClientRect().right > innerWidth + 0.5 || (e.tagName !== 'INPUT' && e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== 'inline')))
        return [document.documentElement.scrollWidth - innerWidth, found.map(e => e.tagName + '#' + e.id + ' ' + e.textContent.slice(0, 40))]
      })
      if (pictures) await page.screenshot({ path: join(pictures, `${language}-${width}-${++shots}-${name}.png`), fullPage: true })
      assert.deepEqual(wide, [0, []], `${language} ${width} ${name}`)
    }
    async function open(name) {
      await row(name).getByRole('button', { name: w.open }).click()
      await page.locator('#account h2', { hasText: name }).waitFor()
      await idle()
    }

    await page.goto(base)
    await fits('pair')
    await page.fill('#code', await control('code'))
    await press(language === 'pl' ? 'Połącz' : 'Pair')
    await page.locator('#files').waitFor()
    await idle()
    await fits('files')
    await press(w.accounts)
    await row('Shop').waitFor()
    await idle()
    assert.equal(await page.locator('#files').isHidden(), true)
    assert.equal(await page.locator('#apps .row').count(), 5)
    assert.equal(await page.locator('#apps small', { hasText: w.pending }).count(), 2)
    await fits('list')

    // The first word, with a secret.
    await open('Shop')
    assert.deepEqual(await paragraphs(), [w.hosts, w.secret])
    assert.equal(await page.getByRole('button', { name: w.forget }).count(), 0)
    await fits('new')
    const field = name => page.locator(`#account input[name=${name}]`)
    await press(w.agree)
    assert.equal(await field('server').evaluate(e => e.validity.valueMissing), true)
    await field('server').fill('https://home.example.com')
    assert.equal(await field('server').evaluate(e => e.validity.patternMismatch), true)
    await field('server').fill('home.example.com:8443')
    await field('user').fill('<b>Łucja</b>')
    await field('token').fill(SECRET)
    await field('key').fill('k3y')
    await field('all').check()
    await press(w.agree)
    await row('Shop').waitFor()
    await idle()
    assert.equal(await row('Shop').locator('small').textContent(), '')

    // It comes back without the secrets, and they stay when left alone.
    await open('Shop')
    assert.equal(await field('server').inputValue(), 'home.example.com:8443')
    assert.equal(await field('user').inputValue(), '<b>Łucja</b>')
    assert.equal(await field('all').isChecked(), true)
    for (const name of ['token', 'key']) {
      assert.equal(await field(name).inputValue(), '')
      assert.equal(await field(name).getAttribute('placeholder'), '••••••••')
    }
    await fits('saved')
    // Another server wants every secret again.
    await field('server').fill('other.example.com')
    for (const name of ['token', 'key']) assert.equal(await field(name).evaluate(e => e.validity.valueMissing), true)
    await field('server').fill('home.example.com:8443')
    await page.getByLabel(w.clear).check()
    assert.equal(await field('key').isDisabled(), true)
    await press(w.save)
    await row('Shop').waitFor()
    await idle()
    await open('Shop')
    assert.equal(await field('key').getAttribute('placeholder'), language === 'pl' ? 'Opcjonalnie' : 'Optional')
    assert.equal(await field('token').getAttribute('placeholder'), '••••••••')

    // A new version asks again and says what is new. What was typed stays.
    await control('update')
    await press(w.accounts)
    await row('Shop').locator('small', { hasText: w.pending }).waitFor()
    await idle()
    await open('Shop')
    const said = await paragraphs()
    w.changed.forEach((text, i) => typeof text === 'string' ? assert.equal(said[i], text) : assert.match(said[i], text))
    assert.equal(said.length, w.changed.length + 2)
    assert.equal(await field('server').inputValue(), 'home.example.com:8443')
    assert.equal(await field('token').getAttribute('placeholder'), '••••••••')
    await fits('changed')
    await press(w.agree)
    await row('Shop').waitFor()
    await idle()
    assert.equal(await row('Shop').locator('small').textContent(), '')
    await open('Shop')
    await press(w.forget)
    await row('Shop').locator('small', { hasText: w.pending }).waitFor()
    await idle()

    // An app without an account has only the question.
    await open('Weather')
    assert.deepEqual(await paragraphs(), [w.there])
    await fits('plain')
    await press(w.yes)
    await row('Weather').waitFor()
    await idle()
    await open('Weather')
    assert.equal(await page.getByRole('button', { name: w.save, exact: true }).count(), 0)
    await press(w.forget)
    await row('Weather').locator('small', { hasText: w.pending }).waitFor()
    await idle()

    // A service has the form of the full Portal, with its profiles.
    await open('Mail')
    await fits('mail')
    await press(language === 'pl' ? 'Anuluj' : 'Cancel')
    await row('Nami').waitFor()
    await idle()
    await open('Nami')
    const fill = async (at, values) => {
      for (const [name, value] of Object.entries(values)) await page.locator('fieldset').nth(at).locator(`input[name=${name}]`).fill(value)
    }
    await fill(0, { name: 'Dom', url: 'https://music.example.com', user: 'ann', password: SECRET })
    await press(w.save)
    await row('Nami').waitFor()
    await idle()
    await open('Nami')
    assert.equal(await field('password').inputValue(), '')
    assert.equal(await field('password').getAttribute('placeholder'), '••••••••')
    await fits('service')
    await field('name').fill('Dom 2')
    await press(w.save)
    await row('Nami').waitFor()
    await idle()
    await open('Nami')
    assert.equal(await field('name').inputValue(), 'Dom 2')
    await field('url').fill('https://other.example.com')
    assert.equal(await field('password').evaluate(e => e.validity.valueMissing), true)

    assert.equal(await control('seen', 'home.example.com'), true)
    assert.equal(await control('seen', SECRET), false)
    await press(language === 'pl' ? 'Wyloguj' : 'Sign out')
    await page.locator('#login').waitFor()
    assert.equal(await page.locator('#accounts').isHidden(), true)
    assert.equal(await page.locator('#account').textContent(), '')
    assert.deepEqual(errors, [])
    await page.close()
  } finally {
    proxy.kill()
  }
}

async function main() {
  const browser = await chromium.launch({ executablePath: process.env.CHROME_BIN })
  try {
    for (const language of ['en', 'pl']) for (const width of [360, 1280]) {
      await test(browser, language, width, process.argv[2])
      console.log('ok', language, width)
    }
  } finally {
    await browser.close()
  }
}

main().catch(e => {
  console.error(e)
  process.exitCode = 1
})
