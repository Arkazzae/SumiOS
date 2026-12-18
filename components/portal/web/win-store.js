// Browse locally. Only ask Cardputer to look up an offer when the user requests an action.
import { get, request } from './api.js'
import { download, packageURL } from './store-package.js'
import { cardChanged } from './device.js'
import { h, icon } from './dom.js'
import { language, locale, t } from './i18n.js'

const url = '/api/store'
const source = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/sumios.json'
const pageSize = 16
const busy = s => ['connecting', 'checking', 'downloading', 'writing'].includes(s)
const command = async (body, signal) => (await request('POST', url, { body, signal })).json()
const fold = s => s.toLowerCase().replaceAll('ł', 'l').normalize('NFD').replace(/\p{M}/gu, '')
const amount = bytes => new Intl.NumberFormat(locale(), { maximumFractionDigits: 1 }).format(bytes / 1024) + ' KiB'
const failure = {
  unknown: 'shopUnknown', stopped: 'shopStopped', no_room: 'shopRoom', cut: 'shopDevice', damaged: 'shopDamaged',
  card_error: 'shopCard', card_foreign: 'shopForeign', library_full: 'shopFull',
}

// Packed GFX paths contain only absolute moves, lines and quadratic curves.
function unpack(parts) {
  if (!Array.isArray(parts)) return ''
  const data = parts.join('')
  if (data.length > 684) return ''
  let raw
  try { raw = atob(data) } catch { return '' }
  let d = ''
  for (let i = 0; i < raw.length;) {
    const b = raw.charCodeAt(i++), op = b >> 6, n = b & 63
    if (!op) return !n && i === raw.length ? d : ''
    const end = i + n * (op === 3 ? 4 : 2)
    if (end > raw.length || !n || (op === 1 && n !== 1)) return ''
    d += ' MLQ'[op]
    while (i < end) d += raw.charCodeAt(i++) + ' '
  }
  return ''
}

// The published index currently has English summaries only. Unknown or revised copy stays verbatim.
const pl = new Map([
  ['A calculator that works like a paper tape', 'Kalkulator z historią obliczeń na taśmie.'],
  ['Events typed in one line, kept as iCalendar files on the card', 'Wpisuj wydarzenia w jednym wierszu. Kalendarz zapisuje pliki iCalendar na karcie.'],
  ['The time in other cities, a timer and a stopwatch', 'Sprawdź godzinę w innych miastach, ustaw minutnik lub włącz stoper.'],
  ['What is on the microSD card, and what fills it', 'Przeglądaj zawartość karty microSD i sprawdzaj, co zajmuje miejsce.'],
  ['Cast by swinging the device, strike at the bite, wind in by leaning', 'Zarzuć wędkę ruchem urządzenia, zatnij przy braniu i zwijaj żyłkę, przechylając Cardputera.'],
  ['A spirit level, on an edge or lying down', 'Sprawdź poziom, kładąc urządzenie płasko lub stawiając je na krawędzi.'],
  ['Keeps the beat, with a tempo you type or tap', 'Wpisz tempo albo wystukaj rytm, który ma odmierzać metronom.'],
  ['Notes and lists to tick off, saved as plain text files', 'Twórz notatki i listy zadań zapisywane w plikach tekstowych.'],
  ['Draw with the arrows, keep every picture as a BMP', 'Rysuj strzałkami i zapisuj obrazy w formacie BMP.'],
  ['Type a link, a Wi-Fi network or a contact and show it to a phone', 'Zamień link, dane sieci Wi-Fi lub kontakt w kod QR do zeskanowania telefonem.'],
  ['Stations from the internet on a dial of covers', 'Wybieraj internetowe stacje radiowe, przeglądając ich okładki.'],
  ['Books in EPUB and TXT from the card', 'Czytaj książki EPUB i TXT z karty microSD.'],
  ['The classic, with a snake that glides', 'Klasyczna gra w węża z płynnym ruchem.'],
])

