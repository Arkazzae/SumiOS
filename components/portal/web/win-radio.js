// Radio: the stations of /radio/stations.m3u in the order of the dial. Edits stay here until Save.
import { bytes, fileUrl, list as folder, put, request } from './api.js'
import { cardChanged } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { errorText, t } from './i18n.js'
import { brightness } from './look.js'
import * as radio from './radio-list.js'
import { hint, moveInList } from './shortcuts.js'

const { shown, title } = radio, FILE = '/radio/stations.m3u'

export function makeRadio(body, { menu, openApp, frame }) {
  let list = radio.parse(''), base = '', ready = false, busy = false, gone = false, checked = false
  let chosen, all = [], past = [], typing
  const rows = new Map()
  const say = (text, error) => {
    status.textContent = text
    status.classList.toggle('error', !!error)
  }
  const button = (id, d, run, cls = 'ib') => hint(h('button', { type: 'button', class: cls, 'aria-label': t(id), onClick: run },
    icon(d, { size: 17, stroke: 1.4 }), cls === 'ib' ? null : t(id)), id, 'radio')
  const input = (key, props) => h('input', { class: 'field', ...props,
    onInput: e => set(radio.change(list, chosen, { [key]: e.target.value }), key + chosen) })
  const name = input('name'), address = input('source', { inputmode: 'url', autocapitalize: 'off', spellcheck: 'false' })
  const cut = h('small', { role: 'status' }), help = h('small', { role: 'status' }), place = h('p'), dial = h('div', { 'aria-hidden': 'true' })
  const up = button('radioUp', 'M8 13V3M4 7l4-4 4 4', () => shift(-1), 'btn')
  const down = button('radioDown', 'M8 3v10M4 9l4 4 4-4', () => shift(1), 'btn')
  const side = h('aside', { 'aria-label': t('radioOne') }, dial, place, h('label', {}, t('colName'), name, cut),
    h('label', {}, t('radioAddress'), address, help), h('div', { class: 'row' }, up, down, button('menuDelete', PATHS.trash, remove)))
  const items = h('ol', { 'aria-label': t('radioAll') }), empty = h('p', { class: 'empty' }), box = h('div', {}, items, empty)
  const create = button('radioAdd', 'M3 8h10M8 3v10', add, 'btn')
  const undo = button('undo', 'M5 3L2 6l3 3M2 6h7a4 4 0 0 1 0 8H6', () => {
    list = past.pop() ?? list
    typing = null
    say('')
    draw(true)
  })
  const saver = button('save', 'M2 2h9l3 3v9H2zM5 2v4h5V2M5 14V9h6v5', () => save(), 'btn white')
  const more = h('button', { type: 'button', class: 'ib', 'aria-label': t('colActions'), title: t('colActions'), 'aria-haspopup': 'menu',
    onClick: e => menu(e, [{ text: t('menuShowFiles'), run: () => openApp('files', '/radio') },
      { text: t('menuDownload'), href: fileUrl(FILE, true), download: 'stations.m3u' },
      { text: t('prefsReload'), key: 'prefsReload', scope: 'radio', run: reload }]) }, icon('M3 8h.1M8 8h.1M13 8h.1', { stroke: 2.4 }))
  const banner = h('div', { class: 'note-banner', role: 'alert', hidden: true }), count = h('span'), status = h('span', { role: 'status' })
  body.classList.add('files-pane', 'radio-pane')
  const bar = h('div', { class: 'file-toolbar' }, button('keyBack', 'M10 3L5 8l5 5', () => choose()), create, undo,
    h('span', { class: 'grow' }), more, saver)
  body.append(bar, banner, h('div', { class: 'radio-body' }, box, side), h('div', { class: 'file-foot' }, count, status))
  frame({ bar })

  const dirty = () => ready && radio.write(list) !== base
  const at = () => all.findIndex(s => s.id === chosen)
  const wide = () => box.offsetWidth && side.offsetWidth
  // Typing in one field is one step back.
  function set(next, kind) {
    if (next === list) return
    if (!kind || kind !== typing) past.push(list)
    typing = kind
    list = next
    say('')
    draw()
  }
  const tile = name => {
    const background = radio.colour(name)
    return h('i', { style: { background, color: brightness(background) > .25 ? '#15181C' : '#fff' } }, [...name][0])
  }
  const row = id => h('li', { onContextmenu: e => {
    choose(id)
    const item = (key, run) => ({ text: t(key), key, scope: 'radio', run })
    menu(e, [item('radioUp', () => shift(-1)), item('radioDown', () => shift(1)), null, { ...item('menuDelete', remove), danger: true }])
  } }, h('button', { type: 'button', onClick: () => { if (choose(id)) name.focus() } }),
  h('span', { title: t('radioDrag'), onPointerdown: e => drag(e, id) }, icon('M6 4h.1M10 4h.1M6 8h.1M10 8h.1M6 12h.1M10 12h.1', { stroke: 2 })))

  function draw(fill) {
    all = radio.stations(list)
    const most = radio.fits(list), focus = document.activeElement, i = at(), s = all[i]
    const now = all.map((s, i) => {
      if (!rows.has(s.id)) rows.set(s.id, row(s.id))
      const li = rows.get(s.id), open = li.firstChild, name = shown(title(s)), wrong = checked && radio.problem(s)
      const look = [i, name, wrong ? t(wrong) : shown(s.source)]
      if (li.dataset.look !== look.join()) open.replaceChildren(h('span', { text: i + 1 }), tile(name), h('div', {},
        h('strong', { text: name || t('radioNew') }), h('small', { class: wrong && 'error', text: look[2] })))
      li.dataset.look = look.join()
      li.className = i >= most ? 'over' : ''
      li.dataset.note = i === most ? t('radioOver', { n: most }) : ''
      open.setAttribute('aria-current', String(s.id === chosen))
      return li
    })
    if (now.length !== items.childElementCount || now.some((li, i) => li !== items.children[i])) items.replaceChildren(...now)
    if (items.contains(focus)) focus.focus({ preventScroll: true })
    empty.textContent = ready && !s && !all.length ? t(base ? 'radioNone' : 'radioFirst') : ''
    count.textContent = ready ? t('radioCount', { n: all.length, max: radio.MOST }) : ''

    body.classList.toggle('editing', !!s)
    side.inert = !s
    if (fill) {
      name.value = s ? shown(s.name) : ''
      address.value = s ? shown(s.source) : ''
    }
    dial.replaceChildren(...[i - 2, i - 1, i, i + 1, i + 2].map(k => h('span', { onClick: () => all[k] && choose(all[k].id) },
      s && all[k] && tile(shown(title(all[k]))))))
    place.textContent = s ? t('radioPlace', { n: i + 1, all: all.length }) : all.length ? t('radioPick') : ''
    cut.textContent = s?.name && title(s) !== s.name ? t('radioCut', { name: shown(title(s)) }) : ''
    const wrong = s && (s.source || checked) && radio.problem(s)
    help.textContent = t(wrong || 'radioHelp')
    help.className = wrong ? 'error' : ''
    address.setAttribute('aria-invalid', String(!!wrong))
    up.disabled = i < 1
    down.disabled = i === all.length - 1
    undo.disabled = !past.length
    create.disabled = !ready
    saver.disabled = busy || !dirty()
    if (dirty() && !status.textContent) say(t('unsaved'))
  }

  // True when the station took the place of the list.
  function choose(id) {
    const last = rows.get(chosen)
    chosen = id
    typing = null
    draw(true)
    if (id) rows.get(id).scrollIntoView({ block: 'nearest' })
    else last?.firstChild.focus()
    return id && !box.offsetWidth
  }
  function add() {
    if (!ready) return
    const [next, id] = radio.add(list)
    set(next)
    choose(id)
    name.focus()
  }
  function shift(step) {
    set(radio.move(list, chosen, at() + step))
    rows.get(chosen)?.scrollIntoView({ block: 'nearest' })
    if (chosen) say(place.textContent)
  }
  function remove() {
    const i = at(), s = all[i], next = all[i + 1] ?? all[i - 1]
    if (!s) return
    const both = wide()
    set(radio.remove(list, chosen))
    choose(both ? next?.id : undefined)
    say(t('radioGone', { name: shown(title(s)) || t('radioNew') }))
    ;(rows.get(next?.id)?.firstChild ?? create).focus()
  }

  // The row goes to its new place under the pointer. Esc takes it back. The window listens, as a row
  // that moves in the page loses the pointer.
  function drag(e, id) {
    if (e.button) return
    e.preventDefault()
    choose(id)
    const before = list, steps = past.length, stop = new AbortController()
    const on = (type, run) => window.addEventListener(type, run, { signal: stop.signal, capture: true })
    const end = keep => {
      stop.abort()
      if (list === before) return
      past.length = steps
      if (keep) past.push(before)
      else list = before
      say('')
      draw()
    }
    on('pointermove', m => {
      const { top, bottom } = box.getBoundingClientRect()
      box.scrollTop += m.clientY < top + 24 ? -12 : m.clientY > bottom - 24 ? 12 : 0
      const over = [...items.children].findIndex(li => m.clientY < li.getBoundingClientRect().bottom)
      set(radio.move(list, id, over < 0 ? all.length - 1 : over), 'drag')
    })
    on('pointerup', () => end(true))
    on('pointercancel', () => end())
    on('keydown', k => { if (k.key === 'Escape') { k.stopPropagation(); end() } })
  }

  // The file as it is now. Radio makes it when it first opens.
  async function look() {
    try {
      const entry = (await folder('/radio')).entries.find(e => e.name.toLowerCase() === 'stations.m3u')
      return { time: entry?.time ?? 0, text: !entry ? '' : entry.size > 262144 ? null : radio.toText(await bytes(FILE)) }
    } catch (e) {
      if (e.word !== 'missing') throw e
      return { time: 0, text: '', missing: true }
    }
  }
  async function run(word, work) {
    if (busy) return
    busy = true
    banner.hidden = true
    draw()
    say(t(word))
    try { await work() } catch (e) {
      if (e.word === 'changed') clash()
      else say(errorText(e), true)
    }
    busy = false
    if (!gone) draw()
  }
  const load = () => run('loading', async () => {
    const { text } = await look()
    ready = text !== null
    base = text ?? ''
    list = radio.parse(base)
    past = []
    checked = false
    rows.clear()
    say(ready ? '' : t('radioBig'), !ready)
    all = radio.stations(list)
    choose(wide() ? all[0]?.id : undefined)
  })
  const reload = () => { if (!dirty() || window.confirm(t('keyDiscard'))) load() }

  function save(over) {
    if (!dirty()) return
    const wrong = all.find(radio.problem)
    checked = !!wrong
    if (wrong) {
      choose(wrong.id)
      address.focus()
      return say('')
    }
    run('saving', async () => {
      const text = radio.write(list), now = await look()
      if (now.text !== base && !over) return clash()
      if (now.missing) await request('POST', '/api/folder?path=/radio')
      await put(FILE, new Blob([radio.toBytes(text)]), now.time)
      base = text
      say(dirty() ? '' : t('saved'))
      cardChanged('/radio')
    })
  }
  // Someone else changed the file. Nothing is lost before the person chooses.
  function clash() {
    say('')
    const pick = (key, run) => h('button', { type: 'button', class: 'btn', text: t(key), onClick: run })
    banner.replaceChildren(h('span', { text: t('radioClash') }), pick('radioReplace', () => save(true)), pick('reload', load))
    banner.hidden = false
    banner.children[1].focus()
  }

  const walk = key => {
    moveInList(all.map(s => rows.get(s.id).firstChild), key)
    const s = all.find(s => rows.get(s.id).contains(document.activeElement))
    if (s) choose(s.id)
  }
  load()
  return { dirty, dispose() { gone = true }, commands: {
    radioAdd: add, save: () => save(), undo: () => undo.click(), radioUp: () => shift(-1), radioDown: () => shift(1),
    menuDelete: remove, keyUp: () => walk('ArrowUp'), keyDown: () => walk('ArrowDown'), prefsReload: reload,
  } }
}
