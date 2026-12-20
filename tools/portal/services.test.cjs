// Browser exercise against the existing paired Portal simulator. Service replies
// are injected on loopback. Nothing connects to a mailbox, host or player.
const { chromium } = require('playwright')
const assert = require('node:assert/strict')
const { mkdtempSync, mkdirSync, rmSync, writeFileSync } = require('node:fs')
const { tmpdir } = require('node:os')
const { join } = require('node:path')
const mail = [
  ['Ola Mazur', 'Okładki w Nami', '10:42', 'u', 'ola@example.test', '1:5'],
  ['Michał Nowak', 'Jutro w pracowni', '9:18', '*', 'michal@example.test', '1:4'],
  ['Studio Północ', 'Zdjęcia z otwarcia', 'wczoraj', '', 'studio@example.test', '1:3'],
  ['Natalia Brzeg', 'Rezerwacja sali na czwartek', 'wtorek', 'u', 'natalia@example.test', '1:2'],
  ['Pracownia', 'Wersja do testów', 'poniedziałek', '', 'p@example.test', '1:1'],
]
const fixture = {
  mail: { list: mail, read: 'Cześć,\n\nNa małym ekranie najlepiej wygląda środkowa okładka. Przesunęłam tytuł niżej, żeby był czytelny także na jasnym tle.\n\nOla',
    settings: '[profile]\nname=Praca\nstored=1\nuser=ola@example.test\nhost=imap.example.test\nsmtp=smtp.example.test\nsend=0\n' },
  github: {
    hosts: [['Projekt', 'Arkazzae/SumiOS']],
    list: [['Arkazzae/SumiOS', 'i', 'Okładki w Nami', '#42', '42', '@ola', '10:42'],
      ['Arkazzae/SumiOS', 'p', 'Widok albumu', '#43', '43', '@arkazz', '9:36'],
      ['Arkazzae/SumiOS', 'x', 'Testy firmware', 'main', '122', '@ola', '8:30']],
    read: 'Większa okładka w widoku utworu. Zachowana proporcja 1:1.',
    diff: 'nami/app.c\t+1\t−1\n@@ -24,3 +24,3 @@\n  int x = 12;\n- int cover = 76;\n+ int cover = 96;\n  draw_art(x, cover);',
  },
  nami: { servers: [['Dom', 'Subsonic'], ['Pracownia', 'Subsonic']],
    albums: [['a', 'Mierzeja', 'Pola K.', '2026'], ['b', 'W stronę wody', 'Na skraju', '2025'],
      ['c', 'Nocny pociąg', 'Studio Północ', '2024'], ['d', 'Półwysep', 'Pola K.', '2023'], ['e', 'Fala', 'Przypływ', '2023']],
    tracks: [['Sztorm', '226', 't1'], ['Nurt', '275', 't2'], ['Daleko', '217', 't3'], ['Latarnia', '216', 't4']],
    state: '3\t1\t42\t275\tNurt' },
  news: { list: [['Rower w mieście', 'Nowy most dla pieszych otwarty już w sobotę', '9:40', 'Most łączy dwie części parku. Otwarcie w sobotę o 11.00.'],
    ['Kuchnia Oli', 'Dlaczego chleb pęka', '8:15', 'Zaczyn potrzebuje czasu.'], ['Rower w mieście', 'Dziś wiatr z północy', '7:30', 'Dzisiaj warto zabrać kurtkę.']] },
  docker: { hosts: [['Dom', 'docker.example.test']], list: [['a'.repeat(64), 'navidrome', 'running', 'deluan/navidrome:latest'],
    ['b'.repeat(64), 'assistant', 'running', 'home-assistant:stable'], ['c'.repeat(64), 'backup', 'exited', 'alpine:latest']],
    logs: '10:32:18  INFO  Starting scanner\n10:32:18  INFO  Library scan complete\n10:32:19  INFO  Listening on port 4533' },
  ftp: { hosts: [['Pracownia', 'FTPS']], list: [['Praca', 'dir', '0'], ['notatki.txt', 'file', '28'], ['zdjecie.bmp', 'file', '42770']] },
  ssh: { hosts: [['Pracownia', 'mini.example.test']], exec: 'mini.example.test' },
}