export function offers(index, api) {
  if (index?.format !== 1 || !Array.isArray(index.apps)) throw Error('catalogue')
  const seen = new Set(), apps = []
  for (const a of index.apps) {
    if (!/^[a-z0-9-]{1,15}$/.test(a?.id ?? '') || seen.has(a.id) || !Array.isArray(a.versions)) continue
    const versions = a.versions.filter(v => Number.isInteger(v?.api) && v.api > 0 &&
      Number.isInteger(v.size) && v.size > 0 && v.size <= 262144 && typeof v.version === 'string' && v.version)
    const v = versions.find(v => v.api <= api) ?? versions[0]
    const name = a.names?.[language()] || a.name
    if (!v || typeof name !== 'string' || !name) continue
    seen.add(a.id)
    const translated = language() === 'pl' ? pl.get(a.summary) : null
    const summary = String(a.summaries?.[language()] ?? translated ?? a.summary ?? '')
    apps.push({ id: a.id, name, summary, version: v.version, api: v.api, size: v.size,
      file: v.file, sha256: v.sha256, path: unpack(v.icon), keys: fold([name, a.name, a.id, summary].join(' ')) })
  }
  return apps
}

export function results(apps, installed, mine, query, sort) {
  const match = fold(query.trim()), order = new Intl.Collator(locale(), { numeric: true })
  return apps.filter(a => (!mine || installed.has(a.id)) && a.keys.includes(match)).sort((a, b) => {
    const names = order.compare(a.name, b.name)
    return [names, -names, a.size - b.size, b.size - a.size][sort] || names
  })
}

async function library() {
  const ids = new Set()
  let offset = 0
  do {
    const data = await get(url + '/installed?offset=' + offset)
    for (const id of data.ids) ids.add(id)
    if (!data.next) break
    if (!Number.isInteger(data.next) || data.next <= offset || data.next > 200) throw Error('offset')
    offset = data.next
  } while (true)
  return ids
}

async function catalogue(status) {
  if (location.hostname === '127.0.0.1' && status.catalog === url + '/catalog') return get(status.catalog)
  const r = await fetch(source, { credentials: 'omit', referrerPolicy: 'no-referrer', redirect: 'error',
    cache: 'no-store', signal: AbortSignal.timeout(20000) })
  if (!r.ok) throw Error('catalogue')
  return r.json()
}

const btn = (label, action, cls = 'btn') => h('button', { type: 'button', class: cls, onClick: action }, label)
const small = text => h('span', { class: 'quiet small', text })
const pair = (key, value) => h('div', {}, h('dt', { text: key }), h('dd', { text: value }))
const tile = a => h('span', { class: 'shop-icon', 'aria-hidden': 'true' },
  a.path ? icon(a.path, { size: 28, box: 256, fill: true }) : a.name[0])
const error = e => t(e.status === 503 ? 'shopBusy' : e.status === 409 ? 'shopChanged' : 'shopLost')

