// Music: the albums of /music as the app lists them, their songs by the tags, and a player for the browser.
import { bytes, cleanName, fileUrl, list as folder, put, q, request } from './api.js'
import { album, albums, COVER, isSong, songs, tagsOf } from './audio-tags.js'
import { cardChanged, onCardChange } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { errorText, size, t } from './i18n.js'
import { hint, moveInList } from './shortcuts.js'
import { duration, makeAsk, makePlayer, playIcon, removeFile } from './sound-player.js'

const NOTE = 'M6 12.5V3.5l7-1.5v9M6 12.5a2 1.6 0 1 1-4 0 2 1.6 0 1 1 4 0M13 11a2 1.6 0 1 1-4 0 2 1.6 0 1 1 4 0'
// A tag with a large picture may hide where the sound starts. Beyond this the length stays unknown.
const START = 524288

export function makeMusic(body, { menu, openApp, frame }, first) {
  let all = [], open, now = [], busy = false, gone = false, missing = false, total = 0, free = 0
  let reading, working = false, line = [], ticket = 0, loads = 0
  const info = new Map(), tags = new Map(), waiting = new Map()
  const say = (text, error) => {
    message.textContent = text
    message.classList.toggle('error', !!error)
  }
  const button = (id, d, run, cls = 'ib') => hint(h('button', { type: 'button', class: cls, 'aria-label': t(id), onClick: run },
    icon(d, { size: 17, stroke: 1.4 }), cls === 'ib' ? null : h('span', { text: t(id) })), id, 'music')
  const picker = h('input', { type: 'file', multiple: true, accept: '.mp3,audio/mpeg', hidden: true, onChange: () => {
    upload([...picker.files])
    picker.value = ''
  } })
  const more = h('button', { type: 'button', class: 'ib', 'aria-label': t('colActions'), title: t('colActions'), 'aria-haspopup': 'menu',
    onClick: e => menu(e, [{ text: t('menuShowFiles'), run: () => openApp('files', open?.path ?? '/music') },
      { text: t('prefsReload'), key: 'prefsReload', scope: 'music', run: () => load() }]) }, icon('M3 8h.1M8 8h.1M13 8h.1', { stroke: 2.4 }))
  const tools = h('div', { class: 'file-toolbar' }, button('keyBack', 'M10 3L5 8l5 5', back),
    button('musicNew', 'M3 8h10M8 3v10', create, 'btn'),
    button('upload', 'M8 11V2M4.5 5.5 8 2l3.5 3.5M2 10v4h12v-4', () => picker.click(), 'btn'), picker, h('span', { class: 'grow' }), more)
  const shelf = h('ul', { 'aria-label': t('musicAlbums') }), head = h('header'), rows = h('ol', { class: 'sounds' })
  const nothing = h('p', { class: 'empty' }), page = h('section', {}, head, rows, nothing), main = h('div', { class: 'music-body' }, shelf, page)
  const message = h('p', { class: 'msg', role: 'status' }), progress = h('progress', { max: 1, hidden: true, 'aria-label': t('upload') })
  const count = h('span'), space = h('span'), player = makePlayer(marks, step)
  const { box, ask } = makeAsk(on => { tools.inert = main.inert = on })
  body.classList.add('files-pane', 'music-pane')
  body.append(tools, main, box, progress, message, player.bar, h('div', { class: 'file-foot' }, count, space))
  frame({ bar: tools })

  // What a row shows of its file is read when the row comes into view, one file at a time.
  const seen = new IntersectionObserver(list => {
    for (const { target, isIntersecting } of list) if (isIntersecting) waiting.set(target, target.look); else waiting.delete(target)
    pump()
  })
  async function pump() {
    if (working) return
    working = true
    while (waiting.size && !gone) {
      const [row, look] = waiting.entries().next().value
      waiting.delete(row)
      try { await look(); seen.unobserve(row) } catch {}
    }
    working = false
  }

  const sleeve = data => {
    if (!data) return h('span', { class: 'sleeve' }, icon(NOTE, { size: 24, stroke: 1 }))
    const canvas = h('canvas', { class: 'sleeve', width: 96, height: 96, 'aria-hidden': 'true' })
    const g = canvas.getContext('2d'), image = g.createImageData(96, 96)
    for (let i = 0; i < 9216; i++) {
      const v = data[i * 2] | data[i * 2 + 1] << 8
      image.data.set([(v >> 11) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31, 255], i * 4)
    }
    g.putImageData(image, 0, 0)
    return canvas
  }
  const titled = a => a.folder ? a.title : t('musicRoot')

  function albumRow(a) {
    a.small = h('small', { text: a.fits ? a.artist : t('musicSkipped') })
    a.button = h('button', { type: 'button', onClick: () => show(a, true) }, sleeve(), h('div', {}, h('strong', { text: titled(a) }), a.small))
    a.row = h('li', { class: a.fits ? '' : 'over', title: a.folder }, a.button)
    a.row.look = () => look(a)
    seen.observe(a.row)
    return a.row
  }
  // The folder and the sleeve of an album.
  async function look(a, entries) {
    const known = info.get(a.path)
    if (known && !entries) return known
    entries ??= (await folder(a.path)).entries
    const songList = songs(entries, a), cover = entries.find(e => e.name.toLowerCase() === 'cover.565' && e.size >= COVER)
    const found = { songs: songList, entries, cover: known?.cover }
    if (a.fits) a.small.textContent = [a.artist, t('musicCount', { n: songList.length })].filter(Boolean).join(' · ')
    if (cover && !found.cover) try { found.cover = await bytes(a.path + '/' + cover.name) } catch {}
    info.set(a.path, found)
    a.button.firstChild.replaceWith(sleeve(found.cover))
    return found
  }

  async function show(a, focus) {
    const mine = ++ticket
    reading?.abort()
    open = a
    now = []
    body.classList.toggle('inside', !!focus)
    for (const x of all) x.button.setAttribute('aria-current', String(x === a))
    a.row.scrollIntoView({ block: 'nearest' })
    if (!info.has(a.path)) {
      head.replaceChildren()
      rows.replaceChildren()
      nothing.textContent = t('loading')
    }
    let found
    try { found = await look(a) } catch (e) {
      if (mine === ticket) nothing.textContent = errorText(e)
      return
    }
    if (mine !== ticket || gone) return
    now = found.songs
    const most = now.filter(s => s.fits).length
    a.sum = h('p')
    head.replaceChildren(sleeve(found.cover), h('div', {}, h('h2', { text: titled(a) }), h('p', { text: a.artist }), a.sum,
      most < now.length && h('p', { text: t('musicOver', { n: most, all: now.length }) })))
    rows.replaceChildren(...now.map(songRow))
    nothing.textContent = now.length ? '' : t('musicNone')
    sum()
    marks()
    if (focus && !shelf.offsetWidth) (rows.querySelector('button') ?? tools.querySelector('button')).focus()
  }
  const sum = () => {
    const known = now.every(s => tags.get(key(s))?.seconds)
    if (open.sum) open.sum.textContent = [t('musicCount', { n: now.length }),
      known && now.length && duration(now.reduce((n, s) => n + tags.get(key(s)).seconds, 0))].filter(Boolean).join(' · ')
  }
  const key = s => s.path + s.time + s.size
  function songRow(s, i) {
    s.album = open
    const name = h('strong'), under = h('small'), time = h('span', { class: 'sound-time' }), mark = h('span', { class: 'sound-mark' })
    s.button = h('button', { type: 'button', onClick: () => player.path === s.path ? player.toggle() : start(s) },
      mark, h('div', {}, name, under), time)
    const options = e => menu(e, [
      { text: t(player.on && player.path === s.path ? 'soundPause' : 'soundPlay'), run: () => s.button.click() },
      { text: t('menuDownload'), href: fileUrl(s.path, true), download: s.file }, null,
      { text: t('menuDelete'), key: 'menuDelete', scope: 'music', danger: true, run: () => remove(s) }])
    s.fill = () => {
      const { title, artist, seconds } = tags.get(key(s)) ?? {}
      name.textContent = title || s.name
      // The Cardputer shows the name of the file. A number in front of the title says nothing new.
      under.textContent = [artist !== s.album.artist && artist, title && title !== s.name.replace(/^\d+[ ._-]+/, '') && s.name].filter(Boolean).join(' · ')
      time.textContent = seconds ? duration(seconds) : ''
      s.title = title || s.name
      s.seconds = seconds
    }
    s.mark = () => {
      const mine = player.path === s.path
      mark.replaceChildren(h('span', { text: i + 1 }), playIcon(mine && player.on))
      s.button.setAttribute('aria-current', String(mine))
    }
    s.row = h('li', { class: s.fits ? '' : 'over', title: `${s.file} · ${size(s.size)}`, onContextmenu: options }, s.button,
      h('button', { type: 'button', class: 'ib', 'aria-label': t('fileActions', { name: s.name }), 'aria-haspopup': 'menu', onClick: options },
        icon('M3 8h.1M8 8h.1M13 8h.1', { stroke: 2.4 })))
    s.row.look = () => read(s)
    s.fill()
    if (!tags.has(key(s))) seen.observe(s.row)
    return s.row
  }
  function marks() { for (const s of now) s.mark() }

  // The start of the file has the tags and tells the length. The rest is not fetched.
  async function read(s) {
    const stop = reading = new AbortController()
    try {
      const from = (await request('GET', fileUrl(s.path), { signal: stop.signal })).body.getReader()
      let got = new Uint8Array(0), found = { need: 1 }
      while (got.length < Math.min(found.need, START)) {
        const { done, value } = await from.read()
        if (done) break
        const next = new Uint8Array(got.length + value.length)
        next.set(got)
        next.set(value, got.length)
        got = next
        if (got.length >= found.need || got.length >= START) found = tagsOf(got, s.size)
      }
      tags.set(key(s), tagsOf(got, s.size))
    } finally { stop.abort() }
    s.fill()
    if (player.path === s.path) player.tell(sound(s))
    if (now.includes(s)) sum()
  }

  const sound = s => ({ path: s.path, title: s.title, seconds: s.seconds,
    detail: [tags.get(key(s))?.artist || s.album.artist, titled(s.album)].filter(Boolean).join(' · ') })
  function start(s) {
    line = now
    player.play(sound(s))
  }
  function step(by) {
    const next = line[line.findIndex(s => s.path === player.path) + by]
    if (next) player.play(sound(next))
  }

  async function load(want = open?.folder) {
    if (busy) return
    const mine = ++loads
    say(t('loading'))
    let r
    try {
      r = await folder('/music')
      if (mine !== loads || gone) return
      missing = false
      say('')
    } catch (e) {
      if (mine !== loads || gone) return
      missing = e.word === 'missing'
      say(missing ? '' : errorText(e), true)
      if (!missing) return
      r = { entries: [], total, free }
    }
    ;({ total, free } = r)
    seen.disconnect()
    waiting.clear()
    info.clear()
    all = albums(r.entries)
    shelf.replaceChildren(...all.map(albumRow))
    const root = all.at(-1)
    if (root && !root.folder) look(root, r.entries)
    count.textContent = t('musicTotal', { n: all.length })
    space.textContent = total ? t('space', { free: size(free), total: size(total) }) : ''
    const a = all.find(x => x.folder === want) ?? all[0]
    body.classList.toggle('bare', !all.length)
    if (a) return show(a, body.classList.contains('inside'))
    open = undefined
    now = []
    body.classList.remove('inside')
    head.replaceChildren()
    rows.replaceChildren()
    nothing.textContent = t('musicEmpty')
  }

  // Runs what changes the card. Then the list is read again.
  async function change(work) {
    if (busy) return
    busy = true
    tools.inert = true
    say('')
    let error, done
    try { done = await work() } catch (e) { error = errorText(e) }
    cardChanged(open?.path ?? '/music')
    busy = false
    tools.inert = false
    progress.hidden = true
    if (gone) return
    await load(done?.folder)
    if (error || done?.text) say(error || done.text, error || done.error)
  }
  const makeRoot = async () => {
    if (missing) await request('POST', '/api/folder?path=/music')
    missing = false
  }
  async function create() {
    if (busy) return
    const typed = await ask(t('musicName'), t('musicCreate'), { field: t('musicForm'), danger: false }), name = typed && cleanName(typed, 131)
    if (!name) return
    change(async () => {
      await makeRoot()
      await request('POST', '/api/folder?path=' + q('/music/' + name))
      body.classList.add('inside')
      return { folder: name }
    })
  }
  async function remove(s) {
    if (busy || !await ask(t('confirmDelete', { name: s.file }), t('yesDelete'))) return
    const i = now.indexOf(s)
    if (player.path === s.path) player.stop()
    await change(() => removeFile(s.path))
    ;(now[Math.min(i, now.length - 1)]?.button ?? open?.button)?.focus()
  }
  function upload(files) {
    if (!files.length) return
    const to = open ?? album('')
    change(async () => {
      let sent = 0, text = ''
      await makeRoot()
      const taken = new Map((await folder(to.path)).entries.map(e => [e.name.toLowerCase(), e]))
      for (const f of files) {
        // The ending stays when a long name is cut to what is left of a path.
        const [, base, end] = /^(.*?)(\.[^.]*)?$/s.exec(f.name), name = cleanName(base, 250 - new TextEncoder().encode(to.path).length) + (end ?? '')
        if (!isSong(name)) { text = t('musicOnly'); continue }
        const old = taken.get(name.toLowerCase())
        if (old && (old.dir || !await ask(t('confirmReplace', { name }), t('yesReplace')))) continue
        if (gone) return
        // Known before the whole file has gone over the cable for nothing.
        if (total && f.size > free) { text = f.name + ' · ' + t('e_full'); continue }
        const path = to.path + '/' + (old?.name ?? name)
        if (player.path === path) player.stop()
        const update = p => {
          progress.value = p
          say(t('sending', { name, p: Math.round(p * 100) }))
        }
        update(0)
        progress.hidden = false
        try {
          const e = await put(path, f, old?.time ?? 0, { progress: update })
          taken.set(name.toLowerCase(), e)
          free -= e.size
          sent++
        } catch (e) { text = name + ' · ' + (e.word === 'changed' ? t('fileChanged') : errorText(e)) }
        progress.hidden = true
      }
      return { folder: to.folder, text: text || (sent ? t('fileSent', { n: sent }) : ''), error: !!text }
    })
  }
  function back() {
    body.classList.remove('inside')
    open?.button.focus()
  }

  body.addEventListener('dragover', e => {
    if (![...e.dataTransfer.types].includes('Files')) return
    e.preventDefault()
    if (!busy && box.hidden) body.classList.add('drop')
  })
  body.addEventListener('dragleave', e => { if (!body.contains(e.relatedTarget)) body.classList.remove('drop') })
  body.addEventListener('drop', e => {
    e.preventDefault()
    body.classList.remove('drop')
    if (box.hidden) upload([...e.dataTransfer.files].filter(f => f.size || f.type))
  })
  // The keys walk the list that has the focus.
  const walk = to => moveInList((shelf.contains(document.activeElement) ? all : now).map(x => x.button), to)
  const commands = {
    musicNew: create, upload: () => picker.click(), prefsReload: () => load(), keyUp: () => walk('ArrowUp'), keyDown: () => walk('ArrowDown'),
    menuDelete: () => { const s = now.find(s => s.row.contains(document.activeElement)); if (s) remove(s) },
  }
  const off = onCardChange(path => { if (!busy && box.hidden && (!path || path.startsWith('/music') || path === '/')) load() })
  // From the search: the folder of an album.
  const pick = to => { body.classList.add('inside'); return load(String(to).split('/')[2] ?? '') }
  if (first) pick(first)
  else load()
  return {
    open: pick,
    get commands() { return busy || !box.hidden ? null : commands },
    dispose() { gone = true; off(); seen.disconnect(); reading?.abort(); player.stop() },
  }
}
