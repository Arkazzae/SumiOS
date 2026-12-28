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
  ftp: { settings: '[profile]\nname=Pracownia\nstored=1\nhost=ftp.example.test\nport=\nuser=ola\nroot=/\nimplicit=0\nupload=1\n',
    hosts: [['Pracownia', 'FTPS']], list: [['Praca', 'dir', '0'], ['notatki.txt', 'file', '28'], ['zdjecie.bmp', 'file', '42770']] },
  ssh: { hosts: [['Pracownia', 'mini.example.test']], exec: 'mini.example.test' },
}

// What the windows say, from the apps' own texts.
const WORDS = {
  en: { mail: /Send this message to ola@example.test\?/, docker: /Stop “navidrome”\?/, ssh: 'Run',
    done: 'complete', partly: 'did not finish', twice: 'twice in a row' },
  pl: { mail: /Wysłać wiadomość do ola@example.test\?/, docker: /Zatrzymaj „navidrome”\?/, ssh: 'Wykonaj',
    done: 'zakończone', partly: 'Nie wysłano wszystkiego', twice: 'Dwie odmowy' },
  ru: { mail: /Отправить письмо на ola@example.test\?/, docker: /Остановить «navidrome»\?/, ssh: 'Выполнить',
    done: 'завершена', partly: 'Отправлено не всё', twice: 'Два отказа' },
}

