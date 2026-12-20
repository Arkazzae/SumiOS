import { fileUrl, request } from './api.js'
import { localNow } from './device.js'
import { h, icon } from './dom.js'
import { fold, locale, t, when } from './i18n.js'
import { NOTE_LIMIT, snippet } from './note-text.js'
import { hint, moveInList } from './shortcuts.js'

const lens = 'M11 6.5a4.5 4.5 0 1 1-9 0 4.5 4.5 0 1 1 9 0M10 10l4 4'
const sortIcon = 'M2 3h7M2 7h5M2 11h3M12 3v10M9.5 10.5 12 13l2.5-2.5'
const path = name => '/notes/' + name

export function makeNoteList(open, context, back) {
  const count = h('span', { class: 'note-count', role: 'status' })
  const results = h('div', { class: 'note-list' })
  const empty = h('p', { class: 'ni-empty', hidden: true })
  const skipped = h('p', { class: 'ni-empty', hidden: true, text: t('noteSkipped') })
  const search = hint(h('input', { type: 'search', placeholder: t('noteSearch'), 'aria-label': t('noteSearch'),
    onInput: () => { filter(); scan() } }), 'noteSearch', 'notes')
  const sort = h('select', { 'aria-label': t('noteSort'), onChange: () => { order(); scan() } },
    t('noteSorts').map((text, i) => h('option', { value: String(i), text })))
  const side = h('div', { class: 'note-side' },
    h('div', { class: 'note-search' }, h('label', {}, icon(lens, { stroke: 1.4 }), search),
      h('label', { class: 'ib', title: t('noteSort') }, icon(sortIcon, { size: 18, stroke: 1.35 }), sort)),
    h('div', { class: 'note-results' }, results, empty, skipped), count)
  let rows = [], pending
  const query = () => fold(search.value.trim())
  const visible = () => rows.filter(r => !r.button.hidden).map(r => r.button)
  const move = key => moveInList(visible(), key)

  function order() {
    const byName = new Intl.Collator(locale(), { numeric: true, sensitivity: 'base' })
    rows.sort((a, b) => sort.value === '2' ? byName.compare(a.name, b.name)
      : sort.value === '1' ? a.time - b.time : b.time - a.time)
    results.replaceChildren(...rows.map(r => r.button))
    sort.parentElement.title = t('noteSort') + ' · ' + sort.selectedOptions[0].text
  }

  function highlight(el, value, term) {
    const at = term ? fold(value).indexOf(term) : -1
    if (at < 0) el.textContent = value
    else el.replaceChildren(value.slice(0, at), h('mark', { text: value.slice(at, at + term.length) }), value.slice(at + term.length))
  }
  function update(row, term) {
    const value = row.value ?? ''
    row.button.hidden = !!term && !fold(row.title).includes(term) && !fold(value).includes(term)
    if (!row.button.hidden) {
      highlight(row.heading, row.title, term)
      highlight(row.line, snippet(value, term), term)
    }
  }
  function status(term) {
    const matches = term ? visible().length : rows.length
    const reading = term && rows.some(r => r.value === undefined)
    count.textContent = reading ? t('noteSearching') : t('notesCount', { n: matches })
    empty.hidden = !!matches || !!reading
    empty.textContent = t(term ? 'noteEmpty' : 'noNotes')
    skipped.hidden = !term || !rows.some(r => r.value === null)
  }
  function filter() {
    const term = query()
    for (const row of rows) update(row, term)
    status(term)
  }

  // Read at most one file at a time. Only a search needs more than the first dozen
  // previews. Files larger than the device editor's limit are opened on demand only.
  async function scan() {
    if (pending) return
    const controller = pending = new AbortController()
    while (!controller.signal.aborted) {
      const row = (query() ? rows : rows.slice(0, 12)).find(r => r.value === undefined)
      if (!row) break
      let value = null
      try {
        const res = await request('GET', fileUrl(path(row.name)), { signal: controller.signal })
        value = (await res.text()).replace(/\r\n?/g, '\n')
      } catch {}
      if (controller.signal.aborted) return
      if (row.value === undefined) row.value = value
      const term = query()
      update(row, term)
      status(term)
    }
    pending = null
  }

  function select(note) {
    for (const row of rows) {
      const current = row.name === note.name
      row.button.classList.toggle('on', current)
      if (current) {
        row.button.setAttribute('aria-current', 'true')
        row.value = note.text
        update(row, query())
      } else row.button.removeAttribute('aria-current')
    }
    status(query())
  }

  function reset(entries, note, reuse = false) {
    pending?.abort()
    pending = null
    const now = localNow()
    // Saving one note should not have to read all the others from the SD card again.
    const cached = new Map(reuse ? rows.map(row => [row.name, row]) : [])
    rows = entries.map(({ name, time, size }) => {
      const title = name.slice(0, -4)
      const heading = h('span', { class: 'ni-title' })
      const line = h('span', { class: 'ni-line' })
      const button = h('button', { type: 'button', class: 'note-item', title,
        onClick: () => open(path(name)), onContextmenu: e => context(e, name) },
        heading, line, h('span', { class: 'ni-day', text: when(time, now) }))
      const old = cached.get(name)
      const value = old && old.time === time && old.size === size ? old.value : size > NOTE_LIMIT ? null : undefined
      return { button, heading, line, name, title, time, size, value }
    })
    order()
    if (note) select(note)
    filter()
    scan()
  }

  side.addEventListener('keydown', async e => {
    if (e.isComposing || e.ctrlKey || e.metaKey || e.altKey || e.shiftKey || e.target === sort) return
    if (e.key === 'Escape') {
      e.preventDefault()
      if (search.value) { search.value = ''; filter(); search.focus() }
      else back()
    } else if (e.target === search && ['Enter', 'ArrowDown', 'ArrowUp'].includes(e.key)) {
      e.preventDefault()
      if (e.key !== 'Enter') return move(e.key)
      const first = rows.find(row => !row.button.hidden)
      if (first && await open(path(first.name))) back()
    }
  })
  return {
    side, reset, select, move, dispose: () => pending?.abort(),
    get searching() { return document.activeElement === search },
    clear: () => { search.value = ''; filter() },
    focus: () => { search.focus(); search.select() },
  }
}
