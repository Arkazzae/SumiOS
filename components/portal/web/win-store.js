// The Store. The browser downloads the packages and the pictures from the public catalogue and sends
// the packages to the Cardputer, one at a time. The Cardputer takes only a version, size and SHA-256
// that its own list has. Without the catalogue the window shows what is installed, removes it and adds
// an app from a file on the card.
import { get, q, request } from './api.js'
import { devStore, download, packageURL, revision, signedList, storeRoot } from './store-package.js'
import { deviceApps, deviceIcon, unpack } from './device-app.js'
import { cardChanged } from './device.js'
import { h, icon } from './dom.js'
import { EN, errorText, fold, language, locale, t } from './i18n.js'
import { hint, moveInList } from './shortcuts.js'

const url = '/api/store'
const PAGE = 65536 // An app takes whole pages of flash.
const command = async (body, signal, version) => {
  const path = devStore && version ? url + '?version=' + q(version) : url
  return (await request('POST', path, { body, signal })).json()
}
const amount = bytes => t('shopSize', { n: new Intl.NumberFormat(locale(), { maximumFractionDigits: 1 }).format(bytes / 1024) })
const flash = size => Math.ceil(size / PAGE) * PAGE
const failure = {
  unknown: 'shopUnknown', too_new: 'shopOld', too_old: 'shopOlder', stopped: 'shopUSBStopped', cut: 'shopUSBError',
  no_room: 'shopRoom', damaged: 'shopDamaged', card_error: 'shopCard', no_card: 'shopNoCard',
  app: 'e_app',
}
const reason = s => t(s.state === 'failed' ? failure[s.why] ?? 'shopFailed' : 'shopChanged')
const error = e => ['app', 'card', 'missing', 'path'].includes(e.word) ? errorText(e) :
  t(e.status === 503 ? 'shopBusy' : e.status === 409 ? 'shopChanged' : 'shopLost')
// A failure in words for the owner. `ends` says that the next app would only fail the same way.
class Problem extends Error {
  constructor(text, why = '', ends = false) { super(text); this.why = why; this.ends = ends }
}
const problem = e => e instanceof Problem ? e : new Problem(error(e), e.word, e.word === 'app' || !e.status)

// The shelves in the order of tools/apps/publish.py, as on the device. One that this page does not
// know goes with the tools.
export const CATEGORIES = ['games', 'emulators', 'sound', 'daily', 'knowledge', 'media', 'servers', 'tools']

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
    const { author = '' } = a // Official without one.
    if ('author' in a && (typeof author !== 'string' || !author || new Blob([author]).size > 31)) continue
    seen.add(a.id)
    // The index has English summaries only. An unknown one stays as it is.
    const key = 'shopSummary_' + a.id
    const translated = EN[key] === a.summary ? t(key) : null
    const summary = String(a.summaries?.[language()] ?? translated ?? a.summary ?? '')
    const category = !a.category ? '' : CATEGORIES.includes(a.category) ? a.category : 'tools'
    apps.push({ id: a.id, name, author, summary, category, incompatible: !runs(v),
      newerSystem: v !== versions[0] && versions[0].api >= api,
      version: v.version, api: v.api, size: v.size, sizes: new Map(versions.map(v => [v.version, v.size])),
      file: v.file, sha256: v.sha256, path: unpack(v.icon),
      keys: fold([name, a.name, a.id, summary, category && t('shopCat_' + category)].join(' ')) })
  }
  return apps
}

// As catalog_compare on the device: a version with a suffix is older than the same without one, and
// numbers count by their value.
export function compareVersions(a, b) {
  const [x, y] = [a, b].map(s => { const i = s.indexOf('-'); return i < 0 ? [s, ''] : [s.slice(0, i), s.slice(i + 1)] })
  const [m, n] = [x[0], y[0]].map(s => s.split('.').map(Number))
  for (let i = 0; i < 3; i++) if ((m[i] || 0) !== (n[i] || 0)) return (m[i] || 0) - (n[i] || 0)
  if (!x[1] || !y[1]) return !x[1] - !y[1]
  const parts = s => s.match(/\d+|\D/g), [u, v] = [parts(x[1]), parts(y[1])]
  for (let i = 0; ; i++) {
    if (u[i] === undefined || v[i] === undefined) return (u[i] !== undefined) - (v[i] !== undefined)
    if (u[i] === v[i]) continue
    const d = u[i] - v[i]
    return Number.isNaN(d) ? u[i] < v[i] ? -1 : 1 : d || 0
  }
}

// Every word begins a word of the app's name, id, summary or category. Names come first.
export function results(apps, query) {
  const words = fold(query).split(/\s+/).filter(Boolean)
  const order = new Intl.Collator(locale(), { numeric: true })
  const rank = a => { const at = fold(a.name).indexOf(words[0]); return at < 0 ? 2 : at ? 1 : 0 }
  return apps.filter(a => { const own = a.keys.split(/[^\p{L}\p{N}]+/u); return words.every(w => own.some(k => k.startsWith(w))) })
    .sort((a, b) => rank(a) - rank(b) || order.compare(a.name, b.name))
}