async function test(browser, language, mobile) {
  const { createPortal } = await import('./mock.mjs')
  const card = mkdtempSync(join(tmpdir(), 'sumi-services-'))
  mkdirSync(join(card, 'ftp'))
  writeFileSync(join(card, 'ftp', 'projekt.md'), 'test')
  writeFileSync(join(card, 'ftp', 'raport  2026.txt'), 'x'.repeat(2048))
  writeFileSync(join(card, 'ftp', 'wykres.bmp'), 'bmp')
  writeFileSync(join(card, 'ftp', '.ukryty'), 'x')
  mkdirSync(join(card, 'ftp', 'Folder'))
  const { TEXTS } = await import('../../components/portal/text/load.mjs')
  const portal = createPortal({ card, language })
  await new Promise(resolve => portal.server.listen(0, '127.0.0.1', resolve))
  const base = 'http://127.0.0.1:' + portal.server.address().port
  const page = await browser.newPage({ viewport: mobile ? { width: 390, height: 844 } : { width: 1360, height: 840 }, reducedMotion: 'reduce' })
  const errors = [], sent = [], ticket = '00aabbcc11223344'
  let reply = '', locked = false, missing = false, taken = ''
  page.on('pageerror', e => { errors.push(String(e)); console.error(e.message) })
  // The Portal's own questions. A window from an app asks inside its frame.
  let asked = 0, agree = true
  page.on('dialog', d => { asked++; return agree ? d.accept() : d.dismiss() })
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
    if (taken && action === 'put' && body.split('\n')[3] === taken)
      return route.fulfill({ status: 409, json: { error: 'service', code: -8 } })
    const value = fixture[id][action] || ''
    reply = Array.isArray(value) ? value.map(r => r.join('\t')).join('\n') + '\n' : value
    if (id === 'nami' && action === 'cover') reply = Buffer.from(new Uint16Array(9216).fill(0x07e0).buffer)
    return route.fulfill({ status: 202, body: ticket })
  })
  const get = css => page.locator(css)
  const shot = async name => {
    const layout = await get('.svc').evaluate(el => [el.scrollWidth, el.clientWidth])
    assert.equal(layout[0], layout[1], name)
    if (process.env.SUMI_SHOTS) {
      const file = (language === 'ru' ? 'ru-' : '') + (mobile ? 'mobile-' : '') + name + '.png'
      await get('.win:has(.svc)').screenshot({ path: join(process.env.SUMI_SHOTS, file), animations: 'disabled' })
    }
  }
  // A window an app brings, in a sandboxed frame that reaches the device only through the
  // Portal's checks. Everything in it is looked for inside the frame.
  const frame = page.frameLocator('.ext-frame')
  const inside = (css, options) => frame.locator(css, options)
  const idle = () => inside('.svc:not([aria-busy])').waitFor()
  const enter = async id => {
    await get('.dock [data-shortcut="launcher"]').click()
    await get('.app-tile:not([data-device]):has(img[src="/x/' + id + '/icon.svg"])').click()
  }
  const leave = () => get('.win:has(.ext) .wx').click()
  const picture = async name => {
    const layout = await inside('.svc').evaluate(el => [el.scrollWidth, el.clientWidth])
    assert.equal(layout[0], layout[1], name)
    if (process.env.SUMI_SHOTS) {
      const file = (language === 'ru' ? 'ru-' : '') + (mobile ? 'mobile-' : '') + name + '.png'
      await get('.win:has(.ext)').screenshot({ path: join(process.env.SUMI_SHOTS, file), animations: 'disabled' })
    }
  }
  async function github() {
    const gh = frame
    await enter('github')
    await gh.locator('.svc:not([aria-busy]) .svc-entry').first().waitFor()
    assert.equal(await gh.locator('.svc-entry').count(), 3)
    assert.equal(await gh.locator('select option').first().textContent(), 'Arkazzae/SumiOS')
    await gh.locator('.svc-tabs button').nth(2).click()
    assert.equal(await gh.locator('.svc-entry').count(), 1)
    await gh.locator('.svc-entry').first().click()
    await gh.locator('.svc-articlebar button').last().click()
    await gh.locator('.svc:not([aria-busy]) .svc-diff .ins').waitFor()
    for (const line of ['github\nhosts\n', 'github\nlist\n0', 'github\nread\n0\tp\t43', 'github\ndiff\n0\tp\t43'])
      assert(sent.includes(line), line)
    await picture('github')
    const before = sent.length
    const own = page.frames().find(f => f.url().endsWith('/x/github/index.html'))
    const probe = await own.evaluate(async () => {
      const out = { origin: self.origin }
      try { out.cookie = document.cookie } catch (e) { out.cookie = e.name }
      try { out.storage = !!localStorage } catch (e) { out.storage = e.name }
      try { await fetch('/api/files?path=%2F'); out.fetch = 'ok' } catch (e) { out.fetch = e.name }
      try { out.parent = parent.document.title } catch (e) { out.parent = e.name }
      const answers = []
      addEventListener('message', e => { if (e.data?.reply >= 900) answers.push(e.data) })
      parent.postMessage({ sumi: 1, call: 900, op: 'service', action: 'save', arg: '[profile]\n' }, '*')
      parent.postMessage({ sumi: 1, call: 901, op: 'files', path: '/' }, '*')
      parent.postMessage({ sumi: 1, call: 902, op: 'service', action: 'list', arg: '0', id: 'mail' }, '*')
      parent.postMessage({ sumi: 1, call: 903, op: 'service', action: 'list', arg: 'x'.repeat(9000) }, '*')
      await new Promise(done => setTimeout(done, 300))
      out.answers = answers.sort((a, b) => a.reply - b.reply).map(a => a.error)
      return out
    })
    assert.deepEqual(probe, { origin: 'null', cookie: 'SecurityError', storage: 'SecurityError', fetch: 'TypeError',
      parent: 'SecurityError', answers: ['denied', 'denied', 'denied', 'too-large'] })
    assert.deepEqual(sent.slice(before), [])
    await gh.locator('.svc-top > .svc-tool').last().click()
    await get('.svc-ext .svc-profile [name=repo]').waitFor()
    assert.equal(await get('.svc-ext .svc-profile [name=repo]').getAttribute('placeholder'), 'owner/repo')
    assert.equal(await get('.svc-ext .svc-profile [name=token]').getAttribute('type'), 'password')
    await get('.svc-ext .svc-profile [name=name]').fill('Projekt')
    await get('.svc-ext .svc-profile [name=repo]').fill('Arkazzae/SumiOS')
    await get('.svc-ext .svc-settings [type=submit]').click()
    await gh.locator('.svc:not([aria-busy]) .svc-entry').first().waitFor()
    assert(sent.includes('github\nsave\n[profile]\nname=Projekt\nrepo=Arkazzae/SumiOS\ntoken=\nactions=0\n'))
    // A window that leaves its page loses it: the Portal says so, and the device sees no cookie.
    const seen = [], away = []
    const watch = async request => {
      if (!request.url().startsWith(base)) away.push(request.url())
      else if (request.url().includes('/api/files')) seen.push(await request.allHeaders())
    }
    page.on('request', watch)
    for (const address of ['https://example.com/', '/api/files?path=%2F']) {
      await gh.locator('.svc:not([aria-busy]) .svc-entry').first().waitFor()
      const own = page.frames().find(f => f.url().endsWith('/x/github/index.html'))
      await own.evaluate(to => { location.href = to }, address).catch(() => {})
      await get('.win:has(.ext) .svc-guide').waitFor()
      await get('.win:has(.ext) .svc-guide button').click()
    }
    page.off('request', watch)
    assert.deepEqual(away, [])
    assert.equal(seen.length, 1)
    assert(!/sumi=/.test(seen[0].cookie || ''), JSON.stringify(seen))
    await leave()
  }

  // Reading, a star, a reply with the window's own question, and a draft nobody loses by accident.
  async function mailbox() {
    const question = inside('.sumi-confirm'), draft = inside('.compose textarea')
    const mails = () => sent.filter(x => x.startsWith('mail\nsend')).length
    await enter('mail')
    await inside('.svc:not([aria-busy]) .svc-entry').first().waitFor()
    assert.equal(await inside('.svc-entry').count(), 5)
    await picture('mail')
    await inside('.svc-tabs button').nth(3).click()
    assert.equal(await inside('.svc-entry').count(), 2)
    await inside('.svc-tabs button').nth(1).click()
    await inside('.svc-row button.star').first().click()
    await inside('.svc-row button.star.on').nth(1).waitFor()
    assert(sent.includes('mail\nstar\n1:5\t1'))
    await idle()
    await inside('.svc-entry').first().click()
    await inside('.svc-copy').waitFor()
    await inside('.svc-articlebar button').last().click()
    assert.equal(await inside('.compose [name=to]').inputValue(), 'ola@example.test')
    // An empty message goes nowhere.
    await inside('.compose button.primary').click()
    assert.equal(await question.count(), 0)
    await draft.fill('Test')
    // Back asks, and Esc keeps the draft.
    await inside('.svc-articlebar .svc-tool').click()
    await question.waitFor()
    await draft.page().keyboard.press('Escape')
    await question.waitFor({ state: 'detached' })
    assert.equal(await draft.inputValue(), 'Test')
    // So does the Portal, before it closes the window or opens the account.
    assert.equal(asked, 0)
    agree = false
    await leave()
    await inside('.svc-top > .svc-tool').last().click()
    await page.waitForTimeout(100)
    assert.equal(asked, 2)
    agree = true
    assert.equal(await draft.inputValue(), 'Test')
    await inside('.compose button.primary').click()
    await question.waitFor()
    assert.match(await question.innerText(), WORDS[language].mail)
    await picture('mail-ask')
    await question.locator('button').first().click()
    assert.equal(mails(), 0)
    await inside('.compose button.primary').click()
    await question.locator('button.primary').click()
    await inside('.svc:not([aria-busy]):not(.detail)').waitFor()
    assert.equal(mails(), 1)
    assert(sent.includes('mail\nsend\nola@example.test\tRe: Okładki w Nami\t1:5\nTest'))
    await leave()
    assert.equal(asked, 2)
  }

  // Files move only after the Portal's own question, which no script in the window can answer.
  async function transfers() {
    const view = get('.file-ask'), yes = view.locator('button.primary'), no = view.locator('.svc-actions button').first()
    const moves = () => sent.filter(x => /^ftp\n(get|put)\n/.test(x))
    const status = text => inside('.svc-status', { hasText: text }).waitFor()
    const own = () => page.frames().find(f => f.url().endsWith('/x/ftp/index.html'))
    // What the window hears for a raw message, which skips sumi.js.
    const raw = message => own().evaluate(m => new Promise(done => {
      setTimeout(() => done({ error: 'no answer' }), 15000)
      addEventListener('message', function hear(e) {
        if (e.data?.reply !== m.call) return
        removeEventListener('message', hear)
        done(e.data)
      })
      parent.postMessage({ sumi: 1, ...m }, '*')
    }), message)
    await enter('ftp')
    await inside('.svc:not([aria-busy]) .ftp-item').first().waitFor()
    await picture('ftp')

    // Download: the real name and size, the server and the folder. Cancel sends nothing.
    await inside('.ftp-item').nth(1).click()
    await view.waitFor()
    assert.equal(await get('.ext-frame').isVisible(), false)
    assert(await yes.isDisabled())
    const text = await view.innerText()
    for (const part of ['notatki.txt', '28 ' + TEXTS[language].sizeUnits[0], TEXTS[language].moveWhere.replace('{host}', 'Pracownia').replace('{path}', '/'), '/ftp']) assert(text.includes(part), part)
    await shot('ftp-get')
    assert.deepEqual(moves(), [])
    await no.click()
    await idle()
    assert.deepEqual(moves(), [])
    await inside('.ftp-item').first().click()
    await inside('.ftp-bar', { hasText: '/Praca' }).waitFor()
    await idle()
    await inside('.ftp-item').nth(1).click()
    await yes.click()
    await status(WORDS[language].done)
    assert.deepEqual(moves(), ['ftp\nget\n0\nPraca/notatki.txt\n28'])

    // Upload: the Portal's list of the folder, then every picked file named with its size.
    const before = sent.length
    await inside('.ftp-bar .primary').click()
    await view.waitFor()
    assert.deepEqual(await view.locator('label span').allTextContents(), ['projekt.md', 'raport  2026.txt', 'wykres.bmp'])
    assert(await yes.isDisabled())
    for (const i of [0, 1, 2]) await view.locator('input').nth(i).check()
    await shot('ftp-pick')
    await yes.click()
    await view.locator('input').first().waitFor({ state: 'detached' })
    const [b, kb] = TEXTS[language].sizeUnits
    assert.deepEqual(await view.locator('label').allTextContents(), ['projekt.md4 ' + b, 'raport  2026.txt2 ' + kb, 'wykres.bmp3 ' + b])
    assert.equal(await view.locator('label span').nth(1).evaluate(e => getComputedStyle(e).whiteSpace), 'pre-wrap')
    await shot('ftp-put')
    assert.deepEqual(sent.slice(before).filter(x => /\nput\n/.test(x)), [])
    // The first that fails is the last one sent, and each line says how it went.
    taken = 'Praca/raport  2026.txt'
    await yes.click()
    await get('.file-results').waitFor()
    await status(WORDS[language].partly)
    assert.deepEqual(moves().slice(1), ['ftp\nput\n0\nPraca/projekt.md\n4', 'ftp\nput\n0\nPraca/raport  2026.txt\n2048'])
    assert.deepEqual(await get('.file-results small').allTextContents(), ['moveSent', 'moveTaken', 'moveSkipped'].map(key => TEXTS[language][key]))
    await picture('ftp-results')
    taken = ''

    // A script in the window sees no name on the card, whatever way it ends, and no other message helps.
    const total = moves().length
    const answer = raw({ call: 900, op: 'send', profile: 0, folder: '' })
    await view.locator('input').first().check()
    await yes.click()
    await view.locator('input').first().waitFor({ state: 'detached' })
    await yes.click()
    assert.deepEqual(await answer, { sumi: 1, reply: 900, value: 'done' })
    assert.equal(moves().length, total + 1)
    for (const m of [{ call: 901, op: 'service', action: 'put', arg: '0\nprojekt.md\n4' }, { call: 902, op: 'service', action: 'get', arg: '0\na\n1' },
      { call: 903, op: 'files', path: '/ftp' }, { call: 904, op: 'send', profile: 0, folder: '', files: ['projekt.md'] },
      { call: 905, op: 'receive', profile: 0, folder: '', name: '../notes/a.txt', size: 1 }, { call: 906, op: 'send', profile: 5, folder: '' }])
      assert.deepEqual(await raw(m), { sumi: 1, reply: m.call, error: 'denied' })
    assert.equal(await view.count(), 0)

    // More than sixteen cannot be sent at once.
    for (let i = 0; i < 14; i++) writeFileSync(join(card, 'ftp', 'z' + i), '')
    const many = raw({ call: 907, op: 'send', profile: 0, folder: '' })
    await view.waitFor()
    for (const box of await view.locator('input').all()) await box.check()
    assert(await yes.isDisabled())
    await view.locator('input').last().uncheck()
    assert(await yes.isEnabled())
    // Esc is a no, and so is a refusal in the second step. After two in a row the window gets no question.
    await no.focus()
    await page.keyboard.press('Escape')
    assert.deepEqual(await many, { sumi: 1, reply: 907, value: 'cancelled' })
    const again = raw({ call: 908, op: 'receive', profile: 0, folder: '', name: 'a.txt', size: 1 })
    await no.click()
    assert.equal((await again).value, 'cancelled')
    for (const m of [{ call: 909, op: 'receive', profile: 0, folder: '', name: 'a.txt', size: 1 }, { call: 910, op: 'send', profile: 0, folder: '' }])
      assert.equal((await raw(m)).error, 'blocked')
    assert.equal(await view.count(), 0)
    assert.equal(moves().length, total + 1)
    // Loading the page again in the same window does not help. Opening the window again does.
    await inside('.svc-top > .svc-tool').last().click()
    await get('.svc-ext .svc-profile [name=host]').waitFor()
    assert.equal(await get('.svc-ext .svc-profile [name=port]').getAttribute('placeholder'), '21')
    // The stored password goes with the server it was given for, as the device checks.
    const field = name => get('.svc-ext .svc-profile [name=' + name + ']')
    const retyped = () => field('password').evaluate(e => e.required)
    assert.equal(await retyped(), false)
    await field('root').fill('/inny')
    await field('upload').uncheck()
    assert.equal(await retyped(), false)
    await field('implicit').check()
    assert.equal(await retyped(), true)
    await get('.svc-ext .svc-top button').click()
    await inside('.svc:not([aria-busy]) .ftp-item').first().waitFor()
    await inside('.ftp-item').nth(1).click()
    await status(WORDS[language].twice)
    await leave()
    await enter('ftp')
    await inside('.svc:not([aria-busy]) .ftp-item').first().waitFor()
    await inside('.ftp-item').nth(1).click()
    await view.waitFor()
    // A question that goes away with its page means no, whether the account opens or the window closes.
    if (!mobile) {
      await get('.dock [data-shortcut=settings]').click()
      await get('.pref-tabs button').nth(4).click()
      await get('.account-list button:has(img[src="/x/ftp/icon.svg"])').click()
      await get('.svc-ext .svc-profile').waitFor()
      assert.equal(await view.count(), 0)
      await get('.svc-ext .svc-top button').click()
      await inside('.svc:not([aria-busy]) .ftp-item').first().waitFor()
      await inside('.ftp-item').nth(1).click()
      await view.waitFor()
    }
    await leave()
    await page.waitForTimeout(200)
    assert.equal(moves().length, total + 1)
    if (!mobile) await get('.win .wx').click()
  }

  try {
    await page.goto(base)
    await get('.digit').first().fill(portal.code)
    await get('.pill .pill-part').first().waitFor()
    await mailbox()
    await github()
    await enter('nami')
    await inside('.nami-player button.play').waitFor()
    await idle()
    assert.equal(await inside('.nami-song').count(), 4)
    // The device's cover arrives as bytes: the album shown has it, the next one a drawn cover.
    const corner = n => inside('.nami-album canvas').nth(n).evaluate(c => [...c.getContext('2d').getImageData(0, 0, 1, 1).data])
    assert.deepEqual(await corner(0), [0, 255, 0, 255])
    assert.notDeepEqual(await corner(1), [0, 255, 0, 255])
    await picture('nami')
    await inside('.nami-song').nth(1).click()
    await idle()
    assert(sent.includes('nami\nplay\n0\ta\t0\t1'))
    await inside('.nami-player button.play').click()
    await idle()
    assert(sent.includes('nami\nresume\n0'))
    // Playing, the window asks for the state now and then. Minimized, it does not.
    const states = () => sent.filter(x => x.startsWith('nami\nstate')).length
    const once = states()
    await page.waitForTimeout(4600)
    assert(states() > once)
    await get('.win:has(.ext) .wc').first().click()
    await page.waitForTimeout(300)
    const hidden = states()
    await page.waitForTimeout(4600)
    assert.equal(states(), hidden)
    await enter('nami')
    await leave()
    await enter('news')
    await inside('.svc:not([aria-busy]) .svc-entry').first().waitFor()
    assert.equal(await inside('.svc-entry').count(), 3)
    await inside('.svc-tabs button').nth(2).click()
    assert.equal(await inside('.svc-entry').count(), 1)
    await inside('.svc-tabs button').first().click()
    await inside('.svc-search input').fill('polnocy')
    assert.equal(await inside('.svc-entry').count(), 1)
    await inside('.svc-search input').fill('')
    await inside('.svc-entry').first().click()
    assert.match(await inside('.svc-copy').innerText(), /Most łączy/)
    await picture('news')
    await leave()
    await enter('docker')
    await inside('.container-detail button.primary').click()
    await inside('.container-log', { hasText: 'Library scan' }).waitFor()
    await idle()
    await picture('docker')
    const web = 'a'.repeat(64), stopped = 'c'.repeat(64), question = inside('.sumi-confirm')
    const controls = () => sent.filter(x => /^docker\n(start|stop|restart)\n/.test(x))
    // A control waits for the answer, and no answer sends nothing.
    await inside('.container-detail .svc-actions button').nth(1).click()
    assert.match(await question.innerText(), WORDS[language].docker)
    await question.locator('button').first().click()
    assert.deepEqual(controls(), [])
    await inside('.container-detail .svc-actions button').nth(1).click()
    await question.locator('button.primary').click()
    await question.waitFor({ state: 'detached' })
    await idle()
    await inside('button.container').nth(2).click()
    await inside('.container-detail .svc-actions button').nth(1).click()
    await question.locator('button.primary').click()
    await question.waitFor({ state: 'detached' })
    await idle()
    assert.deepEqual(controls(), ['docker\nstop\n0\n' + web, 'docker\nstart\n0\n' + stopped])
    assert.equal(await inside('button.container[aria-pressed=true] strong').innerText(), 'backup')
    await leave()
    await transfers()
    await enter('ssh')
    await inside('.ssh-cmd input').fill('hostname')
    await inside('.ssh-cmd input').press('Enter')
    await inside('.ssh-output pre').waitFor()
    await idle()
    assert(sent.includes('ssh\nexec\n0\nhostname'))
    assert.equal(await inside('.ssh-cmd button').innerText(), WORDS[language].ssh)
    await picture('ssh')
    await inside('.svc-labelbar button').click()
    assert.equal(await inside('.ssh-output pre').count(), 0)
    await inside('.svc-top > .svc-tool').last().click()
    await get('.svc-ext .svc-profile [name=pin]').waitFor()
    assert.equal(await get('.svc-ext .svc-profile [name=pin]').getAttribute('placeholder'), 'SHA256:…')
    assert.equal(await get('.svc-ext .svc-profile [name=password]').getAttribute('type'), 'password')
    assert(await get('.svc-ext .svc-profile [name=pin]').evaluate(e => e.required))
    await leave()
    missing = true
    await enter('news')
    await get('.svc-profile [name=name]').fill('Serwis')
    await get('.svc-profile [name=url]').fill('https://example.test/feed')
    missing = false
    await get('.svc-settings [type=submit]').click()
    await inside('.svc:not([aria-busy]) .svc-entry').first().waitFor()
    assert(sent.some(x => x.startsWith('news\nsave\n[profile]\nname=Serwis\nurl=https://example.test/feed\n')))
    await leave()
    locked = true
    await enter('ssh')
    assert.equal(await inside('.svc-guide code').innerText(), 'https://127.0.0.1')
    await leave()
    locked = false
    await get('.dock [data-shortcut=settings]').click()
    await get('.pref-tabs button').nth(4).click()
    await get('.account-list button:has(img[src="/x/mail/icon.svg"])').click()
    await get('.svc-profile [name=password]').waitFor()
    assert.equal(await get('.svc-profile [name=password]').inputValue(), '')
    assert.equal(await get('.svc-add').isVisible(), false)
    assert.match(await get('.svc-profile').innerText(), /IMAP/)
    assert.equal(await get('.svc-profile [name=smtp]').evaluate(e => e.required), false)
    await get('.svc-profile [name=send]').check()
    assert.equal(await get('.svc-profile [name=smtp]').evaluate(e => e.required), true)
    await get('.svc-profile [name=send]').uncheck()
    await shot('accounts')
    await get('.svc-profile [name=name]').fill('Renamed')
    await get('.svc-settings [type=submit]').click()
    await inside('.svc:not([aria-busy]) .svc-entry').first().waitFor()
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
  const browser = await chromium.launch({ executablePath: process.env.CHROME_BIN || undefined, headless: true, args: ['--mute-audio'] })
  try {
    await test(browser, 'pl', false)
    await test(browser, 'en', true)
    for (const mobile of [false, true]) await test(browser, 'ru', mobile)
  } finally { await browser.close() }
}
main().catch(e => { console.error(e); process.exitCode = 1 })
