// The browser has the internet and Cardputer has not. This window reads the public catalogue, downloads
// the package that the owner chose and sends it over the cable. Cardputer decides what it takes: the
// version, size and SHA-256 of an offer come from its trusted package list. Without the catalogue
// the window still lists its apps, removes them and adds one from a file on the card.
import { get, q, request } from './api.js'
import { devStore, download, packageURL, revision, signedList, storeRoot } from './store-package.js'
import { deviceApps, deviceIcon, unpack } from './device-app.js'
import { cardChanged } from './device.js'
import { h, icon } from './dom.js'
import { EN, errorText, fold, language, locale, t } from './i18n.js'
import { hint, moveInList } from './shortcuts.js'

const url = '/api/store'
const pageSize = 16
const command = async (body, signal, version) => {
  const path = devStore && version ? url + '?version=' + q(version) : url
  return (await request('POST', path, { body, signal })).json()
}
const amount = bytes => t('shopSize', { n: new Intl.NumberFormat(locale(), { maximumFractionDigits: 1 }).format(bytes / 1024) })
const failure = {
  unknown: 'shopUnknown', too_new: 'shopOld', too_old: 'shopOlder', stopped: 'shopUSBStopped', cut: 'shopUSBError',
  no_room: 'shopRoom', damaged: 'shopDamaged', card_error: 'shopCard', no_card: 'shopNoCard',
  app: 'e_app',
}
const reason = s => t(s.state === 'failed' ? failure[s.why] ?? 'shopFailed' : 'shopChanged')

// The published index currently has English summaries only. Unknown or revised copy stays verbatim.