// Two colours behind a picture, as docs/design.md says for a live card: its main hue and one near it,
// dark enough for white text at 7:1. `data` is the picture in RGBA.
export function ground(data) {
  const hues = Array(36).fill(0), pixels = data.length / 4
  for (let i = 0; i < data.length; i += 4) {
    const [r, g, b] = [data[i] / 255, data[i + 1] / 255, data[i + 2] / 255]
    const most = Math.max(r, g, b), chroma = most - Math.min(r, g, b)
    if (chroma <= .12) continue
    const hue = most === r ? (g - b) / chroma + 6 : most === g ? (b - r) / chroma + 2 : (r - g) / chroma + 4
    hues[Math.floor(hue * 6) % 36] += chroma / pixels
  }
  if (hues.reduce((a, b) => a + b) < .025) return ['#262930', '#1d2026']
  const peaks = hues.map((n, hue) => [n, hue]).filter(([n]) => n).sort((a, b) => b[0] - a[0])
  let main = peaks[0][1]
  // Brown is no good ground: the next hue takes its place if there is enough of it.
  if (main >= 1 && main <= 6) main = peaks.find(([n, hue]) => hue > 6 && n > .3 * peaks[0][0])?.[1] ?? main
  const apart = (a, b) => Math.min((a - b + 36) % 36, (b - a + 36) % 36)
  const near = peaks.find(([, hue]) => hue !== main && apart(hue, main) <= 4)?.[1] ?? main
  return [dark(main, .085), dark(near, .05)]
}
function dark(hue, limit) {
  for (let l = .5; ; l -= .005) {
    const rgb = [0, 8, 4].map(n => {
      const k = (n + (hue + .5) / 3) % 12
      return l - .55 * l * Math.max(-1, Math.min(k - 3, 9 - k, 1))
    })
    const [r, g, b] = rgb.map(c => c <= .03928 ? c / 12.92 : ((c + .055) / 1.055) ** 2.4)
    if (.2126 * r + .7152 * g + .0722 * b <= limit)
      return '#' + rgb.map(c => Math.round(255 * c).toString(16).padStart(2, '0')).join('')
  }
}

async function catalogue(sha) {
  if (devStore) {
    const signal = AbortSignal.timeout(30000)
    const body = await signedList(signal, sha)
    await request('POST', url + '?list=1', { body, signal })
  }
  return published('sumios.json', sha, 20000)
}
async function published(name, sha, ms) {
  const r = await fetch(storeRoot(sha) + name, { credentials: 'omit', referrerPolicy: 'no-referrer', redirect: 'error',
    cache: 'no-store', signal: AbortSignal.timeout(ms) })
  if (!r.ok) throw Error('catalogue')
  return r.json()
}

const ids = list => Array.isArray(list) ? list.filter(id => typeof id === 'string') : []
const btn = (label, action, cls = 'btn', more = {}) => h('button', { type: 'button', class: cls, onClick: action, ...more }, label)
const line = (text, cls) => h('small', { class: cls, text })
const LOUPE = 'M11 10l4 4M12 6.5a5 5 0 1 1-10 0 5 5 0 0 1 10 0', BACK = 'M10 3L5 8l5 5', ON = 'M6 3l5 5-5 5', TICK = 'M3 8.5l3.2 3.2L13 5'
const calm = () => matchMedia('(prefers-reduced-motion: reduce)').matches

