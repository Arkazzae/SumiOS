// The GitHub window in the Portal: the inbox, issues, pull requests and failed Actions of the
// repositories set in the app's account. Every call goes to the device's GitHub service through
// window.sumi, and nothing here reaches the network on its own.
'use strict'

const TEXTS = {
  en: {
    reload: 'Refresh', account: 'Account settings', loading: 'Loading', title: 'Repository',
    https: 'Enable HTTPS for Portal',
    tls: 'Create a certificate with portal-tls.sh from the SumiOS package. Put portal.crt and portal.key in /accounts on the microSD. Restart Portal and pair the browser at the address below.',
    connect: 'Could not connect', retry: 'Try again',
    failure: 'The operation failed. Check your account, card and connection.',
    offline: 'Check the Cardputer\u2019s Wi-Fi connection.',
    denied: 'Access denied. Check the profile and permissions.',
    limit: 'Too much data. Shorten the text or reduce the number of profiles.',
    busy: 'Cardputer is finishing another task. Try again shortly.',
    changed: 'The data changed. Refresh the list and check your selection.',
    search: 'Search this list', back: 'Back', diff: 'View changes', details: 'Description',
    noText: 'No text preview available.', empty: 'No results', profile: 'Active profile',
    setup: 'Complete a profile to connect.',
  },
  pl: {
    reload: 'Odśwież', account: 'Ustawienia konta', loading: 'Wczytywanie', title: 'Repozytorium',
    https: 'Włącz HTTPS w Portalu',
    tls: 'Utwórz certyfikat narzędziem portal-tls.sh z paczki SumiOS. Umieść portal.crt i portal.key w /accounts na microSD. Uruchom Portal ponownie i sparuj przeglądarkę pod poniższym adresem.',
    connect: 'Nie udało się połączyć', retry: 'Spróbuj ponownie',
    failure: 'Nie udało się wykonać operacji. Sprawdź konto, kartę i połączenie.',
    offline: 'Sprawdź połączenie Wi-Fi Cardputera.',
    denied: 'Odmowa dostępu. Sprawdź dane i uprawnienia profilu.',
    limit: 'Dane są za duże. Skróć tekst lub zmniejsz liczbę profili.',
    busy: 'Cardputer kończy inne zadanie. Spróbuj ponownie za chwilę.',
    changed: 'Dane uległy zmianie. Odśwież listę i sprawdź wybór.',
    search: 'Szukaj na liście', back: 'Wróć', diff: 'Zmiany w kodzie', details: 'Opis',
    noText: 'Brak podglądu tekstu.', empty: 'Brak wyników', profile: 'Aktywny profil',
    setup: 'Uzupełnij profil, aby nawiązać połączenie.',
  },
}
let texts = TEXTS.en
const t = key => texts[key]
const fold = s => s.toLowerCase().replaceAll('ł', 'l').normalize('NFD').replace(/\p{M}/gu, '')

// Elements are built here, so no text from the device goes through innerHTML.
function h(tag, props = {}, ...children) {
  const node = document.createElement(tag)
  for (const [k, v] of Object.entries(props)) {
    if (v === undefined || v === null || v === false) continue
    if (k.startsWith('on')) node.addEventListener(k.slice(2).toLowerCase(), v)
    else if (k === 'class') node.className = v
    else if (k === 'text') node.textContent = v
    else if (k in node && typeof v !== 'string') node[k] = v
    else node.setAttribute(k, v === true ? '' : v)
  }
  for (const c of children.flat()) if (c !== null && c !== undefined && c !== false) node.append(c)
  return node
}
function icon(d, size = 16) {
  const ns = 'http://www.w3.org/2000/svg'
  const svg = document.createElementNS(ns, 'svg')
  for (const [k, v] of Object.entries({ width: size, height: size, viewBox: '0 0 16 16', 'aria-hidden': 'true' }))
    svg.setAttribute(k, v)
  const path = document.createElementNS(ns, 'path')
  for (const [k, v] of Object.entries({ d, fill: 'none', stroke: 'currentColor', 'stroke-width': 1.6,
    'stroke-linecap': 'round', 'stroke-linejoin': 'round' }))
    path.setAttribute(k, v)
  svg.append(path)
  return svg
}
const el = (cls, ...kids) => h('div', { class: cls }, ...kids)
const label = (text, cls = '') => h('span', { class: cls, text })
const button = (text, run, cls = '') => h('button', { type: 'button', class: cls, onClick: run }, text)
const rows = s => s ? s.replace(/\n$/, '').split('\n').map(line => line.split('\t')) : []
const PATHS = {
  reload: 'M13.5 6A5.7 5.7 0 1 0 13 11M13.5 2v4h-4',
  account: 'M3 14v-1a5 4 0 0 1 10 0v1M11 5a3 3 0 1 1-6 0 3 3 0 0 1 6 0',
  back: 'M10 3L5 8l5 5', search: 'M11 11l3 3M12 7a5 5 0 1 1-10 0 5 5 0 0 1 10 0',
  p: 'M5 5a2 2 0 1 1-4 0 2 2 0 0 1 4 0M3 7v5M5 13a2 2 0 1 1-4 0 2 2 0 0 1 4 0M8 4h3q2 0 2 2v5M10 2L8 4l2 2M15 13a2 2 0 1 1-4 0 2 2 0 0 1 4 0',
  x: 'M14 8a6 6 0 1 1-12 0 6 6 0 0 1 12 0M6 6l4 4m0-4-4 4',
  i: 'M14 8a6 6 0 1 1-12 0 6 6 0 0 1 12 0M8 7.5v1',
}
const tool = (key, title, run) => h('button', { type: 'button', class: 'svc-tool', title, 'aria-label': title, onClick: run }, icon(PATHS[key], 18))

