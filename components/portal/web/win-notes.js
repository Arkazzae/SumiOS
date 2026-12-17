// Notes: plain text files in /notes, the name is the title, as the device's Notes keeps them.
import { cleanName, freeName, list, put, q, request, text } from './api.js'
import { cardChanged, localNow } from './device.js'
import { h } from './dom.js'
import { errorText, t, when } from './i18n.js'

const BOX = /^- \[([ xX])\] (.*)$/

// The first lines of a note, with boxes drawn for "- [ ]" and "- [x]" items.
export function notePreview(body, lines) {
  const out = h('span', { class: 'preview' })
  for (const line of body.split('\n').filter(l => l.trim()).slice(0, lines)) {
    const m = BOX.exec(line)
    if (!m) out.append(h('span', { class: 'pv-line', text: line }))
    else {
      const done = m[1] !== ' '
      out.append(h('span', { class: `pv-line item${done ? ' done' : ''}` },
        h('span', { class: 'box', 'aria-hidden': 'true' }), h('span', { class: 'sr', text: done ? '[x] ' : '[ ] ' }), h('span', { text: m[2] })))
    }
  }
  return out
}

export function makeNotes(body, ctx, first) {
  let notes = [], note = null, saving = false
  const previews = new Map(), copies = new Map()
  const count = h('span', { class: 'count' })
  const listEl = h('div', { class: 'note-list', role: 'list' })
  const title = h('input', { class: 'note-title', 'aria-label': t('noteTitle'), maxlength: 240 })
  const area = h('textarea', { class: 'note-text', 'aria-label': t('noteText'), spellcheck: 'true' })
  const day = h('span', { class: 'note-day' })
  const footer = h('span', { class: 'note-path' })
  const status = h('span', { class: 'note-status', role: 'status', 'aria-live': 'polite' })
  const banner = h('div', { class: 'banner', hidden: true })
  const saveButton = h('button', { type: 'button', class: 'btn dark', text: t('save'), onClick: save })

  const path = name => `/notes/${name}`
  const dirty = () => note && (note.text !== area.value || note.title !== title.value)
  const say = s => { status.textContent = s }

  async function load() {
    try {
      const r = await list('/notes')
      notes = r.entries.filter(e => !e.dir && e.name.toLowerCase().endsWith('.txt')).sort((a, b) => b.time - a.time)
    } catch (e) {
      notes = []
      if (e.word !== 'missing') say(errorText(e))
    }
    renderList()
    // Previews of the newest dozen, read once each.
    for (const e of notes.slice(0, 12)) {
      const key = `${e.name}@${e.time}`
      if (previews.has(key)) continue
      try {
        previews.set(key, (await text(path(e.name))).split('\n').find(l => l.trim()) ?? '')
        renderList()
      } catch {}
    }
  }

  function renderList() {
    count.textContent = t('notesCount', { n: notes.length })
    const now = localNow()
    listEl.replaceChildren(...notes.map(e => {
      const name = e.name.slice(0, -4), copy = copies.get(e.name)
      const line = previews.get(`${e.name}@${e.time}`)
      const first = line === undefined ? '' : (BOX.exec(line)?.[2] ?? line)
      return h('button', { type: 'button', role: 'listitem', class: `note-item${note?.name === e.name ? ' on' : ''}${copy ? ' copy' : ''}`,
        'aria-current': note?.name === e.name ? 'true' : null, onClick: () => open(path(e.name)) },
      h('span', { class: 'ni-head' }, h('span', { class: 'ni-title', text: name }), h('span', { class: 'ni-day', text: when(e.time, now) })),
      h('span', { class: 'ni-line', text: copy ? t('copyNote', { time: copy }) : first }))
    }))
    if (!notes.length) listEl.append(h('p', { class: 'ni-empty', text: t('noNotes') }))
  }

  function show() {
    title.value = note.title
    area.value = note.text
    day.textContent = note.time ? when(note.time, localNow()) : ''
    footer.textContent = note.name ? t('noteFooter', { path: path(note.name) }) : t('noteNew')
    banner.hidden = true
    say('')
    renderList()
  }

  async function open(p) {
    const name = p.split('/').pop()
    const e = notes.find(n => n.name === name)
    try {
      const body = await text(p)
      note = { name, title: name.slice(0, -4), text: body, time: e?.time ?? 0 }
      show()
    } catch (err) {
      say(errorText(err))
    }
  }

  function fresh() {
    note = { name: null, title: '', text: '', time: 0 }
    show()
    title.focus()
  }

  // The device makes "Title 2.txt" when "Title.txt" is taken.
  const nameFor = (wanted, except) => freeName(notes.map(n => n.name).filter(n => n !== except),
    n => n === 1 ? `${wanted}.txt` : `${wanted} ${n}.txt`)

  async function ensureFolder() {
    try { await request('POST', '/api/folder?path=/notes') } catch (e) { if (e.word !== 'exists') throw e }
  }

  async function save() {
    if (!note || saving) return
    saving = true
    say(t('saving'))
    try {
      await ensureFolder()
      await load()
      const wanted = cleanName(title.value) || t('untitled')
      let name = note.name
      if (!name) name = nameFor(wanted)
      else if (wanted !== note.title) {
        const to = nameFor(wanted, note.name)
        await request('POST', `/api/move?from=${q(path(note.name))}&to=${q(path(to))}`)
        name = to
      }
      const entry = await put(path(name), new Blob([area.value]), note.name ? note.time : undefined)
      note = { name, title: name.slice(0, -4), text: area.value, time: entry.time }
      await load()
      show()
      say(t('saved'))
      cardChanged('/notes')
    } catch (e) {
      if (e.word === 'changed') conflict(e.body.time)
      else say(errorText(e))
    } finally {
      saving = false
    }
  }

  // The note changed on the device while it was edited here: keep both.
  function conflict(time) {
    say('')
    const copyButton = h('button', { type: 'button', class: 'btn yellow', text: t('saveCopy'), onClick: saveCopy })
    banner.replaceChildren(h('span', { text: t('conflict', { time: when(time, localNow()) }) }), copyButton,
      h('button', { type: 'button', class: 'btn yellow', text: t('reload'), onClick: () => open(path(note.name)) }))
    banner.hidden = false
    copyButton.focus()
  }

  async function saveCopy() {
    try {
      const base = `${cleanName(title.value) || t('untitled')} (${t('copySuffix')}`
      const name = freeName(notes.map(n => n.name), n => n === 1 ? `${base}).txt` : `${base} ${n}).txt`)
      const entry = await put(path(name), new Blob([area.value]))
      copies.set(name, when(entry.time, localNow()))
      note = { name, title: name.slice(0, -4), text: area.value, time: entry.time }
      await load()
      show()
      say(t('saved'))
      cardChanged('/notes')
    } catch (e) {
      say(errorText(e))
    }
  }

  const changed = () => say(dirty() ? t('unsaved') : '')
  title.addEventListener('input', changed)
  area.addEventListener('input', changed)
  body.addEventListener('keydown', e => {
    if ((e.ctrlKey || e.metaKey) && e.key === 's') {
      e.preventDefault()
      save()
    }
  })

  body.classList.add('notes-pane')
  body.append(
    h('div', { class: 'note-side' },
      h('div', { class: 'note-side-head' }, count, h('button', { type: 'button', class: 'btn outline', text: t('newNote'), onClick: fresh })),
      listEl),
    h('div', { class: 'note-main' },
      banner,
      h('div', { class: 'note-head' }, title, day),
      area,
      h('div', { class: 'note-foot' }, footer, status, saveButton)))

  load().then(() => {
    if (first) open(first)
    else if (notes.length) open(path(notes[0].name))
    else fresh()
  })
  return { open }
}
