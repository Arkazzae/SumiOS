// Notes: plain text files in /notes, the name is the title, as the device's Notes keeps them.
import { cleanName, fileUrl, freeName, list, put, q, request, text } from './api.js'
import { cardChanged, localNow } from './device.js'
import { download, h, icon, PATHS } from './dom.js'
import { errorText, t, when } from './i18n.js'
import { makeNoteEditor } from './note-editor.js'
import { makeNoteList } from './note-list.js'
import { BOX } from './note-text.js'
import { hint } from './shortcuts.js'

// The first lines of a note, with boxes drawn for "- [ ]" and "- [x]" items.
export function notePreview(body, lines) {
  const out = h('span', { class: 'preview' })
  for (const line of body.split(/\r?\n/).filter(l => l.trim()).slice(0, lines)) {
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

const path = name => '/notes/' + name
const blank = () => ({ name: null, title: '', text: '', time: 0 })
const sidebar = 'M1.5 2.5h13v11h-13zM6 3v10'
const moreIcon = 'M3 8h.1M8 8h.1M13 8h.1'
const disk = 'M2 2h9l3 3v9H2zM5 2v4h5V2M5 14V9h6v5'

export function makeNotes(body, { menu, openApp, frame }, first) {
  let notes = [], note = blank(), saving = false, opening = false, disposed = false
  let compact = body.clientWidth < 650, browsing = false, collapsed = false
  const editor = makeNoteEditor(changed)
  const { title, day, area, sheet } = editor
  const library = makeNoteList(open, context, () => write(true))
  const status = h('span', { class: 'note-status', role: 'status' })
  const banner = h('div', { class: 'note-banner', role: 'alert', hidden: true })
  const footer = h('span', { class: 'note-path' })
  const sideButton = h('button', { type: 'button', class: 'ib', 'aria-label': t('noteSide'), title: t('noteSide'),
    onClick: toggleSide }, icon(sidebar, { size: 19, stroke: 1.35 }))
  const newButton = hint(h('button', { type: 'button', class: 'note-new', onClick: fresh, 'aria-label': t('newNote') },
    icon('M3 8h10M8 3v10'), h('span', { text: t('newNote') })), 'newNote', 'notes')
  const more = h('button', { type: 'button', class: 'ib', 'aria-label': t('noteMore'), title: t('noteMore'),
    'aria-haspopup': 'menu', onClick: options }, icon(moreIcon, { size: 18, stroke: 2.5 }))
  const saveButton = hint(h('button', { type: 'button', class: 'btn yellow', onClick: () => save() },
    icon(disk, { stroke: 1.4 }), t('save')), 'save', 'notes')
  const actions = h('div', { class: 'note-actions' }, ...editor.tools, h('span', { class: 'grow' }), more, saveButton)
  const main = h('div', { class: 'note-main' }, banner, sheet,
    h('div', { class: 'note-foot' }, footer, status, editor.stats))

  const dirty = () => note.text !== area.value || note.title !== title.value
  const discard = () => !saving && !opening && (!dirty() || window.confirm(t('keyDiscard')))
  function say(message) {
    status.textContent = status.title = message
    status.classList.toggle('pending', dirty())
    footer.hidden = !!message
  }
  function changed() {
    if (!saving) say(dirty() ? t('unsaved') : '')
  }

  // At phone widths the library and the editor take turns using the whole window.
  function layout() {
    library.side.hidden = compact ? !browsing : collapsed
    actions.hidden = main.hidden = compact && browsing
    sideButton.setAttribute('aria-expanded', String(!library.side.hidden))
  }
  const resize = new ResizeObserver(([entry]) => {
    if (!entry.contentRect.width) return
    const small = entry.contentRect.width < 650
    if (compact === small) return
    compact = small
    browsing = library.searching
    layout()
  })
  function write(focus = false) {
    browsing = false
    layout()
    if (focus) editor.focus()
  }
  function find() {
    if (compact) browsing = true
    else collapsed = false
    layout()
    library.focus()
  }
  function toggleSide() {
    if (library.side.hidden) return find()
    if (!compact) collapsed = true
    write(true)
  }

  function downloadNote() {
    const name = cleanName(title.value) || t('untitled')
    download(new Blob([area.value], { type: 'text/plain;charset=utf-8' }), name + '.txt')
  }
  const showFiles = { text: t('menuShowFiles'), run: () => openApp('files', '/notes') }
  function options(e) {
    menu(e, [
      { text: t('saveCopy'), key: 'saveCopy', scope: 'notes', run: () => save(true) },
      { text: t('noteDownload'), run: downloadNote },
      null, showFiles, { text: t('prefsReload'), key: 'prefsReload', scope: 'notes', run: refresh },
    ])
  }
  function context(e, name) {
    menu(e, [
      { text: t('menuOpen'), run: () => open(path(name)) },
      { text: t('menuRename'), run: async () => {
        if (await open(path(name))) { title.focus(); title.select() }
      } },
      name === note.name ? { text: t('noteDownload'), run: downloadNote }
        : { text: t('noteDownload'), href: fileUrl(path(name), true), download: name },
      null, showFiles,
    ])
  }

  function metadata() {
    day.textContent = note.time ? when(note.time, localNow()) : t('noteNew')
    footer.textContent = note.name ? path(note.name) : ''
    footer.title = note.name ? t('noteFooter', { path: path(note.name) }) : ''
    banner.hidden = true
    say('')
  }
  function show(next, relist = false) {
    note = next
    editor.show(note)
    metadata()
    if (relist) library.reset(notes, note)
    else library.select(note)
    write()
  }
  function fresh() {
    if (!discard()) return
    library.clear()
    show(blank())
    title.focus()
  }

  async function entries(create = false) {
    try {
      const result = await list('/notes')
      return result.entries.filter(e => !e.dir && e.name.toLowerCase().endsWith('.txt')).sort((a, b) => b.time - a.time)
    } catch (e) {
      if (e.word !== 'missing') throw e
      if (create) await request('POST', '/api/folder?path=/notes')
      return []
    }
  }

  function busy() {
    sheet.inert = opening
    newButton.disabled = saveButton.disabled = more.disabled = saving || opening
    for (const button of editor.tools) button.disabled = opening
  }
  async function open(p, reload = false) {
    if (opening || saving) return false
    const name = p?.split('/').pop()
    if (name && name === note.name && !reload) { write(true); return true }
    if (!discard()) return false
    opening = true
    busy()
    say(t('loading'))
    try {
      const relist = reload || !notes.some(n => n.name === name)
      if (relist) notes = await entries()
      const entry = name ? notes.find(n => n.name === name) : notes[0]
      let next = blank()
      if (entry || name) {
        const file = entry?.name ?? name
        const value = (await text(path(file))).replace(/\r\n?/g, '\n')
        next = { name: file, title: file.slice(0, -4), text: value, time: entry?.time ?? 0 }
      }
      if (disposed) return false
      show(next, relist)
      return true
    } catch (e) {
      if (!disposed) {
        if (!note.name && !dirty()) editor.show(note)
        library.reset(notes, note)
        write()
        say(errorText(e))
      }
      return false
    } finally {
      opening = false
      busy()
    }
  }
  const refresh = () => open(note.name && path(note.name), true)

  function conflict(time) {
    say('')
    const copy = hint(h('button', { type: 'button', class: 'btn yellow', text: t('saveCopy'),
      onClick: () => save(true) }), 'saveCopy', 'notes')
    banner.replaceChildren(h('span', { text: t('conflict', { time: when(time, localNow()) }) }), copy,
      h('button', { type: 'button', class: 'btn', text: t('reload'), onClick: refresh }))
    banner.hidden = false
    copy.focus()
  }

  async function save(copy = false) {
    if (opening || saving) return
    // Keep edits made while the network request is in flight dirty, including edits to the title.
    const head = title.value, value = area.value
    const wanted = cleanName(head) || t('untitled')
    saving = true
    busy()
    say(t('saving'))
    try {
      notes = await entries(true)
      const original = copy ? null : note.name
      const names = notes.map(n => n.name).filter(n => n !== original)
      let name = original
      if (copy) {
        const base = wanted + ' (' + t('copySuffix')
        name = freeName(names, n => n === 1 ? base + ').txt' : base + ' ' + n + ').txt')
      } else if (!original || wanted !== note.title) {
        name = freeName(names, n => n === 1 ? wanted + '.txt' : wanted + ' ' + n + '.txt')
      }
      if (original && original !== name) {
        // A conflict must not rename someone else's update before the user can choose.
        const current = notes.find(n => n.name === original)
        if (current && current.time > note.time) return conflict(current.time)
        const moved = await request('POST', '/api/move?from=' + q(path(original)) + '&to=' + q(path(name)))
        // A rename can succeed even if the following upload fails. Keep the new path for retry.
        const entry = await moved.json()
        note = { ...note, name, title: name.slice(0, -4), time: entry.time }
        notes = [entry, ...notes.filter(n => n.name !== original)]
        if (!disposed) library.reset(notes, note, true)
      }
      const entry = await put(path(name), new Blob([value]), original ? note.time : 0)
      note = { name, title: name.slice(0, -4), text: value, time: entry.time }
      if (title.value === head) title.value = note.title
      title.removeAttribute('placeholder')
      notes = [entry, ...notes.filter(n => n.name !== original && n.name !== name)]
      if (!disposed) {
        metadata()
        library.clear()
        library.reset(notes, note, true)
        say(t(dirty() ? 'unsaved' : 'saved'))
      }
      cardChanged('/notes')
    } catch (e) {
      if (e.word === 'changed' && !copy && note.name) conflict(e.body.time)
      else say(e.word === 'changed' ? t('e_exists') : errorText(e))
    } finally {
      saving = false
      busy()
    }
  }

  body.classList.add('notes-pane')
  const nav = h('div', { class: 'note-nav' }, sideButton, newButton), bar = h('div', { class: 'note-bar' }, nav, actions)
  body.append(bar, h('div', { class: 'note-layout' }, library.side, main))
  frame({ bar, side: nav })
  resize.observe(body)
  layout()
  open(first, true)
  function dispose() {
    disposed = true
    resize.disconnect()
    library.dispose()
  }
  const edit = run => () => {
    if (opening) return
    write()
    run()
  }
  // An external open may follow an upload in Files. Keep the current draft if it is being edited.
  return { open: path => open(path, !dirty()), dirty, dispose, commands: {
    newNote: fresh, save, saveCopy: () => save(true), noteSearch: find, prefsReload: refresh,
    keyUp: () => library.move('ArrowUp'), keyDown: () => library.move('ArrowDown'),
    noteView: edit(editor.commands.noteView), noteChecklist: edit(editor.commands.noteChecklist),
    noteBullets: edit(editor.commands.noteBullets), noteTick: edit(editor.commands.noteTick),
  } }
}