export function offers(index, api, services = 65535) {
  if (index?.format !== 1 || !Array.isArray(index.apps)) throw Error('catalogue')
  const seen = new Set(), apps = []
  for (const a of index.apps) {
    if (!/^[a-z0-9-]{1,15}$/.test(a?.id ?? '') || seen.has(a.id) || !Array.isArray(a.versions)) continue
    const versions = a.versions.filter(v => Number.isInteger(v?.api) && v.api > 0 &&
      Number.isInteger(v.size) && v.size > 0 && v.size <= 262144 && typeof v.version === 'string' && v.version)
    const runs = v => v.api === api && (v.needs === undefined ||
      (Number.isInteger(v.needs) && v.needs >= 0 && v.needs <= services))
    const v = versions.find(runs) ?? versions[0]
    const name = a.names?.[language()] || a.name
    if (!v || typeof name !== 'string' || !name) continue
    // An app without an author is official, so one with a broken author is not offered, as on Cardputer.
    const { author = '' } = a
    if ('author' in a && (typeof author !== 'string' || !author || new TextEncoder().encode(author).length > 31)) continue
    seen.add(a.id)
    const key = 'shopSummary_' + a.id
    const translated = EN[key] === a.summary ? t(key) : null
    const summary = String(a.summaries?.[language()] ?? translated ?? a.summary ?? '')
    apps.push({ id: a.id, name, author, summary, incompatible: !runs(v), newerSystem: v !== versions[0] && versions[0].api >= api,
      version: v.version, api: v.api, size: v.size,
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

async function catalogue(sha) {
  if (devStore) {
    const signal = AbortSignal.timeout(30000)
    const body = await signedList(signal, sha)
    await request('POST', url + '?list=1', { body, signal })
  }
  const r = await fetch(storeRoot(sha) + 'sumios.json', { credentials: 'omit', referrerPolicy: 'no-referrer', redirect: 'error',
    cache: 'no-store', signal: AbortSignal.timeout(20000) })
  if (!r.ok) throw Error('catalogue')
  return r.json()
}

// An app that only the device knows. Its package does not say who made it, so neither does the page.
function own(a) {
  const key = 'shopSummary_' + a.id, summary = EN[key] ? t(key) : ''
  return { ...a, summary, path: unpack([a.icon || '']), keys: fold([a.name, a.id, summary].join(' ')) }
}

const btn = (label, action, cls = 'btn') => h('button', { type: 'button', class: cls, onClick: action }, label)
const small = text => h('span', { class: 'quiet small', text })
const pair = (key, value) => h('div', {}, h('dt', { text: key }), h('dd', { text: value }))
const tile = a => deviceIcon(a, 'shop-icon')
const error = e => ['app', 'card', 'missing', 'path'].includes(e.word) ? errorText(e) :
  t(e.status === 503 ? 'shopBusy' : e.status === 409 ? 'shopChanged' : 'shopLost')

export function makeStore(body, _, first) {
  let apps = [], listed = null, installed = new Set(), current, view = 'all', page = 0, disposed = false
  let pending = false, sha, offer, token, deleting = false, api, locked = false, transfer, file
  const added = new Map() // Since the window opened. The device's list may know them only after a restart of the Portal.
  const root = h('div', { class: 'shop' })
  const all = btn('', () => filter('all'), ''), mine = btn('', () => filter('mine'), '')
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
  const tabs = h('div', { class: 'shop-tabs' }, all, mine, discover, refresh)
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
    const some = view === 'discover' ? apps.filter(a => !installed.has(a.id)) : apps
    const matches = results(some, installed, view === 'mine', search.value, sort.selectedIndex)
    const pages = Math.ceil(matches.length / pageSize)
    page = Math.max(0, Math.min(page, pages - 1))
    const rows = matches.slice(page * pageSize, (page + 1) * pageSize)
    if (!rows.includes(current)) current = rows[0]
    const tab = (b, text, n, on) => {
      b.replaceChildren(t(text), small(n))
      b.setAttribute('aria-pressed', String(on))
    }
    const have = apps.filter(a => installed.has(a.id)).length
    mine.hidden = discover.hidden = !listed
    tab(all, 'shopAll', apps.length, view === 'all')
    tab(mine, 'shopMine', have, view === 'mine')
    tab(discover, 'shopDiscover', apps.length - have, view === 'discover')
    count.textContent = (page + 1) + ' / ' + pages
    pager.hidden = pages < 2
    prev.disabled = page === 0
    next.disabled = page + 1 >= pages
    list.replaceChildren(...rows.map(a => {
      const row = btn([tile(a), h('span', {}, h('strong', { text: a.name }), small(a.summary || (a.size ? amount(a.size) : a.id))),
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
    if (!listed) list.append(h('p', { class: 'quiet small', text: t('shopOffline') + ' ' + t('shopAdd') }))
    describe()
  }
  const unmark = () => list.querySelector('[aria-current=true]')?.setAttribute('aria-current', 'false')
  const heading = a => h('div', { class: 'shop-head' }, tile(a), h('div', {}, h('h2', { text: a.name }),
    small([a.author === '' ? t('shopOfficial') : a.author,
      a.version && t('shopVersion') + ' ' + a.version, a.id].filter(Boolean).join(' · '))))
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
    const have = installed.has(a.id)
    if (a.newerSystem) status.append(small(t('shopNewer')))
    if (a.incompatible) {
      status.append(small(t(a.api < api ? 'shopOlder' : 'shopOld')))
      if (!have) return
    }
    status.append(btn(t(have ? 'shopManage' : 'shopInstall') + '…', select, 'btn white'), have ? '' : small(t('shopUSB')))
  }
  function lock(value) {
    locked = side.inert = back.disabled = value
  }
  function reset() {
    offer = null
    lock(false)
    if (!file) return describe()
    root.classList.remove('focus-app')
    show()
  }
  function problem(message) {
    if (disposed) return
    pending = false
    offer = null
    lock(false)
    status.replaceChildren(h('span', { role: 'alert', text: message }), btn(t('shopRefresh'), load))
    status.scrollIntoView({ block: 'nearest' })
  }
  function review() {
    const a = offer, remove = deleting || a.state === 'installed'
    const label = remove ? 'shopRemove' : a.state === 'update' ? 'shopUpdate' : 'shopInstall'
    const card = remove ? a.card : a.to_card
    const note = remove ? (card ? 'shopDeleteSD' : 'shopDelete') : card ? 'shopSD' : 'shopLocal'
    const buttons = h('div', { class: 'shop-actions' }, btn(t('cancel'), reset))
    if (a.state === 'update' && !remove && !file)
      buttons.append(btn(t('shopRemove') + '…', () => { deleting = true; review() }))
    buttons.append(btn(t(label), () => apply(remove), remove ? 'btn danger' : 'btn white'))
    status.replaceChildren(h('strong', { text: (a.name || current.name) + ' · ' + (card ? 'microSD' : t('shopFlash')) }),
      a.sha256 && !remove ? h('span', { text: t('shopTrusted', { version: a.version, size: amount(a.size) }) }) : '',
      a.have ? small(t('shopHave') + ' · ' + a.have) : '',
      t(note) + (remove && a.account ? ' ' + t('shopAccount') : '') + (remove && a.left ? ' ' + t('shopLeft') : ''), buttons)
    buttons.firstChild.focus({ preventScroll: true })
    status.scrollIntoView({ block: 'nearest' })
  }
  async function select() {
    if (locked || disposed) return
    lock(true)
    status.replaceChildren(t('shopCheck'))
    try { offered(await command('select ' + current.id, undefined, current.version)) } catch (e) { problem(error(e)) }
  }
  function offered(s) {
    if (disposed) return
    const a = s.apps?.[0]
    if (s.state !== 'ready' || !a || a.id !== current.id || !s.token) return problem(reason(s))
    if (a.card_error || a.card_foreign) return problem(t(a.card_foreign ? 'shopForeign' : 'shopCard'))
    if (a.api > api) return problem(t('shopOld'))
    if (a.sha256) {
      // The catalogue may be ahead of the list on the device. The same version has to be the same package.
      const same = a.version === current.version
      const why = !packageURL(a, sha) || (same && ['size', 'file', 'sha256'].some(k => a[k] !== current[k])) ? 'shopUnknown' :
        same && current.incompatible ? (current.api < api ? 'shopOlder' : 'shopOld') : ''
      if (why && a.state === 'new') return problem(t(why))
      if (why) Object.assign(a, { state: 'installed', version: a.have }) // It can still be removed.
    }
    offer = a
    token = s.token
    if (!file || a.state !== 'installed') return review()
    lock(false)
    status.replaceChildren(t('shopInstalled'))
  }
  // Nothing is written before the owner has seen what the file is.
  const add = (path, token) => request('POST', url + '?path=' + q(path) + (token ? '&token=' + token : ''))
    .then(r => r.json())
  async function open(path) {
    if (!root.isConnected) return void (first = path) // Still loading.
    if (pending || (locked && !offer)) return
    lock(true)
    offer = null
    root.classList.add('focus-app')
    unmark()
    content.replaceChildren(h('div', { class: 'shop-head' }, h('h2', { text: path.split('/').pop() })), h('p'), status)
    status.replaceChildren(t('shopCheck'))
    try {
      const s = await add(path)
      if (disposed) return
      if (s.state !== 'ready') return problem(reason(s))
      current = s.apps[0]
      about(current)
      file = path
      offered(s)
    } catch (e) { problem(error(e)) }
  }
  async function apply(remove) {
    if (!offer || pending || disposed) return
    pending = true
    deleting = remove
    if (!remove && !file) return send()
    status.replaceChildren(t('shopWriting'))
    // A lost answer may follow a finished write, so this is never sent again.
    try { await finish(await (remove ? command('remove ' + offer.id + ' ' + token, undefined, current.version) : add(file, token))) }
    catch (e) { problem(error(e)) }
  }
  async function send() {
    const a = offer, controller = transfer = new AbortController(), { signal } = controller
    const progress = h('progress', { max: a.size }), label = h('span', { text: t('shopFetch') })
    const stop = btn(t('shopStop'), () => { stop.disabled = true; controller.abort() })
    status.replaceChildren(label, progress, stop)
    status.scrollIntoView({ block: 'nearest' })
    let timeout, begun = false, s
    const alive = () => {
      clearTimeout(timeout)
      timeout = setTimeout(() => controller.abort('timeout'), 30000)
    }
    try {
      alive()
      const data = await download(a, signal, sha)
      alive()
      begun = true
      s = await command('install ' + a.id + ' ' + token, signal, a.version)
      for (let sent = 0, missed = 0; s.token === token && s.state === 'downloading' && sent < a.size;) {
        progress.value = sent
        label.textContent = t('shopSend', { done: amount(sent), total: amount(a.size) })
        try {
          const at = url + '/package?id=' + a.id + '&token=' + token + '&offset=' + sent
          sent = (await (await request('PUT', at, { body: data.subarray(sent, sent + 2048), signal })).json()).next
          missed = 0
        } catch (e) {
          if (signal.aborted || ++missed > 3) throw e
          // The answer was lost, or the piece was. Only the device knows how far it is.
          s = await get(url)
          sent = s.done
        }
        alive()
      }
      status.replaceChildren(t('shopWriting'))
      s = await get(url)
    } catch (e) {
      // The last piece may have been taken all the same. Without this command the device waits 30 s.
      s = begun ? await command('stop ' + token).catch(() => null) : null
      if (s?.state !== 'done') return problem(!begun && !signal.aborted && e.message === 'damaged' ? t('shopDamaged') :
        signal.aborted && signal.reason !== 'timeout' ? t('shopUSBStopped') : !begun ? t('shopFetchError') :
          e.status === undefined ? t('shopUSBError') : error(e))
    } finally {
      clearTimeout(timeout)
      transfer = null
    }
    try { await finish(s) } catch (e) { problem(error(e)) }
  }
  async function finish(s) {
    if (disposed) return
    if (s.state !== 'done' || s.token !== token) return problem(reason(s))
    const before = current
    if (deleting) added.delete(before.id)
    else added.set(before.id, { id: before.id, name: before.name })
    cardChanged('/apps')
    await library()
    if (disposed) return
    if (installed.has(before.id) === deleting) return problem(t('shopLost'))
    pending = false
    lock(false)
    current = apps.find(a => a.id === before.id)
    // An app that was just installed stays selected.
    if (view === 'discover' && current && !deleting) {
      view = 'all'
      page = Math.floor(results(apps, installed, false, search.value, sort.selectedIndex).indexOf(current) / pageSize)
    }
    show()
    const done = h('strong', { text: t('shopDone') })
    if (current?.id === before.id) status.prepend(done)
    else { // Removed, and the catalogue does not have it.
      unmark()
      content.replaceChildren(heading(before), h('p'), done)
    }
  }
  async function library() {
    installed = await deviceApps()
    for (const [id, a] of added) if (!installed.has(id)) installed.set(id, a)
    const known = new Set(listed?.map(a => a.id))
    apps = [...listed ?? [], ...[...installed.values()].filter(a => !known.has(a.id)).map(own)]
  }
  async function load() {
    lock(true)
    pending = false
    body.replaceChildren(h('div', { class: 'shop-loading', role: 'status' }, t('shopWait')))
    try {
      const device = await get(url)
      api = device.api
      sha = await revision()
      listed = await catalogue(sha).then(index => offers(index, api, device.services)).catch(() => null)
      await library()
    } catch (e) {
      if (!disposed) body.replaceChildren(h('div', { class: 'shop-loading', role: 'alert' }, error(e), btn(t('shopRefresh'), load)))
      return
    }
    if (disposed) return
    body.replaceChildren(root)
    root.classList.remove('focus-app')
    lock(false)
    filter('all')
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
      transfer?.abort()
    },
  }
}
