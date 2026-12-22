// Browse locally. Only ask Cardputer to look up an offer when the user requests an action.
// A Cardputer whose Store is `local` has no catalogue: it lists its own apps, removes them and adds
// one from a file on its card.
import { get, q, request } from './api.js'
import { download, packageURL } from './store-package.js'
import { deviceApps, deviceIcon, launchDeviceApp, unpack } from './device-app.js'
import { cardChanged } from './device.js'
import { h, icon } from './dom.js'
import { EN, PL, errorText, fold, language, locale, t } from './i18n.js'
import { hint, moveInList } from './shortcuts.js'

const url = '/api/store'
const source = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/sumios.json'
const pageSize = 16
const busy = s => ['connecting', 'checking', 'downloading', 'writing'].includes(s)
const command = async (body, signal) => (await request('POST', url, { body, signal })).json()
const amount = bytes => new Intl.NumberFormat(locale(), { maximumFractionDigits: 1 }).format(bytes / 1024) + ' KiB'
const failure = {
  unknown: 'shopUnknown', stopped: 'shopStopped', no_room: 'shopRoom', cut: 'shopDevice', damaged: 'shopDamaged',
  card_error: 'shopCard', card_foreign: 'shopForeign', library_full: 'shopFull', no_card: 'shopNoCard',
}

// The published index currently has English summaries only. Unknown or revised copy stays verbatim.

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
    const key = 'shopSummary_' + a.id
    const translated = language() === 'pl' && EN[key] === a.summary ? PL[key] : null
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
const tile = a => deviceIcon(a, 'shop-icon')
const error = e => ['card', 'missing', 'path'].includes(e.word) ? errorText(e) :
  t(e.status === 503 ? 'shopBusy' : e.status === 409 ? 'shopChanged' : 'shopLost')