async function test(browser, language, mobile) {
  const { createPortal } = await import('./mock.mjs')
  const card = mkdtempSync(join(tmpdir(), 'sumi-services-'))
  mkdirSync(join(card, 'ftp'))
  writeFileSync(join(card, 'ftp', 'projekt.md'), 'test')
  const portal = createPortal({ card, language })
  await new Promise(resolve => portal.server.listen(0, '127.0.0.1', resolve))
  const base = 'http://127.0.0.1:' + portal.server.address().port
  const page = await browser.newPage({ viewport: mobile ? { width: 390, height: 844 } : { width: 1360, height: 840 }, reducedMotion: 'reduce' })
  const errors = [], sent = [], ticket = '00aabbcc11223344'
  let reply = '', locked = false, missing = false
  page.on('pageerror', e => { errors.push(String(e)); console.error(e.message) })
  page.on('dialog', d => d.accept())
  page.setDefaultTimeout(7500)
  await page.route('**/api/service', async route => {
    const body = route.request().postData()
    const [id, action] = body.split('\n')
    assert.equal(route.request().url(), base + '/api/service')
    if (locked) return route.fulfill({ status: 403, json: { error: 'https' } })
    if (id === 'poll') {
      assert.equal(action, ticket)
      return route.fulfill({ status: 200, body: reply })
    }
    if (id === 'cancel') return route.fulfill({ status: 200, body: '' })
    sent.push(body)
    if (missing && action === 'list') return route.fulfill({ status: 409, json: { error: 'service', code: -2 } })
    const value = fixture[id][action] || ''
    reply = Array.isArray(value) ? value.map(r => r.join('\t')).join('\n') + '\n' : value
    return route.fulfill({ status: 202, body: ticket })
  })
  const get = css => page.locator(css)
  const wait = () => get('.svc:not([aria-busy])').waitFor()
  const launch = async id => {
    await get('.dock [data-shortcut="launcher"]').click()
    await get('.app-tile:not([data-device]):has(img[src="/icons/' + id + '.svg"])').click()
    await wait()
  }
  const close = () => get('.win:has(.svc) .wx').click()
  const shot = async name => {
    const layout = await get('.svc').evaluate(el => [el.scrollWidth, el.clientWidth])
    assert.equal(layout[0], layout[1], name)
    if (process.env.SUMI_SHOTS) {
      const file = (mobile ? 'mobile-' : '') + name + '.png'
      await get('.win:has(.svc)').screenshot({ path: join(process.env.SUMI_SHOTS, file), animations: 'disabled' })
    }
  }
  try {
    await page.goto(base)
    await get('.digit').first().fill(portal.code)
    await get('.pill .pill-part').first().waitFor()
    await launch('mail')
    assert.equal(await get('.svc-entry').count(), 5)
    await shot('mail')
    await get('.svc-entry').first().click()
    await get('.svc-copy').waitFor()
    await get('.svc-articlebar button').last().click()
    assert.equal(await get('.svc-compose [name=to]').inputValue(), 'ola@example.test')
    await get('.svc-compose textarea').fill('Test')
    await get('.svc-compose [type=submit]').click()
    await wait()
    assert(sent.includes('mail\nsend\nola@example.test\tRe: Okładki w Nami\t1:5\nTest'))
    await close()
    await launch('github')
    await get('.svc-entry').nth(1).click()
    await get('.svc-articlebar button').last().click()
    await get('.svc-diff .ins').waitFor()
    await shot('github')
    await close()
    await launch('nami')
    assert.equal(await get('.nami-song').count(), 4)
    await shot('nami')
    await get('.nami-song').nth(1).click()
    await wait()
    assert(sent.includes('nami\nplay\n0\ta\t0\t1'))
    await close()
    await launch('news')
    await get('.svc-entry').first().click()
    await get('.svc-copy').waitFor()
    await shot('news')
    await close()
    await launch('docker')
    await get('.container-detail button.primary').click()
    await wait()
    assert.match(await get('.container-log').innerText(), /Library scan/)
    await shot('docker')
    await close()
    await launch('ftp')
    await get('.ftp-item').nth(1).click()
    await wait()
    assert(sent.includes('ftp\nget\n0\nnotatki.txt\n28'))
    await shot('ftp')
    await close()
    await launch('ssh')
    await get('.ssh-cmd input').fill('hostname')
    await get('.ssh-cmd input').press('Enter')
    await get('.ssh-output pre').waitFor()
    await shot('ssh')
    await close()
    missing = true
    await launch('news')
    await get('.svc-profile [name=name]').fill('Serwis')
    await get('.svc-profile [name=url]').fill('https://example.test/feed')
    missing = false
    await get('.svc-settings [type=submit]').click()
    await wait()
    assert(sent.some(x => x.startsWith('news\nsave\n[profile]\nname=Serwis\nurl=https://example.test/feed\n')))
    await close()
    locked = true
    await launch('mail')
    await get('.svc-guide').waitFor()
    await close()
    locked = false
    await get('.dock [data-shortcut=settings]').click()
    await get('.pref-tabs button').nth(4).click()
    await get('.account-list button').first().click()
    await get('.svc-profile [name=password]').waitFor()
    assert.equal(await get('.svc-profile [name=password]').inputValue(), '')
    await shot('accounts')
    await get('.svc-profile [name=name]').fill('Renamed')
    await get('.svc-settings [type=submit]').click()
    await wait()
    assert(sent.some(x => x.startsWith('mail\nsave\n[profile]\nname=Renamed') && x.includes('\nkeep=0\n')))
    assert.deepEqual(errors, [])
    console.log('ok', language, mobile ? 'mobile' : 'desktop', sent.length, 'actions')
  } catch (e) {
    console.error((await page.locator('body').innerText()).slice(-650))
    if (process.env.SUMI_SHOTS) await page.screenshot({ path: join(process.env.SUMI_SHOTS, 'failure.png') })
    throw e
  } finally {
    await page.close()
    await portal.close()
    rmSync(card, { recursive: true, force: true })
  }
}
async function main() {
  const browser = await chromium.launch({ executablePath: process.env.CHROME_BIN || undefined, headless: true })
  try {
    await test(browser, 'pl', false)
    await test(browser, 'en', true)
  } finally { await browser.close() }
}
main().catch(e => { console.error(e); process.exitCode = 1 })