const panel = el('svc-panel')
const head = el('svc-context')
const status = h('div', { class: 'svc-status', role: 'status' })
const root = el('svc', el('svc-top', head, tool('reload', '', () => run(home)), tool('account', '', () => sumi.account())), panel, status)
let busy = false, index = 0, hosts = [], view = 0

const say = s => { status.textContent = s }
const initial = () => el('svc-name', t('title'))
function clear() {
  view++
  head.replaceChildren(initial())
  panel.replaceChildren()
  panel.scrollTop = 0
  root.classList.remove('detail')
}

async function run(task) {
  if (busy) return
  busy = true
  root.setAttribute('aria-busy', 'true')
  panel.inert = true
  say(t('loading') + '…')
  try {
    say((await task()) ?? '')
  } catch (e) {
    if (e.word === 'https') {
      clear()
      panel.append(el('svc-guide', initial(), h('h2', { text: t('https') }), h('p', { text: t('tls') })))
      say('')
    } else if (e.code === -2) {
      say(t('setup'))
      sumi.account()
    } else {
      const word = ({ '-3': 'offline', '-4': 'denied', '-6': 'limit', '-7': 'busy', '-8': 'changed' })[e.code]
      const message = t(e.word === 'too-large' ? 'limit' : word || 'failure')
      if (!panel.childElementCount) {
        panel.append(el('svc-guide', h('h2', { text: t('connect') }), h('p', { text: message }),
          el('svc-actions', button(t('account'), () => sumi.account()), button(t('retry'), () => run(home), 'primary'))))
        say('')
      } else say(message)
    }
  } finally {
    panel.inert = busy = false
    root.removeAttribute('aria-busy')
  }
}

async function home() {
  clear()
  hosts = rows(await sumi.service('hosts'))
  if (!hosts.length) {
    sumi.account()
    return t('setup')
  }
  if (index >= hosts.length) index = 0
  head.append(h('select', { 'aria-label': t('profile'), onChange: e => { index = +e.target.value; run(home) } },
    hosts.map((r, i) => h('option', { value: i, selected: i === index, text: r[1] }))))
  await inbox(view)
}

// A row is: repository, kind (i, p or x), title, reference, number, author, time.
async function inbox(version) {
  const items = rows(await sumi.service('list', String(index)))
  if (version !== view) return
  const list = el('svc-list')
  const article = h('article', { class: 'svc-article' })
  const search = h('input', { type: 'search', placeholder: t('search'), 'aria-label': t('search'), onInput: draw })
  const tabs = el('svc-tabs')
  head.append(h('label', { class: 'svc-search' }, icon(PATHS.search), search))
  panel.append(tabs, el('svc-columns', list, article))
  let filter = '', selected = null
  for (const [name, value] of [['Inbox', ''], ['Issues', 'i'], ['Pull requests', 'p'], ['Actions', 'x']]) {
    const b = button(name, () => { filter = value; draw() })
    b.dataset.filter = value
    tabs.append(b)
  }
  function back() {
    root.classList.remove('detail')
    selected = null
    article.replaceChildren()
    draw()
  }
  async function read(r, diff = false) {
    const reply = await sumi.service(diff ? 'diff' : 'read', [index, r[1], r[4]].join('\t'))
    const bar = el('svc-articlebar', tool('back', t('back'), back))
    const text = h('div', { class: 'svc-copy', text: reply || t('noText') })
    if (r[1] === 'p') bar.append(button(diff ? t('details') : t('diff'), () => run(() => read(r, !diff))))
    if (diff) {
      const [meta, ...lines] = reply.split('\n'), [file, plus, minus] = meta.split('\t')
      text.className = 'svc-diff'
      text.replaceChildren(el('diff-path', label(file), label(plus, 'added'), label(minus, 'deleted')),
        ...lines.map(line => h('div', { class: line.startsWith('+') ? 'ins' : line.startsWith('-') ? 'del' : line.startsWith('@@') ? 'hunk' : '', text: line || ' ' })))
    }
    selected = r
    root.classList.add('detail')
    article.replaceChildren(bar, h('h2', { text: r[2] }), el('svc-byline', label([r[3], r[5], r[6]].filter(Boolean).join(' · '))), text)
    article.scrollTop = 0
    draw()
  }
  function draw() {
    for (const b of tabs.querySelectorAll('[data-filter]')) b.setAttribute('aria-pressed', String(b.dataset.filter === filter))
    const query = fold(search.value)
    const matching = items.filter(r => (!filter || r[1] === filter) && fold(r.join(' ')).includes(query))
    list.replaceChildren()
    for (const r of matching) {
      const content = [el('gh-' + r[1], icon(PATHS[r[1]] || PATHS.i, 18)),
        el('svc-main', h('strong', { text: r[2] }), label(r[5] + ' · ' + r[6])), label(r[3], 'svc-ref')]
      const item = el('svc-row', button(content, () => run(() => read(r)), 'svc-entry'))
      item.classList.toggle('selected', selected === r)
      list.append(item)
    }
    if (!matching.length) list.append(el('svc-empty', t('empty')))
  }
  draw()
}

sumi.ready().then(hello => {
  texts = TEXTS[hello.language] || TEXTS.en
  document.documentElement.lang = hello.language
  const [reload, account] = root.querySelectorAll('.svc-top > .svc-tool')
  for (const [b, key] of [[reload, 'reload'], [account, 'account']]) {
    b.title = t(key)
    b.setAttribute('aria-label', t(key))
  }
  document.body.append(root)
  run(home)
})