export function makeStore(body) {
  let apps = [], installed = new Set(), current, mine = false, page = 0, disposed = false
  let timer, pending = false, offer, token, deleting = false, api, locked = false
  let usb = false, transfer
  let selecting = false, mineKnown = false, ownSelection = false
  const root = h('div', { class: 'shop' })
  const all = btn('', () => filter(false), ''), own = btn('', () => filter(true), '')
  const refresh = btn(icon('M14 7a6 6 0 1 0-1 4M14 2v5H9'), load, 'ib')
  refresh.title = t('shopRefresh')
  refresh.setAttribute('aria-label', refresh.title)
  const search = h('input', { type: 'search', placeholder: t('shopSearch'), 'aria-label': t('shopSearch'),
    onInput: () => filter(mine) })
  const sort = h('select', { 'aria-label': t('shopSort'), onChange: () => filter(mine) },
    t('shopSorts').map(text => h('option', { text })))
  const list = h('div', { class: 'shop-list' })
  const count = h('span', { role: 'status' })
  const arrow = (step, key, d) => h('button', { type: 'button', class: 'ib', 'aria-label': t(key),
    onClick: () => { page += step; current = null; show() } }, icon(d))
  const prev = arrow(-1, 'shopPrev', 'M10 3L5 8l5 5'), next = arrow(1, 'shopNext', 'M6 3l5 5-5 5')
  const pager = h('div', { class: 'shop-pager' }, prev, count, next)
  const tabs = h('div', { class: 'shop-tabs' }, all, own, refresh)
  const controls = h('div', { class: 'shop-search' }, h('label', {},
    icon('M11 10l4 4M12 6.5a5 5 0 1 1-10 0 5 5 0 0 1 10 0'), search), sort)
  const side = h('div', { class: 'shop-side' }, tabs, controls, list, pager)
  const detail = h('div', { class: 'shop-detail' })
  const back = btn([icon('M10 3L5 8l5 5'), t('shopList')], goBack, 'btn quiet-btn shop-back')
  const content = h('div', { class: 'shop-content' })
  const status = h('div', { role: 'status', class: 'shop-state' })
  detail.append(back, content)
  root.append(side, detail)
  body.append(root)
  function filter(ownOnly) {
    mine = ownOnly
    page = 0
    current = null
    show()
  }
  function goBack() {
    root.classList.remove('focus-app')
    list.querySelector('[aria-current=true]')?.focus()
  }
  function show() {
    const matches = results(apps, installed, mine, search.value, sort.selectedIndex)
    const pages = Math.ceil(matches.length / pageSize)
    page = Math.max(0, Math.min(page, pages - 1))
    const rows = matches.slice(page * pageSize, (page + 1) * pageSize)
    if (!rows.includes(current)) current = rows[0]
    const tab = (b, text, n, on) => {
      b.replaceChildren(t(text), small(n))
      b.setAttribute('aria-pressed', String(on))
    }
    tab(all, 'shopAll', apps.length, !mine)
    own.disabled = !mineKnown
    tab(own, 'shopMine', mineKnown ? apps.filter(a => installed.has(a.id)).length : '–', mine)
    count.textContent = (page + 1) + ' / ' + pages
    pager.hidden = pages < 2
    prev.disabled = page === 0
    next.disabled = page + 1 >= pages
    list.replaceChildren(...rows.map(a => {
      const row = btn([tile(a), h('span', {}, h('strong', { text: a.name }), small(amount(a.size))),
        installed.has(a.id) ? h('span', { title: t('shopInstalled') },
          icon('M2 8l4 4 8-8', { stroke: 2 }), h('span', { class: 'sr', text: t('shopInstalled') })) : null],
      () => {
        current = a
        for (const b of list.children) b.setAttribute('aria-current', String(b === row))
        root.classList.add('focus-app')
        describe()
      }, 'shop-row')
      row.setAttribute('aria-current', String(a === current))
      return row
    }))
    list.scrollTop = 0
    if (!current) list.append(h('p', { class: 'quiet', text: t(mine && !search.value ? 'shopNone' : 'shopEmpty') }))
    describe()
  }
  function describe() {
    offer = null
    deleting = false
    const a = current
    content.replaceChildren()
    detail.scrollTop = 0
    status.replaceChildren()
    if (!a) return goBack()
    const old = !usb && a.api > api && !installed.has(a.id)
    content.append(h('div', { class: 'shop-head' }, tile(a), h('div', {}, h('h2', { text: a.name }),
      small(t('shopVersion') + ' ' + a.version + ' · ' + a.id))),
    h('p', { text: a.summary }), h('dl', {}, pair(t('shopFile'), amount(a.size)),
      pair(t('shopCopy'), amount(Math.ceil(a.size / 65536) * 65536)), pair('SumiOS API', a.api)), status)
    if (old) status.append(t('shopOld'))
    else status.append(btn(t(installed.has(a.id) ? 'shopManage' : 'shopInstall') + '…', select, 'btn white'),
      small(t(usb ? 'shopUSB' : 'shopVerify')))
  }
  function lock(value) {
    locked = side.inert = back.disabled = value
  }
  async function release() {
    if (!ownSelection || pending) return
    ownSelection = false
    try { await command((selecting ? 'stop ' : 'close ') + token) } catch { /* The lease also expires. */ }
  }
  async function reset() {
    offer = null
    status.replaceChildren()
    await release()
    if (disposed) return
    lock(false)
    describe()
  }
  function problem(message) {
    if (disposed) return
    ownSelection = ownSelection && !pending
    pending = false
    release()
    offer = null
    lock(false)
    status.replaceChildren(h('span', { role: 'alert', text: message }), btn(t('shopRefresh'), load))
    status.scrollIntoView({ block: 'nearest' })
  }
  function review() {
    const a = offer, remove = deleting || a.state === 'installed'
    const label = remove ? 'shopRemove' : a.state === 'update' ? 'shopUpdate' : 'shopInstall'
    const target = a.card ? 'microSD' : t('shopFlash')
    const note = remove ? (a.card ? 'shopDeleteSD' : 'shopDelete') : a.card ? 'shopSD' : 'shopLocal'
    const buttons = h('div', { class: 'shop-actions' }, btn(t('cancel'), reset))
    if (a.state === 'update' && !remove)
      buttons.append(btn(t('shopRemove') + '…', () => { deleting = true; review() }))
    buttons.append(btn(t(label), () => apply(remove), remove ? 'btn danger' : 'btn white'))
    status.replaceChildren(h('strong', { text: a.name + ' · ' + target + (usb ? ' · USB' : '') }),
      usb && !remove ? h('span', { text: t('shopTrusted', { version: a.version, size: amount(a.size) }) }) : '',
      a.have ? small(t('shopHave') + ' · ' + a.have) : '', t(note), buttons)
    buttons.firstChild.focus({ preventScroll: true })
    status.scrollIntoView({ block: 'nearest' })
  }
  async function select() {
    if (locked || disposed) return
    lock(true)
    status.replaceChildren(t('shopCheck'))
    try {
      const s = await command('select ' + current.id)
      ownSelection = true
      token = s.token
      await track(s)
    } catch (e) { problem(error(e)) }
  }
  async function apply(remove) {
    if (!offer || pending || disposed) return
    pending = true
    deleting = remove
    if (usb && !remove) return sendPackage()
    status.replaceChildren(t('shopWriting'))
    try {
      await track(await command((remove ? 'remove ' : 'install ') + offer.id + ' ' + token))
    } catch (e) {
      // A lost response may follow a committed write. Never replay a mutation.
      if (e.status === 409 || e.status === 503) {
        ownSelection = pending = false
        return problem(error(e))
      }
      try { await track(await get(url)) } catch { problem(t('shopLost')) }
    }
  }
  async function sendPackage() {
    const a = offer, controller = new AbortController()
    transfer = controller
    const { signal } = controller
    const progress = h('progress', { max: a.size })
    const label = h('span', { text: t('shopFetch') })
    const stop = btn(t('shopStop'), () => { stop.disabled = true; controller.abort() })
    status.replaceChildren(label, progress, stop)
    status.scrollIntoView({ block: 'nearest' })
    let started = false, sent = 0
    const update = () => {
      progress.value = sent
      label.textContent = t('shopSend', { done: amount(sent), total: amount(a.size) })
    }
    const deadline = () => setTimeout(() => controller.abort('timeout'), 30000)
    let timeout = deadline()
    try {
      const data = await download(a, signal)
      clearTimeout(timeout)
      signal.throwIfAborted()
      timeout = deadline()
      update()
      started = true
      const s = await command('install ' + a.id + ' ' + token, signal)
      if (!s.usb || s.id !== a.id || s.token !== token || s.state !== 'downloading') return await track(s)
      const path = url + '/package?id=' + a.id + '&token=' + token + '&offset='
      while (sent < data.length) {
        const part = data.subarray(sent, sent + 2048)
        for (let retry = 0; ; retry++) {
          signal.throwIfAborted()
          try {
            const response = await request('PUT', path + sent, { body: part, signal })
            const ack = await response.json()
            if (ack.next !== sent + part.length) throw Error('offset')
            break
          } catch (e) {
            // Only an explicit busy response means the chunk was never accepted.
            if (e.status !== 503 || retry >= 150) throw e
            await new Promise(resolve => setTimeout(resolve, 100))
          }
        }
        clearTimeout(timeout)
        timeout = deadline()
        sent += part.length
        update()
      }
      clearTimeout(timeout)
      transfer = null
      status.replaceChildren(t('shopWriting'))
      await track(await get(url))
    } catch (e) {
      // Never replay a command or an unacknowledged PUT after a network error.
      const cancelled = signal.aborted && signal.reason !== 'timeout'
      if (started && sent < a.size) {
        try { await command('stop ' + token) } catch { /* The last block may already be committed. */ }
      }
      if (started && !disposed) {
        try {
          const s = await get(url)
          if (s.token === token && s.why === 'stopped' && !cancelled) {
            pending = false
            return problem(t('shopUSBError'))
          }
          if (s.token === token && ['failed', 'writing', 'done'].includes(s.state)) return await track(s)
        } catch { /* Show the interruption and let the user check the device. */ }
      }
      pending = false
      if (disposed) return release()
      if (cancelled) return problem(t('shopUSBStopped'))
      if (!started) return problem(t(e.message === 'damaged' ? 'shopDamaged' : 'shopFetchError'))
      problem(e.status === 409 || e.status === 503 ? error(e) : t('shopUSBError'))
    } finally {
      clearTimeout(timeout)
      transfer = null
    }
  }
  async function track(s) {
    selecting = ['connecting', 'checking'].includes(s.state)
    if (disposed) return release()
    if (!!s.usb !== usb || s.state === 'busy' || s.id !== current.id || !token || s.token !== token) {
      ownSelection = pending = false
      return problem(t(s.state === 'busy' ? 'shopBusy' : 'shopChanged'))
    }
    if (busy(s.state)) {
      if (!pending && !selecting) {
        ownSelection = false
        return problem(t('shopBusy'))
      }
      if (s.state === 'downloading') {
        const stop = btn(t('shopStop'), async () => {
          stop.disabled = true
          try { await command('stop ' + token) } catch { /* The next status is authoritative. */ }
        })
        const message = usb ? t('shopSend', { done: amount(s.done), total: amount(s.total) }) :
          t('shopDownloading') + ' · ' + amount(s.done) + ' / ' + amount(s.total)
        status.replaceChildren(message,
          h('progress', { max: s.total || 1, value: s.done }), stop)
      } else status.replaceChildren(t(s.state === 'writing' ? 'shopWriting' : 'shopCheck'))
      timer = setTimeout(async () => {
        try { await track(await get(url)) } catch (e) { problem(error(e)) }
      }, 500)
      return
    }
    const acted = pending
    pending = false
    if (usb && s.why === 'unknown') return problem(t('shopUnknown'))
    if (usb && s.why === 'stopped') return problem(t('shopUSBStopped'))
    if (usb && (s.why === 'cut' || ['offline', 'unreachable'].includes(s.state))) return problem(t('shopUSBError'))
    if (s.state === 'failed') return problem(t(failure[s.why] || 'shopFailed'))
    if (['offline', 'unreachable'].includes(s.state)) return problem(t('shopDevice'))
    if (s.state === 'done' && acted) {
      await release()
      cardChanged('/apps')
      installed = await library()
      mineKnown = true
      if (offer && installed.has(current.id) === deleting) return problem(t('shopLost'))
      if (disposed) return
      lock(false)
      const before = current
      show()
      if (current === before) status.prepend(h('strong', { text: t('shopDone') }))
      return
    }
    const a = s.apps?.find(a => a.id === current.id)
    if (acted || s.state !== 'ready' || !a || !s.token) return problem(t('shopChanged'))
    const changed = a.version !== current.version || a.size !== current.size || a.api !== current.api
    if (usb) {
      // HEAD can already list a newer version. Only offer the exact package trusted by this firmware.
      if (!packageURL(a) || !Number.isInteger(a.api) || a.api < 1 || a.api > api) return problem(t('shopUnknown'))
      if (a.version === current.version && (changed || a.file !== current.file || a.sha256 !== current.sha256))
        return problem(t('shopUnknown'))
    } else if (changed) return problem(t('shopChanged'))
    if (a.card_error || a.card_foreign) return problem(t(a.card_foreign ? 'shopForeign' : 'shopCard'))
    if (!['installed', 'update', 'new'].includes(a.state)) return problem(t('shopOld'))
    offer = a
    token = s.token
    review()
  }
  async function load() {
    lock(true)
    pending = false
    body.replaceChildren(h('div', { class: 'shop-loading', role: 'status' }, t('shopWait')))
    let s
    try {
      s = await get(url)
      api = s.api
      usb = s.usb === true
      mineKnown = false
      installed = new Set()
      try {
        installed = await library()
        mineKnown = true
      } catch (e) { if (e.status !== 503) throw e }
      apps = offers(await catalogue(s), api)
    } catch (e) {
      if (!disposed) body.replaceChildren(h('div', { class: 'shop-loading', role: 'alert' },
        e.status !== undefined ? error(e) : t('shopOffline'), btn(t('shopRefresh'), load)))
      return
    }
    if (disposed) return
    body.replaceChildren(root)
    root.classList.remove('focus-app')
    lock(false)
    filter(false)
    if (busy(s.state) && s.id && apps.some(a => a.id === s.id)) {
      search.value = ''
      const order = results(apps, installed, false, '', sort.selectedIndex)
      current = apps.find(a => a.id === s.id)
      page = Math.floor(order.indexOf(current) / pageSize)
      show()
      ownSelection = true
      pending = ['downloading', 'writing'].includes(s.state)
      token = s.token
      root.classList.add('focus-app')
      lock(true)
      await track(s)
    }
  }
  root.addEventListener('keydown', e => {
    if (e.key === 'Escape' && offer && !pending) reset()
    else if (e.key === 'Escape' && !locked) goBack()
  })
  load()
  return { dispose() {
    disposed = true
    clearTimeout(timer)
    transfer?.abort()
    release()
  } }
}
