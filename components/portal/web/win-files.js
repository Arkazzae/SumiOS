// Files on the card. The list, icons, menus and keyboard commands share the same entries.
import { fileUrl, list, put, q, request } from './api.js'
import { cardChanged, localNow, onCardChange } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { editorFor, fileIcon, folderIcon, join, makeInspector, ordered, PLACES } from './file-view.js'
import { errorText, fold, size, t, when } from './i18n.js'
import { hint, moveInList } from './shortcuts.js'

const badName = n => !n || n === '.' || n === '..' || /[\x00-\x1f\x7f\\/:*?"<>|]/.test(n) || new TextEncoder().encode(n).length > 255
const columns = { name: 'colName', size: 'colSize', time: 'colTime' }
const viewKey = 'sumios.files.view'

export function makeFiles(body, { menu, openApp, frame }, first) {
  let path = '/', entries = [], busy = false, disposed = false, loading = false, kept = false
  let selected, total = 0, free = 0, sort = 'name', reverse = false, grid = false
  let history = [], index = -1, known = false
  try { grid = localStorage.getItem(viewKey) === 'grid' } catch {}
  const crumbs = h('nav', { class: 'crumbs', 'aria-label': t('path') })
  const rows = h('tbody')
  const count = h('span')
  const space = h('span')
  const inspector = makeInspector(openApp, () => preview(null, true), preview)
  const message = h('p', { class: 'msg', role: 'status' })
  const progress = h('progress', { max: 1, hidden: true, 'aria-label': t('upload') })
  const ask = h('div', { class: 'ask', role: 'alertdialog', hidden: true })
  const picker = h('input', { type: 'file', multiple: true, hidden: true, onChange: () => {
    upload([...picker.files])
    picker.value = ''
  } })
  const available = () => !busy && !disposed && !loading && ask.hidden && !rows.querySelector('.inline')
  const say = (s, error = false) => {
    message.textContent = s
    message.classList.toggle('error', error)
  }
  const tool = (id, d, run, cls = 'ib') => hint(h('button', { type: 'button', class: cls, 'aria-label': t(id),
    onClick: run }, icon(d, { size: 17, stroke: 1.4 }), cls === 'ib' ? null : h('span', { text: t(id) })), id, 'files')
  const back = tool('fileBack', 'M10 3L5 8l5 5', () => jump(-1))
  const forward = tool('fileForward', 'M6 3l5 5-5 5', () => jump(1))
  const up = tool('keyParent', 'M3 7l5-5 5 5M8 3v11', parent)
  const refresh = tool('prefsReload', 'M14 7a6 6 0 1 0-1 4M14 2v5H9', () => load())
  const icons = tool('fileGrid', 'M2 2h4.5v4.5H2zM9.5 2H14v4.5H9.5zM2 9.5h4.5V14H2zM9.5 9.5H14V14H9.5z', () => view(true))
  const lines = tool('fileList', 'M2 3.5h.3M2 8h.3M2 12.5h.3M5.5 3.5H14M5.5 8H14M5.5 12.5H14', () => view(false))
  const create = tool('newFolder', 'M8 13H1.5V3h5l1.5 2h6.5v3M10 12h5M12.5 9.5v5', newFolder, 'btn')
  const send = tool('upload', 'M8 11V2M4.5 5.5 8 2l3.5 3.5M2 10v4h12v-4', () => picker.click(), 'btn primary')
  const search = hint(h('input', { type: 'search', onInput: () => {
    if (selected && getComputedStyle(main).display === 'none') preview(null)
    filter()
  }, autocomplete: 'off',
    'aria-label': t('keyFind'), placeholder: t('keyFind') }), 'keyFind', 'files')
  const field = h('label', { class: 'file-search' }, icon('M11 6.5a4.5 4.5 0 1 1-9 0 4.5 4.5 0 1 1 9 0M10 10l4 4'), search)
  const empty = h('p', { class: 'empty', hidden: true })
  const header = h('tr')
  const sortPicker = h('select', { 'aria-label': t('fileSort'), onChange: () => {
    const [key, direction] = sortPicker.value.split('-')
    order(key, direction === 'desc')
  } })
  for (const [key, word] of Object.entries(columns)) {
    const th = h('th', { scope: 'col', class: 'col-' + key })
    th.append(h('button', { type: 'button', text: t(word), onClick: () => order(key, sort === key ? !reverse : key !== 'name') }))
    header.append(th)
    for (const dir of ['asc', 'desc']) sortPicker.append(h('option', { value: key + '-' + dir,
      text: t(word) + (dir === 'asc' ? ' ↑' : ' ↓') }))
  }
  header.append(h('th', { scope: 'col', class: 'acts' }, h('span', { class: 'sr', text: t('colActions') })))
  const table = h('table', { class: 'files' }, h('thead', {}, header), rows)
  const box = h('div', { class: 'table-box', onContextmenu: folderMenu }, table, empty)
  const controls = h('div', { class: 'file-controls' },
    h('div', { class: 'file-nav' }, back, forward, up, crumbs, refresh), field)
  const toolbar = h('div', { class: 'file-toolbar' }, create, send, picker, h('span', { class: 'grow' }),
    h('label', { class: 'ib file-sort', title: t('fileSort') }, icon('M2 3h7M2 7h5M2 11h3M12 3v10M9 10l3 3 3-3'), sortPicker),
    h('div', { class: 'file-mode' }, lines, icons))
  const main = h('div', { class: 'file-main' }, toolbar, box)
  const content = h('div', { class: 'file-content' }, main, inspector.panel)
  body.classList.add('files-pane')
  // The folders the apps keep their files in, as far as the card has them, and the room on it.
  const placeOf = (to, name, symbol) => h('button', { type: 'button', onClick: () => load(to) }, symbol, h('span', { text: name }))
  const shortcuts = [['/', placeOf('/', t('card'), icon('M4 1.5h5.5l3 3v10H4zM6 4v2M8.2 4v2M10.3 5v1.5', { size: 20, stroke: 1.3 }))],
    ...PLACES.map((name, i) => ['/' + name, placeOf('/' + name, t('filePlaces')[i], folderIcon(22, name))])]
  for (const [to, el] of shortcuts) el.hidden = to !== '/'
  const meter = h('progress', { max: 1, 'aria-label': t('fileUsed') })
  const room = h('div', { class: 'file-room', hidden: true }, meter, space)
  const places = h('aside', { class: 'file-places' }, h('nav', { 'aria-label': t('fileCard') }, shortcuts.map(([, el]) => el)), room)
  body.append(h('div', { class: 'file-frame' }, places, h('div', { class: 'file-side' }, controls, content, ask, progress, message,
    h('div', { class: 'file-foot' }, count, h('span', { class: 'file-drop-hint', text: t('dropHint') })))))
  frame({ bar: controls, side: places })

  function showPlaces(root) {
    for (const [to, el] of shortcuts) {
      if (root) el.hidden = to !== '/' && !root.some(e => e.dir && '/' + e.name === to)
      if (to === '/' ? path === '/' : (path + '/').startsWith(to + '/'))
        el.setAttribute('aria-current', 'true')
      else el.removeAttribute('aria-current')
    }
  }

  function lock() {
    controls.inert = toolbar.inert = places.inert = loading || !available()
    box.inert = loading || busy || !ask.hidden
    inspector.panel.inert = !available()
  }
  function view(on, persist = true) {
    grid = on
    main.classList.toggle('grid', grid)
    icons.setAttribute('aria-pressed', String(grid))
    lines.setAttribute('aria-pressed', String(!grid))
    if (persist) {
      try { localStorage.setItem(viewKey, grid ? 'grid' : 'list') } catch {}
    }
  }
  function order(key, desc) {
    sort = key
    reverse = desc
    render()
  }
  function preview(entry, focus = false) {
    const old = selected
    selected = entry
    content.classList.toggle('inspecting', !!entry)
    if (!entry) inspector.clear()
    for (const row of rows.rows) {
      const current = entry && row.entry === entry
      row.classList.toggle('selected', !!current)
      if (current) {
        row.querySelector('.name').setAttribute('aria-current', 'true')
        row.scrollIntoView({ block: 'nearest' })
      }
      else row.querySelector('.name')?.removeAttribute('aria-current')
      if (focus && old && row.entry === old && !row.hidden) row.querySelector('.name')?.focus()
    }
    if (entry) {
      navigation()
      if (entry !== old) inspector.file(path, entry)
    }
  }
  function navigation() {
    const files = [...rows.rows].filter(row => !row.hidden && row.entry && !row.entry.dir)
    inspector.navigation(files.map(row => row.entry), selected)
  }
  function filter() {
    const query = fold(search.value.trim())
    let matches = 0
    for (const row of rows.rows) {
      if (!row.entry) continue
      row.hidden = !fold(row.entry.name).includes(query)
      if (!row.hidden) matches++
      else if (row.entry === selected) preview(null)
    }
    count.textContent = t('fileCount', { n: matches })
    empty.hidden = !!matches || !!rows.querySelector('.inline')
    empty.textContent = t(kept ? 'e_cable' : query ? 'keyNoFiles' : 'emptyFolder')
    if (selected) navigation()
  }
  function jump(step) {
    const to = index + step
    if (history[to]) load(history[to], to)
  }
  function parent() {
    if (path !== '/') load(path.slice(0, path.lastIndexOf('/')) || '/')
  }
  async function load(to = path, at, keepMessage = false) {
    if (!available()) return
    loading = true
    lock()
    if (!keepMessage) say(t('loading'))
    let missing = false
    try {
      // The folder of the vault opens over the cable only. Over Wi-Fi it holds the reason.
      kept = false
      const r = await list(to).catch(e => {
        if (e.word !== 'cable') throw e
        kept = true
        return { path: to, entries: [], total, free }
      })
      if (disposed) return
      if (path !== r.path) { search.value = ''; box.scrollTop = 0 }
      path = r.path
      if (at !== undefined) index = at
      else if (history[index] !== path) {
        history.splice(index + 1, history.length, path)
        if (history.length > 64) history.shift()
        index = history.length - 1
      }
      back.disabled = !index
      forward.disabled = index === history.length - 1
      up.disabled = path === '/'
      ;({ entries, total, free } = r)
      room.hidden = !total
      if (total) {
        meter.value = (total - free) / total
        space.textContent = t('space', { free: size(free), total: size(total) })
      }
      showPlaces(path === '/' ? entries : null)
      if (path !== '/' && !known) list('/', true).then(r => { if (!disposed) showPlaces(r.entries) }, () => { known = false })
      known = true
      if (!keepMessage) say('')
      const parts = path === '/' ? [] : path.slice(1).split('/')
      const crumb = (name, value) => h('button', { type: 'button', class: 'crumb', text: name, title: value,
        'aria-current': path === value ? 'page' : null, onClick: () => load(value) })
      crumbs.replaceChildren(crumb(t('card'), '/'), ...parts.flatMap((p, i) => [
        icon('M6 4l4 4-4 4', { size: 13 }), crumb(p, '/' + parts.slice(0, i + 1).join('/'))]))
      crumbs.scrollLeft = crumbs.scrollWidth
      selected = null
      render()
    } catch (e) {
      say(errorText(e), true)
      missing = e.word === 'missing' && to !== '/'
    } finally {
      loading = false
      lock()
    }
    if (missing) load('/', undefined, true)
  }

  function folderMenu(e) {
    if (!available()) return
    menu(e, [
      { text: t('keyFind'), key: 'keyFind', scope: 'files', run: commands.keyFind },
      { text: t('newFolder'), key: 'newFolder', scope: 'files', run: newFolder },
      { text: t('upload'), key: 'upload', scope: 'files', run: () => picker.click() },
      null, { text: t('menuTerminal'), key: 'menuTerminal', scope: 'files', run: () => openApp('terminal', path) },
      { text: t('prefsReload'), key: 'prefsReload', scope: 'files', run: () => load() },
    ])
  }
  function makeRow(entry) {
    const { name, dir } = entry
    const full = join(path, name)
    const editor = !dir && editorFor(path, name)
    const open = () => {
      if (!available()) return
      if (dir) load(full)
      else preview(selected === entry ? null : entry)
    }
    const row = h('tr', { onContextmenu: options })
    row.entry = entry
    const download = !dir && { href: fileUrl(full, true), download: name }
    function options(e) {
      if (!available()) return
      const items = dir ? [
        { text: t('menuOpen'), run: open },
        { text: t('menuTerminal'), key: 'menuTerminal', scope: 'files', run: () => openApp('terminal', full) },
      ] : [
        { text: t('filePreview'), run: () => preview(entry) },
        ...(editor ? [{ text: t(editor === 'paint' ? 'filePaint' : 'fileNotes'), run: () => openApp(editor, full) }] : []),
        ...(/\.app$/i.test(name) ? [{ text: t('shopInstall') + '…', run: () => openApp('store', full) }] : []),
        ...(download ? [{ text: t('menuDownload'), ...download }] : []),
      ]
      menu(e, [...items, null,
        { text: t('menuRename'), key: 'menuRename', scope: 'files', run: () => rename(entry, row) },
        { text: t('menuDelete'), key: 'menuDelete', scope: 'files', danger: true, run: () => remove(entry) }])
    }
    const link = h('button', { type: 'button', class: dir ? 'name dir' : 'name', title: name,
      'aria-label': dir ? t('openFolder', { name }) : name, onClick: open }, fileIcon(entry, path), h('span', { text: name }))
    const more = h('button', { type: 'button', class: 'ib', 'aria-label': t('fileActions', { name }), 'aria-haspopup': 'menu',
      onClick: options }, icon('M3 8h.1M8 8h.1M13 8h.1', { stroke: 2.4 }))
    row.append(h('th', { scope: 'row' }, link),
      h('td', { class: 'col-size', text: dir ? '' : size(entry.size) }),
      h('td', { class: 'col-time', text: when(entry.time, localNow()) }),
      h('td', { class: 'acts' }, !download ? null : h('a', { class: 'ib', ...download,
        'aria-label': t('download', { name }), title: t('download', { name }) }, icon(PATHS.download)), more))
    return row
  }
  function render() {
    for (const [i, key] of Object.keys(columns).entries())
      header.children[i].setAttribute('aria-sort', sort === key ? (reverse ? 'descending' : 'ascending') : 'none')
    sortPicker.value = sort + (reverse ? '-desc' : '-asc')
    rows.replaceChildren(...ordered(entries, sort, reverse).map(makeRow))
    filter()
    preview(selected)
  }

  // Leave navigation and writes locked until the question or in-place edit finishes.
  function confirm(question, yes) {
    return new Promise(done => {
      const answer = v => {
        ask.hidden = true
        ask.replaceChildren()
        lock()
        done(v)
      }
      const no = h('button', { type: 'button', class: 'btn', text: t('no'), onClick: () => answer(false) })
      ask.replaceChildren(h('p', { id: 'ask-text', text: question }), no,
        h('button', { type: 'button', class: 'btn danger', text: yes, onClick: () => answer(true) }))
      ask.setAttribute('aria-labelledby', 'ask-text')
      ask.onkeydown = e => { if (e.key === 'Escape') { e.preventDefault(); answer(false) } }
      ask.hidden = false
      lock()
      no.focus()
    })
  }
  function inline(row, value, label) {
    preview(null)
    say('')
    empty.hidden = true
    return new Promise(done => {
      const input = h('input', { class: 'field', value, 'aria-label': label, placeholder: label })
      const finish = v => {
        say('')
        form.remove()
        for (const other of rows.rows) other.inert = false
        header.inert = false
        lock()
        done(v)
      }
      const form = h('form', { class: 'inline', onSubmit: e => {
        e.preventDefault()
        const name = input.value.trim()
        if (badName(name)) return say(t('badName'), true)
        if (entries.some(file => file.name !== value && file.name.toLowerCase() === name.toLowerCase()))
          return say(t('e_exists'), true)
        finish(name)
      } }, input, h('button', { type: 'submit', class: 'btn primary', text: t('save') }),
      h('button', { type: 'button', class: 'btn', text: t('cancel'), onClick: () => finish(null) }))
      form.onkeydown = e => { if (e.key === 'Escape') { e.preventDefault(); finish(null) } }
      row.replaceChildren(h('th', { colspan: 4 }, form))
      header.inert = true
      for (const other of rows.rows) other.inert = other !== row
      lock()
      input.focus()
      input.setSelectionRange(0, !row.entry?.dir && value.lastIndexOf('.') > 0 ? value.lastIndexOf('.') : value.length)
    })
  }
  function focusName(name) {
    const row = [...rows.rows].find(r => !r.hidden && r.entry?.name === name)
    row?.querySelector('.name')?.focus()
  }
  async function act(run, name) {
    if (!available()) return
    busy = true
    lock()
    say('')
    try {
      await run()
      cardChanged(path)
      search.value = ''
    } catch (e) { say(errorText(e), true) }
    finally {
      busy = false
      await load(path, undefined, true)
      if (!disposed && body.closest('.active')) focusName(name)
    }
  }
  async function newFolder() {
    if (!available()) return
    const row = h('tr')
    rows.prepend(row)
    const name = await inline(row, '', t('folderName'))
    if (name === null) { render(); create.focus(); return }
    act(() => request('POST', '/api/folder?path=' + q(join(path, name))), name)
  }
  async function rename(e, row) {
    if (!available()) return
    const name = await inline(row, e.name, t('newName'))
    if (name === null || name === e.name) { render(); focusName(e.name); return }
    act(() => request('POST', '/api/move?from=' + q(join(path, e.name)) + '&to=' + q(join(path, name))), name)
  }
  async function remove(e) {
    if (!available()) return
    if (!await confirm(t('confirmDelete', { name: e.name }), t('yesDelete'))) return focusName(e.name)
    act(() => request('DELETE', fileUrl(join(path, e.name))))
  }
  async function upload(files) {
    if (!available() || !files.length) return
    busy = true
    lock()
    const taken = new Map(entries.map(e => [e.name.toLowerCase(), e]))
    let sent = 0, error = ''
    try {
      for (const f of files) {
        if (disposed) break
        const current = taken.get(f.name.toLowerCase())
        if (badName(f.name) || current?.dir) {
          error = current?.dir ? t('e_exists') : t('badName')
          continue
        }
        if (current && !await confirm(t('confirmReplace', { name: f.name }), t('yesReplace'))) continue
        // Known before the whole file has gone over the cable for nothing.
        if (total && f.size > free) {
          error = f.name + ' · ' + t('e_full')
          continue
        }
        progress.hidden = false
        const update = p => {
          progress.value = p
          say(t('sending', { name: f.name, p: Math.round(p * 100) }))
        }
        try {
          update(0)
          const entry = await put(join(path, current?.name ?? f.name), f, current?.time ?? 0, { progress: update })
          taken.set(f.name.toLowerCase(), entry)
          free -= entry.size
          sent++
        } catch (e) { error = f.name + ' · ' + (e.word === 'changed' ? t('fileChanged') : errorText(e)) }
        progress.hidden = true
      }
      if (sent) {
        search.value = ''
        cardChanged(path)
      }
      say(error || (sent ? t('fileSent', { n: sent }) : ''), !!error)
    } finally {
      busy = false
      await load(path, undefined, true)
    }
  }

  body.addEventListener('dragover', e => {
    if (![...e.dataTransfer.types].includes('Files')) return
    e.preventDefault()
    if (available()) body.classList.add('drop')
  })
  body.addEventListener('dragleave', e => { if (!body.contains(e.relatedTarget)) body.classList.remove('drop') })
  body.addEventListener('drop', e => {
    e.preventDefault()
    body.classList.remove('drop')
    upload([...e.dataTransfer.files].filter(f => f.size || f.type))
  })
  const visible = () => [...rows.querySelectorAll('tr:not([hidden]) .name')]
  function move(key) {
    const items = visible()
    if (grid && ['ArrowDown', 'ArrowUp'].includes(key) && items.includes(document.activeElement)) {
      const columns = getComputedStyle(rows).gridTemplateColumns.split(' ').length
      const next = items.indexOf(document.activeElement) + (key === 'ArrowDown' ? columns : -columns)
      items[Math.max(0, Math.min(items.length - 1, next))]?.focus()
    } else moveInList(items, key)
  }
  body.addEventListener('keydown', e => {
    if (!available() || e.defaultPrevented || e.isComposing || e.ctrlKey || e.metaKey || e.altKey || e.shiftKey) return
    if (e.key === 'Escape') {
      e.preventDefault()
      if (selected) preview(null, true)
      else { search.value = ''; filter(); move('Home') }
    } else if (e.target === search && ['Enter', 'ArrowDown', 'ArrowUp'].includes(e.key)) {
      e.preventDefault()
      move(e.key === 'Enter' ? 'Home' : e.key)
    } else if (grid && e.target.matches('.name') && ['ArrowRight', 'ArrowLeft'].includes(e.key)) {
      e.preventDefault()
      moveInList(visible(), e.key === 'ArrowRight' ? 'ArrowDown' : 'ArrowUp')
    }
  })
  function focused(action) {
    const row = document.activeElement.closest('tr')
    if (row?.parentNode === rows && !row.hidden && row.entry) action(row.entry, row)
  }
  const commands = {
    keyFind() { if (selected) preview(null); search.focus(); search.select() },
    keyUp: () => move('ArrowUp'), keyDown: () => move('ArrowDown'),
    keyFirst: () => move('Home'), keyLast: () => move('End'),
    menuRename: () => focused(rename), menuDelete: () => focused(remove),
    newFolder, upload: () => picker.click(), prefsReload: () => load(),
    keyParent: parent, fileBack: () => jump(-1), fileForward: () => jump(1),
    fileList: () => view(false), fileGrid: () => view(true),
    menuTerminal() {
      let folder = path
      focused(e => { if (e.dir) folder = join(path, e.name) })
      openApp('terminal', folder)
    },
  }
  const off = onCardChange(folder => {
    known = false
    if (available() && (!folder || folder === path || path === '/')) load()
  })
  view(grid, false)
  load(first || '/')
  return {
    open: to => load(to),
    get commands() { return available() ? commands : null },
    dispose() { disposed = true; off(); inspector.dispose() },
  }
}