export function makeStore(body, { frame }, first) {
  // The device and the catalogue.
  let api, sha, listed = null, shown = {}, icons = {}, featured = [], fresh = null
  let apps = new Map(), installed = new Map(), picks = [], ready = false, disposed = false
  const added = new Map() // Since the window opened. The device's list may know them only after a restart of the Portal.
  // The packages on their way. `batch` is what began together, for one share of the whole.
  let queue = [], job = null, batch = null, changing = false
  const failed = new Map(), updated = new Set()
  // The page that shows, the app over it, and where each page was scrolled.
  const at = { page: 'discover', app: null, file: null, from: 'discover', sort: 0, hide: false }
  const kept = new Map(), grounds = new Map()

  const root = h('div', { class: 'shop' })
  const search = h('input', { type: 'search', placeholder: t('shopSearch'), 'aria-label': t('shopSearch'),
    onInput: () => { at.app = at.file = null; draw(); main.scrollTop = 0 } })
  const refresh = btn(icon('M14 7a6 6 0 1 0-1 4M14 2v5H9'), load, 'ib', { 'aria-label': t('shopRefresh') })
  hint(refresh, 'shopRefresh', 'store')
  const nav = h('nav', { class: 'shop-nav', 'aria-label': t('store') })
  const sending = h('div', { class: 'shop-send', hidden: true })
  const main = h('div', { class: 'shop-main', tabindex: '-1' })
  const toast = h('div', { class: 'shop-toast', role: 'status', hidden: true })
  const side = h('div', { class: 'shop-side' }, nav, sending)
  const find = h('div', { class: 'shop-find' }, h('label', {}, icon(LOUPE), search), refresh)
  root.append(h('div', { class: 'shop-frame' }, side, h('div', { class: 'shop-page' }, find, main)), toast)
  frame({ bar: find, side })

  const order = new Intl.Collator(locale(), { numeric: true }), byName = (a, b) => order.compare(a.name, b.name)
  const sizeOf = a => a.sizes?.get(installed.get(a.id)?.version) ?? a.size ?? 0
  const sorts = [byName, (a, b) => byName(b, a), (a, b) => sizeOf(a) - sizeOf(b) || byName(a, b), (a, b) => sizeOf(b) - sizeOf(a) || byName(a, b)]
  const all = () => [...apps.values()].sort(byName)
  const shelf = id => all().filter(a => a.category === id)
  const due = a => !!a.version && !a.incompatible && installed.has(a.id) && !!installed.get(a.id).version &&
    compareVersions(a.version, installed.get(a.id).version) > 0
  const updates = () => all().filter(due)
  const count = n => t('shopCount', { n })
  const whole = list => list.reduce((n, a) => n + a.size, 0)
  const busy = id => job?.id === id || queue.includes(id)

  // An app that only the device knows, without its author.
  function own(a) {
    const key = 'shopSummary_' + a.id, summary = EN[key] ? t(key) : ''
    return { id: a.id, name: a.name, summary, category: '', path: unpack([a.icon || '']), keys: fold([a.name, a.id, summary].join(' ')) }
  }
  function gather() {
    apps = new Map((listed ?? []).map(a => [a.id, a]))
    for (const a of installed.values()) if (!apps.has(a.id)) apps.set(a.id, own(a))
  }

  // --- The packages, one at a time ---

  function start(list) {
    list = list.filter(id => !busy(id) && apps.has(id))
    if (!list.length || changing || disposed) return
    for (const id of list) failed.delete(id)
    toast.hidden = true
    batch ??= { ids: [], done: 0, sent: 0, cut: 0 }
    batch.ids.push(...list)
    queue.push(...list)
    if (job) draw()
    else run()
  }
  async function run() {
    while (queue.length && !disposed) {
      const a = apps.get(queue.shift())
      job = { id: a.id, sent: 0, size: a.size, update: installed.has(a.id), stop: new AbortController() }
      draw()
      let why = null
      try { put({ id: a.id, name: a.name, version: await carry(a, job) }) } catch (e) { why = problem(e) }
      if (disposed) return
      const update = job.update
      batch.done++
      batch.sent += a.size
      batch.cut = why?.why === 'cut' ? batch.cut + 1 : 0
      job = null
      if (!why) {
        if (update) updated.add(a.id)
        cardChanged('/apps')
      } else if (why.why === 'stopped') {
        queue = []
        batch = null
        say(update ? t('shopStays', { name: a.name, version: installed.get(a.id)?.version }) : t('shopEnded', { name: a.name }))
        return draw()
      } else {
        failed.set(a.id, why)
        // As on the device, two downloads cut in a row say that the network is gone. The rest stays on
        // the list of updates.
        if (why.ends || batch.cut === 2) queue = []
      }
    }
    const list = batch.ids, bad = list.filter(id => failed.has(id)), n = batch.done - bad.length
    batch = null
    if (bad.length) say(n ? t('shopSome', { n, total: list.length, name: apps.get(bad[0]).name }) : failed.get(bad[0]).message, true)
    else say(list.length > 1 ? t('shopAllReady', { n }) : t('shopReady', { name: apps.get(list[0]).name }))
    draw()
  }
  function put(a) {
    added.set(a.id, a)
    installed.set(a.id, { ...installed.get(a.id), ...a })
    gather()
  }
  // What the device offers for the app, after checking that it is the package of the catalogue.
  async function offer(a, signal) {
    const s = await command('select ' + a.id, signal, a.version), o = s.apps?.[0]
    if (s.state !== 'ready' || !o || o.id !== a.id || !s.token) throw new Problem(reason(s), s.why)
    if (o.card_error || o.card_foreign) throw new Problem(t(o.card_foreign ? 'shopForeign' : 'shopCard'))
    if (o.api > api) throw new Problem(t('shopOld'))
    if (!o.sha256) throw new Problem(t('shopUnknown'))
    // The catalogue may be ahead of the list on the device. The same version has to be the same package.
    const same = o.version === a.version
    if (!packageURL(o, sha) || (same && ['size', 'file', 'sha256'].some(k => o[k] !== a[k]))) throw new Problem(t('shopUnknown'))
    if (same && a.incompatible) throw new Problem(t(a.api < api ? 'shopOlder' : 'shopOld'))
    return { ...o, token: s.token }
  }
  // Returns the version that is there now.
  async function carry(a, j) {
    const { signal } = j.stop
    let timeout, begun = false, o, s
    const alive = () => {
      clearTimeout(timeout)
      timeout = setTimeout(() => j.stop.abort('timeout'), 30000)
    }
    try {
      alive()
      o = await offer(a, signal)
      alive()
      j.size = o.size
      const data = await download(o, signal, sha)
      alive()
      begun = true
      s = await command('install ' + a.id + ' ' + o.token, signal, o.version)
      for (let missed = 0; s.token === o.token && s.state === 'downloading' && j.sent < o.size;) {
        tick()
        try {
          const to = url + '/package?id=' + a.id + '&token=' + o.token + '&offset=' + j.sent
          j.sent = (await (await request('PUT', to, { body: data.subarray(j.sent, j.sent + 2048), signal })).json()).next
          missed = 0
        } catch (e) {
          if (signal.aborted || ++missed > 3) throw e
          // The answer was lost, or the piece was. Only the device knows how far it is.
          s = await get(url)
          j.sent = s.done
        }
        alive()
      }
      tick()
      s = await get(url)
    } catch (e) {
      // The last piece may have been taken all the same. Without this command the device waits 30 s.
      s = begun ? await command('stop ' + o.token).catch(() => null) : null
      if (s?.state !== 'done') {
        if (signal.aborted && signal.reason !== 'timeout') throw new Problem(t('shopUSBStopped'), 'stopped')
        if (e instanceof Problem) throw e
        if (!o && e.status !== undefined) throw e
        if (begun && e.status) throw e
        if (!begun && !signal.aborted && e.message === 'damaged') throw new Problem(t('shopDamaged'))
        throw begun ? new Problem(t('shopUSBError'), '', true) : new Problem(t('shopFetchError'), 'cut')
      }
    } finally {
      clearTimeout(timeout)
    }
    if (s.state !== 'done' || s.token !== o.token) throw new Problem(reason(s), s.why, s.why === 'app')
    return o.version
  }
  function stop() {
    queue = []
    job?.stop.abort('stopped')
  }
  const share = () => Math.min(100, Math.floor(100 * job.sent / job.size))
  const percent = () => Math.min(100, Math.floor(100 * (batch.sent + job.sent) / Math.max(1, whole(batch.ids.map(id => apps.get(id))))))
  const sent = () => t('shopSend', { done: amount(job.sent), total: amount(job.size) })
  // While a package travels only the numbers change.
  function tick() {
    if (disposed) return
    for (const el of root.querySelectorAll('[data-act="' + job.id + '"]')) {
      el.firstChild.data = share() + '%'
      el.lastChild.style.width = share() + '%'
    }
    for (const el of root.querySelectorAll('[data-sent]')) el.textContent = sent()
    for (const el of root.querySelectorAll('[data-whole]')) el.style.width = percent() + '%'
    for (const el of root.querySelectorAll('[data-percent]')) el.textContent = percent() + '%'
  }

  // --- Taking an app away ---

  async function remove(a) {
    if (job || changing || disposed) return
    changing = true
    draw()
    try {
      const s = await command('select ' + a.id, undefined, a.version), o = s.apps?.[0]
      if (disposed) return
      if (s.state !== 'ready' || !o || o.id !== a.id || !s.token || !o.have) throw new Problem(reason(s))
      if (o.card_error || o.card_foreign) throw new Problem(t(o.card_foreign ? 'shopForeign' : 'shopCard'))
      const size = amount(flash(sizeOf(a) || o.size))
      if (!await ask(t('shopAsk', { name: a.name }), [t(o.card ? 'shopDeleteSD' : 'shopDelete', { size }),
        o.account && t('shopAccount'), o.left && t('shopLeft')].filter(Boolean).join(' '))) return
      const { state, token, why } = await command('remove ' + a.id + ' ' + s.token, undefined, a.version)
      if (state !== 'done' || token !== s.token) throw new Problem(reason({ state, why }))
      for (const known of [added, installed, failed, updated]) known.delete(a.id)
      gather()
      cardChanged('/apps')
      const waits = [...failed].find(([, e]) => e.why === 'no_room')
      say(waits ? t('shopRemovedRetry', { name: a.name, other: apps.get(waits[0]).name }) : t('shopRemoved', { name: a.name }))
      if (at.app === a.id && !apps.has(a.id)) at.app = null
    } catch (e) {
      if (!disposed) say(problem(e).message, true)
    } finally {
      changing = false
      if (!disposed) draw()
    }
  }
  function ask(title, text) {
    return new Promise(done => {
      const dialog = h('dialog', { class: 'shop-ask', 'aria-labelledby': 'shop-ask', onClose: () => { dialog.remove(); done(dialog.returnValue === 'yes') } },
        h('h2', { id: 'shop-ask', text: title }), h('p', { text }),
        h('form', { method: 'dialog' }, h('button', { class: 'btn', value: '' }, t('cancel')), h('button', { class: 'btn danger', value: 'yes' }, t('shopRemove'))))
      root.append(dialog)
      dialog.showModal()
    })
  }

  // --- An app from a file on the card ---

  const add = (path, token) => request('POST', url + '?path=' + q(path) + (token ? '&token=' + token : '')).then(r => r.json())
  // Nothing is written before the owner has seen what the file is.
  async function open(path) {
    if (!ready) return void (first = path) // Still loading.
    if (job || changing) return say(t('shopBusy'), true)
    const f = at.file = { path, name: path.split('/').pop(), says: t('shopCheck') }
    at.app = null
    changing = true
    draw()
    main.scrollTop = 0
    try {
      const s = await add(path), o = s.apps?.[0]
      if (s.state !== 'ready' || !o) throw new Problem(reason(s))
      f.app = o
      f.token = s.token
      f.says = o.state === 'installed' ? t('shopInstalled') : o.api > api || o.state === 'too_new' ? t('shopOld') : ''
    } catch (e) { f.bad = problem(e).message }
    changing = false
    if (!disposed) draw()
  }
  async function accept(f) {
    changing = true
    f.says = t('shopWriting')
    draw()
    try {
      // A lost answer may follow a finished write, so this is never sent again.
      const s = await add(f.path, f.token)
      if (s.state !== 'done' || s.token !== f.token) throw new Problem(reason(s))
      put({ id: f.app.id, name: f.app.name, version: f.app.version })
      failed.delete(f.app.id)
      cardChanged('/apps')
      say(t('shopReady', { name: f.app.name }))
      if (at.file === f) { at.file = null; at.app = f.app.id }
    } catch (e) { f.bad = problem(e).message }
    changing = false
    if (!disposed) draw()
  }

  // --- Parts of the pages ---

  let quiet
  function say(text, bad) {
    toast.textContent = text
    toast.hidden = false
    toast.classList.toggle('bad', !!bad)
    clearTimeout(quiet)
    quiet = setTimeout(() => { toast.hidden = true }, bad ? 8000 : 4500)
  }
  const ico = (a, size = '') => icons[a.id]
    ? h('span', { class: 'shop-ico ' + size, 'aria-hidden': 'true' }, h('img', { src: 'data:image/svg+xml,' + encodeURIComponent(icons[a.id]), alt: '' }))
    : deviceIcon(a, 'shop-ico ' + size)
  const shots = a => ids(shown[a.id]?.[language()] ?? shown[a.id]?.en).filter(path => /^(pictures\/)?[a-z0-9-]+\.png$/.test(path))
  // A screen of the app from the catalogue, or its icon while there is none.
  function pic(a, i = 0, alt = '', tinted) {
    const box = h('span', { class: 'shop-pic', 'data-pic': a.id }), path = shots(a)[i]
    if (!path) return box.append(ico(a)), box
    box.append(h('img', { src: storeRoot(sha) + 'apps/' + a.id + '/' + path, alt, crossorigin: 'anonymous', referrerpolicy: 'no-referrer',
      loading: tinted ? 'eager' : 'lazy', decoding: 'async', width: 240, height: 135,
      onLoad: e => tinted && tint(tinted, a, e.target), onError: () => box.replaceChildren(ico(a)) }))
    return box
  }
  function tint(el, a, img) {
    if (!grounds.has(a.id)) {
      const canvas = h('canvas', { width: 80, height: 45 }), context = canvas.getContext('2d')
      context.drawImage(img, 0, 0, 80, 45)
      try { grounds.set(a.id, ground(context.getImageData(0, 0, 80, 45).data)) } catch { return }
    }
    grounds.get(a.id).forEach((colour, i) => el.style.setProperty('--g' + (i + 1), colour))
  }

  // What can be done with the app, or what it is.
  function act(a, big, soft) {
    let label, run = () => start([a.id]), white = big, fill
    if (job?.id === a.id) { fill = share(); label = fill + '%'; white = false }
    else if (queue.includes(a.id)) { label = t('shopQueued'); white = false }
    else if (failed.has(a.id)) { label = t('shopRetry'); white = false }
    else if (due(a)) label = t('shopUpdate')
    else if (installed.has(a.id)) return h('span', { class: 'shop-have' }, icon(TICK, { stroke: 2 }), t('shopInstalled'))
    else if (a.incompatible) return null
    else label = t('shopInstall')
    return h('button', { type: 'button', class: 'btn shop-act' + (big ? ' big' : '') + (white ? ' white' : '') + (soft ? ' soft' : ''),
      disabled: busy(a.id) || changing, 'aria-label': label + ': ' + a.name, onClick: run, 'data-key': 'act-' + a.id,
      'data-act': fill === undefined ? null : a.id }, label, fill === undefined ? null : h('i', { style: { width: fill + '%' } }))
  }
  const mark = a => a.incompatible && !installed.has(a.id) ? line(t(a.api < api ? 'shopOlder' : 'shopOld'), 'bad')
    : due(a) ? line(t('shopHasUpdate'), 'due') : installed.has(a.id) ? line(t('shopInstalled'), 'ok') : null
  const text = (a, ...lines) => h('span', { class: 'shop-text' }, h('strong', { text: a.name }), ...lines)
  const opener = (a, cls, ...inside) => h('button', { type: 'button', class: cls, 'data-key': cls + '-' + a.id, onClick: e => show(a, e.currentTarget) }, ...inside)
  const tile = (a, note) => opener(a, 'shop-tile', pic(a), h('span', { class: 'shop-cap' }, ico(a, 's'), text(a, line(note || a.summary), mark(a))))
  const mini = a => opener(a, 'shop-mini', ico(a), text(a, line(a.summary), mark(a)))
  const row = a => h('div', { class: 'shop-row' }, opener(a, 'shop-open', ico(a), text(a, line(a.summary), a.incompatible && !installed.has(a.id) ? mark(a) : null)), act(a))
  const top = (title, sub, ...rest) => h('div', { class: 'shop-top' }, h('div', {}, h('h2', { text: title }), sub && h('p', { class: 'quiet', text: sub })), ...rest)
  const section = (title, more, ...inside) => h('section', {}, h('div', { class: 'shop-sec' }, h('h3', { text: title }), more), ...inside)
  function sorter() {
    const s = h('select', { 'aria-label': t('shopSort'), 'data-key': 'sort', onChange: () => { at.sort = s.selectedIndex; draw() } },
      t('shopSorts').map(text => h('option', { text })))
    s.selectedIndex = at.sort
    return s
  }
  const updateAll = list => btn(t(list.length > 1 ? 'shopUpdateAll' : 'shopUpdate'), () => start(list.map(a => a.id)), 'btn white', { 'data-key': 'all', disabled: changing })

  // --- Pages ---

  function discover() {
    const out = [], list = updates(), lead = apps.get(featured[0])
    if (list.length) out.push(h('div', { class: 'shop-notice' },
      h('div', {}, h('strong', { text: t('shopTotal', { what: t('shopDue', { n: list.length }), size: amount(whole(list)) }) }),
        h('span', { text: list.map(a => a.name).join(', ') })),
      btn(t('shopSee'), () => go('updates'), 'btn plain', { 'data-key': 'see' }),
      batch && list.some(a => busy(a.id)) ? h('button', { type: 'button', class: 'btn', disabled: true }, t('shopUpdating'), h('span', { 'data-percent': '', text: percent() + '%' })) : updateAll(list)))
    if (lead) {
      const box = h('div', { class: 'shop-lead night' })
      box.append(h('div', {}, ico(lead), h('h3', { text: lead.name }), h('p', { text: lead.summary }),
        h('div', { class: 'shop-foot' }, act(lead, false, true), h('span', { text: amount(lead.size) }))),
      opener(lead, 'shop-shot', pic(lead, 0, t('shopScreen', { name: lead.name }), box)))
      out.push(box)
    }
    if (picks.length) out.push(h('div', { class: 'shop-tiles' }, picks.map(id => tile(apps.get(id)))))
    const emulators = shelf('emulators')
    if (emulators.length) out.push(reel(t('shopGames'), emulators.map(a => tile(a, shown[a.id]?.game && t('shopGame', { name: shown[a.id].game })))))
    if (fresh) out.push(section(t('shopNewIn', { version: fresh.version }), null, h('div', { class: 'shop-minis' }, fresh.apps.map(id => mini(apps.get(id))))))
    out.push(h('section', {}, btn(t('shopEvery', { n: apps.size }), () => go('all'), 'btn', { 'data-key': 'every' })))
    return out
  }
  function reel(title, tiles) {
    const strip = h('div', { class: 'shop-reel', role: 'group', 'aria-label': title }, tiles)
    const arrow = (d, key, step) => btn(icon(d), () => strip.scrollBy({ left: step * strip.clientWidth * .8, behavior: calm() ? 'auto' : 'smooth' }), 'ib', { 'aria-label': t(key), 'data-key': key })
    const left = arrow(BACK, 'shopPrev', -1), right = arrow(ON, 'shopNext', 1)
    const ends = () => {
      left.disabled = strip.scrollLeft < 4
      right.disabled = strip.scrollLeft + strip.clientWidth > strip.scrollWidth - 4
    }
    strip.addEventListener('scroll', ends)
    requestAnimationFrame(ends)
    return section(title, h('div', { class: 'shop-arrows' }, left, right), strip)
  }
  function everything() {
    const list = all().filter(a => !at.hide || !installed.has(a.id)).sort(sorts[at.sort])
    const box = h('input', { type: 'checkbox', checked: at.hide, 'data-key': 'hide', onChange: () => { at.hide = box.checked; draw() } })
    return [top(t('shopEverything'), at.hide ? t('shopOf', { n: list.length, total: apps.size }) : count(list.length),
      h('label', { class: 'shop-check' }, box, t('shopHide')), sorter()), h('div', { class: 'shop-rows' }, list.map(row))]
  }
  function category(id) {
    const list = shelf(id)
    return [top(t('shopCat_' + id), count(list.length)), h('div', { class: 'shop-tiles' }, list.map(a => tile(a)))]
  }
  function found(query) {
    const list = results([...apps.values()], query)
    return list.length ? [top(t('shopResults'), t('shopFound', { what: count(list.length), query })), h('div', { class: 'shop-rows' }, list.map(row))]
      : [top(t('shopEmpty')), h('div', { class: 'shop-none' }, h('p', { text: t('shopNothing', { query }) }),
        btn(t('shopReset'), () => { search.value = ''; go(listed ? 'all' : 'mine') }))]
  }
  function updating() {
    const list = updates(), waiting = list.filter(a => !busy(a.id)), out = [], on = job && batch.ids.some(id => due(apps.get(id)) || updated.has(id))
    if (on) out.push(top(t('shopUpdates'), t('shopUSB'), btn(t('shopStop'), stop, 'btn', { 'data-key': 'stop' })),
      h('div', { class: 'shop-whole' }, h('div', {}, h('span', { text: t('shopOf', { n: batch.done + 1, total: batch.ids.length }) + ': ' + apps.get(job.id).name }),
        h('strong', { 'data-percent': '', text: percent() + '%' })), meter()))
    else out.push(top(t('shopUpdates'), list.length ? t('shopTotal', { what: count(list.length), size: amount(whole(list)) }) : t('shopCurrent'),
      waiting.length > 1 && updateAll(waiting)))
    if (list.length) out.push(h('div', { class: 'shop-rows one' }, list.map(a => {
      const why = failed.get(a.id)
      const note = job?.id === a.id ? h('small', { 'data-sent': '', text: sent() }) : why ? line(why.message, 'bad')
        : line(t('shopFromTo', { from: installed.get(a.id).version, to: a.version }))
      return h('div', { class: 'shop-row' }, opener(a, 'shop-open', ico(a), text(a, note)), h('span', { class: 'shop-kb', text: amount(a.size) }),
        why?.why === 'no_room' && btn(t('shopFree'), () => { at.sort = 3; go('mine') }, 'btn shop-act', { 'data-key': 'free' }), act(a))
    })))
    const now = [...updated].map(id => apps.get(id)).filter(a => a && !due(a))
    if (now.length) out.push(section(t('shopJust'), null, h('div', { class: 'shop-rows one' }, now.map(a => h('div', { class: 'shop-row' },
      opener(a, 'shop-open', ico(a), text(a, line(t('shopVersion') + ' ' + installed.get(a.id).version))), act(a))))))
    return out
  }
  function mine() {
    const list = all().filter(a => installed.has(a.id)).sort(sorts[at.sort]), size = list.reduce((n, a) => n + flash(sizeOf(a)), 0)
    return [!listed && h('div', { class: 'shop-notice', role: 'alert' }, h('div', {}, h('strong', { text: t('shopOffline') }), h('p', { text: t('shopAdd') })),
      btn(t('shopRefresh'), load, 'btn')),
    top(t('shopMine'), listed ? t('shopUsed', { what: count(list.length), size: amount(size) }) : count(list.length), sorter()),
    h('div', { class: 'shop-rows one' }, list.map(a => h('div', { class: 'shop-row' },
      opener(a, 'shop-open', ico(a), text(a, line(installed.get(a.id).version ? t('shopVersion') + ' ' + installed.get(a.id).version : a.summary), due(a) && mark(a))),
      sizeOf(a) > 0 && h('span', { class: 'shop-kb', text: amount(flash(sizeOf(a))) }),
      btn(t('shopRemove'), () => remove(a), 'btn plain', { 'data-key': 'rm-' + a.id, 'aria-label': t('shopRemove') + ': ' + a.name, disabled: !!job || changing }),
      (due(a) || busy(a.id)) && act(a))))]
  }
  const fact = (key, value) => h('div', {}, h('dt', { text: t(key) }), h('dd', { text: value }))
  const meter = () => h('div', { class: 'shop-meter' }, h('i', { 'data-whole': '', style: { width: percent() + '%' } }))
  const name = page => page === 'found' ? t('shopResults') : page === 'mine' ? t('shopMine') : page === 'all' ? t('shopAll') :
    page === 'updates' ? t('shopUpdates') : page === 'discover' ? t('shopDiscover') : t('shopCat_' + page)
  function details(a) {
    const have = installed.get(a.id), n = shots(a).length, why = failed.get(a.id)
    const notes = [a.newerSystem && t('shopNewer'), a.incompatible && t(a.api < api ? 'shopOlder' : 'shopOld'), why?.message].filter(Boolean)
    const out = [btn([icon(BACK), name(at.from)], goBack, 'shop-back', { 'data-key': 'back' }),
      h('div', { class: 'shop-head' }, ico(a, 'l'), h('div', {}, h('h2', { text: a.name }),
        a.author !== undefined && h('span', { class: 'quiet', text: a.author ? t('shopBy', { name: a.author }) : t('shopOfficial') })),
      h('div', { class: 'shop-acts' }, have && !busy(a.id) && btn(t('shopRemove'), () => remove(a), 'btn plain', { 'data-key': 'rm', disabled: !!job || changing }), act(a, true))),
      job?.id === a.id && h('p', { class: 'shop-note' }, h('span', { 'data-sent': '', text: sent() }), '. ', t('shopUSB')),
      ...notes.map(text => h('p', { class: 'shop-note bad', role: why ? 'alert' : null, text }))]
    if (n) {
      const stage = h('div', { class: 'shop-stage' }), alt = t('shopScreen', { name: a.name }), big = pic(a, 0, alt, stage)
      big.dataset.big = ''
      const thumbs = n > 1 && h('div', { class: 'shop-thumbs' }, shots(a).map((_, i) => btn(pic(a, i), e => {
        big.replaceChildren(...pic(a, i, alt, stage).childNodes)
        for (const b of thumbs.children) b.setAttribute('aria-pressed', String(b === e.currentTarget))
      }, '', { 'aria-label': t('shopShot', { n: i + 1, total: n }), 'aria-pressed': String(!i), 'data-key': 'shot-' + i })))
      for (const el of thumbs ? thumbs.querySelectorAll('[data-pic]') : []) delete el.dataset.pic
      stage.append(big, h('div', {}, h('p', { text: a.summary }), thumbs))
      out.push(stage)
    } else if (a.summary) out.push(h('p', { class: 'shop-about', text: a.summary }))
    const facts = [a.version ? fact('shopVersion', due(a) ? t('shopThere', { have: have.version, version: a.version }) : have?.version || a.version)
      : have?.version && fact('shopVersion', have.version), a.size && fact('shopFile', amount(a.size)), a.size && fact('shopCopy', amount(flash(a.size)))].filter(Boolean)
    if (facts.length) out.push(h('dl', { class: 'shop-facts' }, facts))
    const more = a.category ? shelf(a.category) : []
    if (more.length > 1) out.push(section(t('shopSame'), btn(`${t('shopCat_' + a.category)} (${more.length})`, () => go(a.category), 'shop-link', { 'data-key': 'more' }),
      h('div', { class: 'shop-tiles' }, more.filter(b => b !== a).slice(0, 3).map(b => tile(b)))))
    return out
  }
  function fromFile(f) {
    const o = f.app, a = o && (apps.get(o.id) ?? { ...own(o), icon: undefined }), can = o && !f.says && !f.bad
    return [btn([icon(BACK), name(at.from)], goBack, 'shop-back', { 'data-key': 'back', disabled: changing }),
      h('div', { class: 'shop-head' }, a && ico(a, 'l'), h('div', {}, h('h2', { text: o?.name ?? f.name }),
        o && h('span', { class: 'quiet', text: [t('shopVersion') + ' ' + o.version, o.id].join(', ') })),
      can && h('div', { class: 'shop-acts' }, btn(t('cancel'), goBack, 'btn plain'),
        btn(t(o.state === 'update' ? 'shopUpdate' : 'shopInstall'), () => accept(f), 'btn white shop-act big', { 'data-key': 'accept' }))),
      a?.summary && h('p', { class: 'shop-about', text: a.summary }),
      f.bad ? h('p', { class: 'shop-note bad', role: 'alert', text: f.bad }) : f.says ? h('p', { class: 'shop-note', role: 'status', text: f.says }) : null,
      o && h('dl', { class: 'shop-facts' }, o.have && fact('shopHave', o.have), fact('shopFile', amount(o.size)), fact('shopCopy', amount(flash(o.size)))),
      can && h('p', { class: 'shop-note', text: t(o.to_card ? 'shopSD' : 'shopLocal') })]
  }

  // --- Moving around ---

  function menu() {
    const here = at.app || at.file ? at.from : at.page, n = updates().length, along = nav.scrollLeft
    const item = (page, label, extra) => btn([label, extra], () => { search.value = ''; go(page) }, '',
      { 'data-key': 'nav-' + page, 'aria-current': here === page && !search.value.trim() ? 'page' : null })
    const number = (n, cls) => h('span', { class: cls, text: n })
    const known = CATEGORIES.filter(id => shelf(id).length)
    nav.replaceChildren(...[listed && (featured.length || fresh) && item('discover', t('shopDiscover')),
      listed && item('all', t('shopAll'), number(apps.size)),
      listed && item('updates', t('shopUpdates'), n > 0 && number(n, 'due')),
      item('mine', t('shopMine'), number(installed.size)),
      known.length > 0 && h('h3', { text: t('shopCategories') }),
      ...known.map(id => item(id, t('shopCat_' + id), number(shelf(id).length)))].filter(Boolean))
    nav.scrollLeft = along
    const chosen = nav.querySelector('[aria-current]')
    if (chosen && nav.scrollWidth > nav.clientWidth) {
      const a = chosen.getBoundingClientRect(), b = nav.getBoundingClientRect()
      nav.scrollLeft += Math.min(0, a.left - b.left - 14) || Math.max(0, a.right - b.right + 14)
    }
    refresh.disabled = !!job || changing
    sending.hidden = !job || (at.page === 'updates' && !at.app)
    sending.replaceChildren(...(sending.hidden ? [] : [
      h('div', {}, h('strong', { text: apps.get(job.id).name }), h('span', { 'data-percent': '', text: percent() + '%' })), meter(),
      h('div', {}, h('span', { class: 'quiet', text: batch.ids.length > 1 ? t('shopOf', { n: batch.done + 1, total: batch.ids.length }) : t(job.update ? 'shopUpdating' : 'shopInstalling') }),
        btn(t('shopStop'), stop, 'shop-link', { 'data-key': 'halt' }))]))
  }
  // Draws the page again in place: the scroll position and the focused control stay.
  function draw() {
    if (disposed || !ready) return
    const key = root.contains(document.activeElement) && document.activeElement.dataset.key, y = main.scrollTop
    const x = main.querySelector('.shop-reel')?.scrollLeft
    const chosen = [...main.querySelectorAll('.shop-thumbs button')].findIndex(b => b.getAttribute('aria-pressed') === 'true')
    const before = main.dataset.shows
    menu()
    const query = search.value.trim()
    const parts = at.file ? fromFile(at.file) : at.app ? details(apps.get(at.app)) : query ? found(query) : at.page === 'discover' ? discover() :
      at.page === 'all' ? everything() : at.page === 'updates' ? updating() : at.page === 'mine' ? mine() : category(at.page)
    main.dataset.shows = at.file ? 'file' : at.app ?? at.page
    main.replaceChildren(h('div', { class: 'shop-view' }, parts))
    main.scrollTop = y
    if (x) main.querySelector('.shop-reel')?.scrollTo(x, 0)
    if (chosen > 0 && before === main.dataset.shows) main.querySelectorAll('.shop-thumbs button')[chosen]?.click()
    if (key) root.querySelector(`[data-key="${CSS.escape(key)}"]`)?.focus({ preventScroll: true })
  }
  const here = () => at.app ? 'app' : search.value.trim() ? 'found' : at.page
  function go(page) {
    kept.set(here(), main.scrollTop)
    if (at.page !== page || at.app) at.sort = page === 'mine' && at.sort === 3 ? 3 : 0
    Object.assign(at, { page, app: null, file: null, from: page })
    draw()
    main.scrollTop = 0
  }
  // A screen that is on both pages goes from one place to the other, as covers do on the device.
  function travel(from, to) {
    if (!from?.width || !to || calm()) return
    const place = to.getBoundingClientRect()
    to.animate([{ transformOrigin: '0 0', transform: `translate(${from.left - place.left}px, ${from.top - place.top}px) scale(${from.width / place.width})` },
      { transformOrigin: '0 0', transform: 'none' }], { duration: 340, easing: 'cubic-bezier(.2, .8, .25, 1)' })
  }
  function show(a, from) {
    const place = from?.querySelector('[data-pic]')?.getBoundingClientRect()
    if (!at.app) {
      kept.set(here(), main.scrollTop)
      at.from = here()
    }
    at.app = a.id
    draw()
    main.scrollTop = 0
    main.focus({ preventScroll: true })
    travel(place, main.querySelector('[data-big]'))
  }
  function goBack() {
    if (at.file && changing) return
    const id = at.app, place = main.querySelector('[data-big]')?.getBoundingClientRect()
    at.app = at.file = null
    if (at.from !== 'found') at.page = at.from
    draw()
    main.scrollTop = kept.get(at.from) ?? 0
    if (!id) return
    travel(place, main.querySelector(`.shop-tiles [data-pic="${id}"], .shop-shot [data-pic="${id}"]`))
    main.querySelector(`[data-key$="-${id}"]`)?.focus({ preventScroll: true })
  }

  async function load() {
    if (job || changing) return
    ready = false
    body.replaceChildren(h('div', { class: 'shop-loading', role: 'status' }, t('shopWait')))
    try {
      const device = await get(url)
      api = device.api
      sha = await revision()
      const [index, more, mine, drawn] = await Promise.all([catalogue(sha).catch(() => null), published('apps/showcase.json', sha, 8000).catch(() => null),
        deviceApps(), Object.keys(icons).length ? icons : get('/app-icons.json').catch(() => ({}))])
      try { listed = offers(index, api, device.services) } catch { listed = null }
      shown = more ?? {}
      icons = drawn
      installed = mine
      for (const [id, a] of added) installed.set(id, { ...installed.get(id), ...a })
      gather()
      featured = ids(index?.featured).filter(id => apps.has(id) && !apps.get(id).incompatible)
      picks = featured.slice(1).filter(id => !installed.has(id)).slice(0, 3)
      const news = ids(index?.new?.apps).filter(id => apps.has(id))
      fresh = listed && news.length && typeof index.new.version === 'string' ? { version: index.new.version.replace(/^[\d.]+-/, ''), apps: news } : null
    } catch (e) {
      if (!disposed) body.replaceChildren(h('div', { class: 'shop-loading', role: 'alert' }, error(e), btn(t('shopRefresh'), load)))
      return
    }
    if (disposed) return
    failed.clear()
    updated.clear()
    ready = true
    at.file = null
    if (!apps.has(at.app)) at.app = null
    if (!listed) at.page = 'mine'
    else if (at.page === 'discover' && !featured.length && !fresh) at.page = 'all'
    if (!at.app) at.from = at.page
    body.replaceChildren(root)
    draw()
    if (first) open(first)
    first = null
  }

  const items = () => [...main.querySelectorAll('.shop-open, .shop-shot, .shop-tile, .shop-mini')]
  const move = key => moveInList(items(), key)
  search.addEventListener('keydown', e => {
    if (e.isComposing || e.ctrlKey || e.metaKey || e.altKey || e.shiftKey) return
    if (e.key === 'ArrowDown') {
      e.preventDefault()
      items()[0]?.focus()
    } else if (e.key === 'Enter') {
      e.preventDefault()
      if (search.value.trim()) items()[0]?.click()
    } else if (e.key === 'Escape' && search.value) {
      e.preventDefault()
      e.stopPropagation()
      search.value = ''
      draw()
    }
  })
  root.addEventListener('keydown', e => {
    if (e.key === 'Escape' && (at.app || at.file) && !root.querySelector('dialog')) {
      e.preventDefault()
      goBack()
    }
  })
  load()
  const commands = {
    shopSearch() { search.focus(); search.select() }, shopRefresh: () => refresh.click(),
    keyUp: () => move('ArrowUp'), keyDown: () => move('ArrowDown'),
  }
  return {
    open,
    get commands() { return ready && !root.querySelector('dialog') ? commands : null },
    dispose() {
      disposed = true
      clearTimeout(quiet)
      job?.stop.abort('stopped')
    },
  }
}