export function makeStore(body, { openApp }, first) {
  let apps = [], installed = new Set(), current, view = 'all', page = 0, disposed = false
  let timer, pending = false, offer, token, deleting = false, api, locked = false
  let usb = false, transfer, local = false, file
  let selecting = false, mineKnown = false, ownSelection = false
  const root = h('div', { class: 'shop' })
  const all = btn('', () => filter('all'), ''), own = btn('', () => filter('mine'), '')
  const discover = btn('', () => filter('discover'), '')
  const refresh = btn(icon('M14 7a6 6 0 1 0-1 4M14 2v5H9'), load, 'ib')
  hint(refresh, 'shopRefresh', 'store')
  refresh.setAttribute('aria-label', t('shopRefresh'))
  const search = h('input', { type: 'search', placeholder: t('shopSearch'), 'aria-label': t('shopSearch'),
    onInput: () => filter(view) })
  const sort = h('select', { 'aria-label': t('shopSort'), onChange: () => filter(view) },
    t('shopSorts').map(text => h('option', { text })))
  const list = h('div', { class: 'shop-list' })
  const count = h('span', { role: 'status' })
  const arrow = (step, key, d) => h('button', { type: 'button', class: 'ib', 'aria-label': t(key),
    onClick: () => { page += step; current = null; show() } }, icon(d))
  const prev = arrow(-1, 'shopPrev', 'M10 3L5 8l5 5'), next = arrow(1, 'shopNext', 'M6 3l5 5-5 5')
  const pager = h('div', { class: 'shop-pager' }, prev, count, next)
  const tabs = h('div', { class: 'shop-tabs' }, all, own, discover, refresh)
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
  function filter(nextView) {
    view = nextView
    page = 0
    current = null
    show()
  }
  function goBack() {
    root.classList.remove('focus-app')
    list.querySelector('[aria-current=true]')?.focus()
  }
  function show() {
    const catalogue = view === 'discover' ? apps.filter(a => !installed.has(a.id)) : apps
    const matches = results(catalogue, installed, view === 'mine', search.value, sort.selectedIndex)
    const pages = Math.ceil(matches.length / pageSize)
    page = Math.max(0, Math.min(page, pages - 1))
    const rows = matches.slice(page * pageSize, (page + 1) * pageSize)
    if (!rows.includes(current)) current = rows[0]
    const tab = (b, text, n, on) => {
      b.replaceChildren(t(text), small(n))
      b.setAttribute('aria-pressed', String(on))
    }
    const have = apps.filter(a => installed.has(a.id)).length
    own.hidden = discover.hidden = local
    tab(all, 'shopAll', apps.length, view === 'all')
    own.disabled = discover.disabled = !mineKnown
    tab(own, 'shopMine', mineKnown ? have : '–', view === 'mine')
    tab(discover, 'shopDiscover', mineKnown ? apps.length - have : '–', view === 'discover')
    count.textContent = (page + 1) + ' / ' + pages
    pager.hidden = pages < 2
    prev.disabled = page === 0
    next.disabled = page + 1 >= pages
    list.replaceChildren(...rows.map(a => {
      const row = btn([tile(a), h('span', {}, h('strong', { text: a.name }), small(a.summary || (local ? a.id : amount(a.size)))),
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
    if (!current) list.append(h('p', { class: 'quiet', text: t(view === 'mine' && !search.value ? 'shopNone' : 'shopEmpty') }),
      btn(t('shopReset'), () => { search.value = ''; filter('all'); search.focus() }))
    if (local) list.append(h('p', { class: 'quiet small', text: t('shopDevice') + ' ' + t('shopAdd') }))
    describe()
  }
  const unmark = () => list.querySelector('[aria-current=true]')?.setAttribute('aria-current', 'false')
  const heading = a => h('div', { class: 'shop-head' }, tile(a), h('div', {}, h('h2', { text: a.name }),
    small(a.version ? t('shopVersion') + ' ' + a.version + ' · ' + a.id : a.id)))
  const about = a => content.replaceChildren(heading(a), h('p', { text: a.summary || '' }),
    a.size ? h('dl', {}, pair(t('shopFile'), amount(a.size)),
      pair(t('shopCopy'), amount(Math.ceil(a.size / 65536) * 65536)), pair('SumiOS API', a.api)) : '', status)
  function describe() {
    offer = file = null
    deleting = false
    const a = current
    content.replaceChildren()
    detail.scrollTop = 0
    status.replaceChildren()
    if (!a) return goBack()
    about(a)
    if (local) return status.append(btn(t('shopManage') + '…', select, 'btn white'))
    const old = !usb && a.api > api && !installed.has(a.id)
    if (old) status.append(t('shopOld'))
    else {
      if (installed.has(a.id)) status.append(btn([icon('M4 2l9 6-9 6z', { fill: true }), t('shopRun')], run, 'btn primary shop-run'))
      status.append(btn(t(installed.has(a.id) ? 'shopManage' : 'shopInstall') + '…', select, 'btn white'),
        small(t(usb ? 'shopUSB' : 'shopVerify')))
    }
  }
  async function run() {
    if (locked || disposed || !installed.has(current.id)) return
    lock(true)
    status.replaceChildren(t('launcherOpening', { name: current.name }))
    try { await launchDeviceApp(current.id) }
    catch (e) { return problem(t(e.status === 503 ? 'launcherBusy' : 'launcherFailed')) }
    if (disposed) return
    lock(false)
    describe()
    openApp('screen', 'resume')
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
    if (!file) return describe()
    root.classList.remove('focus-app')
    show()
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
    if (a.state === 'update' && !remove && !file)
      buttons.append(btn(t('shopRemove') + '…', () => { deleting = true; review() }))
    buttons.append(btn(t(label), () => apply(remove), remove ? 'btn danger' : 'btn white'))
    status.replaceChildren(h('strong', { text: a.name + ' · ' + target + (usb ? ' · USB' : '') }),
      usb && !remove ? h('span', { text: t('shopTrusted', { version: a.version, size: amount(a.size) }) }) : '',
      a.have ? small(t('shopHave') + ' · ' + a.have) : '',
      t(note) + (remove && a.account ? ' ' + t('shopAccount') : '') + (remove && a.left ? ' ' + t('shopLeft') : ''), buttons)
    buttons.firstChild.focus({ preventScroll: true })
    status.scrollIntoView({ block: 'nearest' })
  }
  async function select() {
    if (locked || disposed) return
    lock(true)
    status.replaceChildren(t('shopCheck'))
    try {
      const s = await command('select ' + current.id)
      ownSelection = !local
      token = s.token
      await track(s)
    } catch (e) { problem(error(e)) }
  }
  // Nothing is written before the owner has seen what the file is.
  const add = (path, token) => request('POST', url + '?path=' + q(path) + (token ? '&token=' + token : ''))
    .then(r => r.json())
  async function open(path) {
    if (!root.isConnected) return void (first = path) // Still loading.
    if (!local || pending || (locked && !offer)) return
    lock(true)
    offer = null
    root.classList.add('focus-app')
    unmark()
    content.replaceChildren(h('div', { class: 'shop-head' }, h('h2', { text: path.split('/').pop() })), h('p'), status)
    status.replaceChildren(t('shopCheck'))
    try {
      const s = await add(path)
      if (s.state === 'failed') return problem(t(failure[s.why] || 'shopFailed'))
      current = s.apps[0]
      about(current)
      file = path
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
      await track(await (file && !remove ? add(file, token) :
        command((remove ? 'remove ' : 'install ') + offer.id + ' ' + token)))
    } catch (e) {
      // A lost response may follow a committed write. Never replay a mutation.
      if (local || e.status === 409 || e.status === 503) {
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
      await mine()
      if (offer && installed.has(current.id) === deleting) return problem(t('shopLost'))
      if (disposed) return
      lock(false)
      const before = current
      current = apps.find(a => a.id === before.id)
      // Keep the new app selected so it can be launched immediately after installation.
      if (view === 'discover' && installed.has(before.id)) {
        view = 'all'
        page = Math.floor(results(apps, installed, false, search.value, sort.selectedIndex).indexOf(before) / pageSize)
      }
      show()
      const done = h('strong', { text: t('shopDone') })
      if (current?.id === before.id) status.prepend(done)
      else if (local) { // Removed, so the list has it no more.
        unmark()
        content.replaceChildren(heading(before), h('p'), done)
      }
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
    } else if (changed && !local) return problem(t('shopChanged'))
    if (a.card_error || a.card_foreign) return problem(t(a.card_foreign ? 'shopForeign' : 'shopCard'))
    if (!['installed', 'update', 'new'].includes(a.state)) return problem(t('shopOld'))
    offer = a
    token = s.token
    if (!file || a.state !== 'installed') return review()
    lock(false)
    status.replaceChildren(t('shopInstalled'))
  }
  async function mine() {
    installed = await (local ? deviceApps() : library())
    mineKnown = true
    if (!local) return
    apps = [...installed.values()].map(a => {
      const key = 'shopSummary_' + a.id, summary = EN[key] ? t(key) : ''
      return { ...a, summary, path: unpack([a.icon || '']), keys: fold([a.name, a.id, summary].join(' ')) }
    })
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
      local = s.local === true
      mineKnown = false
      installed = new Set()
      try { await mine() } catch (e) { if (local || e.status !== 503) throw e }
      if (!local) apps = offers(await catalogue(s), api)
    } catch (e) {
      if (!disposed) body.replaceChildren(h('div', { class: 'shop-loading', role: 'alert' },
        e.status !== undefined ? error(e) : t('shopOffline'), btn(t('shopRefresh'), load)))
      return
    }
    if (disposed) return
    body.replaceChildren(root)
    root.classList.remove('focus-app')
    lock(false)
    filter('all')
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
    if (first) open(first)
    first = null
  }
  const move = key => moveInList([...list.querySelectorAll('.shop-row')], key)
  search.addEventListener('keydown', e => {
    if (e.isComposing || e.ctrlKey || e.metaKey || e.altKey || e.shiftKey || locked) return
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault()
      move(e.key)
    } else if (e.key === 'Enter') {
      e.preventDefault()
      list.querySelector('.shop-row')?.click()
    }
  })
  root.addEventListener('keydown', e => {
    if (e.key === 'Escape' && offer && !pending) reset()
    else if (e.key === 'Escape' && !locked) goBack()
  })
  load()
  const commands = {
    shopSearch() { root.classList.remove('focus-app'); search.focus(); search.select() },
    shopRefresh: () => refresh.click(), keyUp: () => move('ArrowUp'), keyDown: () => move('ArrowDown'),
    keyPrev: () => prev.click(), keyNext: () => next.click(),
  }
  return {
    open,
    get commands() { return !locked && root.isConnected ? commands : null },
    dispose() {
      disposed = true
      clearTimeout(timer)
      transfer?.abort()
      release()
    },
  }
}
