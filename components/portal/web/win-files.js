// Files on the card: browse, send, download, make folders, rename and delete.
import { fileUrl, list, put, q, request } from './api.js'
import { cardChanged, localNow } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { errorText, size, t, when } from './i18n.js'

const join = (folder, name) => (folder === '/' ? '' : folder) + '/' + name
const badName = n => !n || n === '.' || n === '..' || /[\x00-\x1f\x7f\\/:*?"<>|]/.test(n) || new TextEncoder().encode(n).length > 255

export function makeFiles(body) {
  let path = '/', entries = [], busy = false
  const crumbs = h('nav', { class: 'crumbs', 'aria-label': t('path') })
  const rows = h('tbody')
  const space = h('span')
  const message = h('p', { class: 'msg', role: 'status', 'aria-live': 'polite' })
  const ask = h('div', { class: 'ask', role: 'alertdialog', hidden: true })
  const picker = h('input', { type: 'file', multiple: true, hidden: true, onChange: () => {
    upload([...picker.files])
    picker.value = ''
  } })
  const say = (s, error) => {
    message.textContent = s
    message.classList.toggle('error', !!error)
  }

  // A question with No first and focused, so that Enter answers No.
  function confirm(question, yes) {
    return new Promise(done => {
      const answer = v => {
        ask.hidden = true
        ask.replaceChildren()
        done(v)
      }
      const no = h('button', { type: 'button', class: 'btn', text: t('no'), onClick: () => answer(false) })
      ask.replaceChildren(h('p', { id: 'ask-text', text: question }), no,
        h('button', { type: 'button', class: 'btn danger', text: yes, onClick: () => answer(true) }))
      ask.setAttribute('aria-labelledby', 'ask-text')
      ask.onkeydown = e => { if (e.key === 'Escape') answer(false) }
      ask.hidden = false
      no.focus()
    })
  }

  async function load(to = path) {
    try {
      const r = await list(to)
      path = r.path
      entries = r.entries
      space.textContent = t('space', { free: size(r.free), total: size(r.total) })
      render()
    } catch (e) {
      say(errorText(e), true)
      if (e.word === 'missing' && to !== '/') load('/')
    }
  }

  function render() {
    const parts = path === '/' ? [] : path.slice(1).split('/')
    crumbs.replaceChildren(
      h('button', { type: 'button', class: 'crumb', text: t('card'), 'aria-current': parts.length ? null : 'page', onClick: () => load('/') }),
      ...parts.flatMap((p, i) => [h('span', { class: 'sep', 'aria-hidden': 'true', text: '/' }),
        h('button', { type: 'button', class: 'crumb', text: p, 'aria-current': i === parts.length - 1 ? 'page' : null,
          onClick: () => load('/' + parts.slice(0, i + 1).join('/')) })]))
    const now = localNow()
    rows.replaceChildren(...entries.map(e => {
      const full = join(path, e.name)
      const name = e.dir
        ? h('button', { type: 'button', class: 'name dir', 'aria-label': t('openFolder', { name: e.name }), onClick: () => load(full) },
          icon(PATHS.folder, { size: 18, box: 256, fill: true }), h('span', { text: e.name }))
        : h('a', { class: 'name', href: fileUrl(full, true), download: e.name },
          icon(PATHS.file, { size: 18, box: 256, fill: true }), h('span', { text: e.name }))
      const actions = h('td', { class: 'acts' },
        e.dir ? null : h('a', { class: 'ib', href: fileUrl(full, true), download: e.name, 'aria-label': t('download', { name: e.name }), title: t('download', { name: e.name }) }, icon(PATHS.download)),
        h('button', { type: 'button', class: 'ib', 'aria-label': t('rename', { name: e.name }), title: t('rename', { name: e.name }), onClick: () => rename(e, row) }, icon(PATHS.rename)),
        h('button', { type: 'button', class: 'ib', 'aria-label': t('remove', { name: e.name }), title: t('remove', { name: e.name }), onClick: () => remove(e) }, icon(PATHS.trash)))
      const row = h('tr', {},
        h('th', { scope: 'row' }, name),
        h('td', { class: 'num', text: e.dir ? '' : size(e.size) }),
        h('td', { class: 'num', text: when(e.time, now) }),
        actions)
      return row
    }))
    if (!entries.length) rows.append(h('tr', {}, h('td', { colspan: 4, class: 'empty', text: t('emptyFolder') })))
  }

  // An input in place of a row's name; resolves with the name typed, or null.
  function inline(row, value, label) {
    return new Promise(done => {
      const input = h('input', { class: 'field', value, 'aria-label': label })
      const finish = v => { form.remove(); done(v) }
      const form = h('form', { class: 'inline', onSubmit: e => { e.preventDefault(); finish(input.value.trim()) } },
        input,
        h('button', { type: 'submit', class: 'btn', text: t('save') }),
        h('button', { type: 'button', class: 'btn', text: t('cancel'), onClick: () => finish(null) }))
      input.addEventListener('keydown', e => { if (e.key === 'Escape') { e.stopPropagation(); finish(null) } })
      row.firstChild.replaceChildren(form)
      input.focus()
      input.select()
    })
  }

  async function act(f, folder = path) {
    if (busy) return
    busy = true
    try {
      await f()
      cardChanged(folder)
    } catch (e) {
      say(errorText(e), true)
    } finally {
      busy = false
      await load()
    }
  }

  async function newFolder() {
    const row = h('tr', {}, h('th', { scope: 'row' }), h('td'), h('td'), h('td'))
    rows.prepend(row)
    const name = await inline(row, '', t('folderName'))
    if (name === null) return render()
    if (badName(name)) return render(), say(t('badName'), true)
    say('')
    act(() => request('POST', `/api/folder?path=${q(join(path, name))}`))
  }

  async function rename(e, row) {
    const name = await inline(row, e.name, t('newName'))
    if (name === null || name === e.name) return render()
    if (badName(name)) return render(), say(t('badName'), true)
    say('')
    act(() => request('POST', `/api/move?from=${q(join(path, e.name))}&to=${q(join(path, name))}`))
  }

  async function remove(e) {
    if (!await confirm(t('confirmDelete', { name: e.name }), t('yesDelete'))) return
    say('')
    act(() => request('DELETE', `/api/file?path=${q(join(path, e.name))}`))
  }

  async function upload(files) {
    if (busy || !files.length) return
    const folder = path
    for (const f of files) {
      if (badName(f.name)) {
        say(t('badName'), true)
        continue
      }
      const taken = entries.some(e => e.name.toLowerCase() === f.name.toLowerCase())
      if (taken && !await confirm(t('confirmReplace', { name: f.name }), t('yesReplace'))) continue
      busy = true
      try {
        say(t('sending', { name: f.name, p: 0 }))
        await put(join(folder, f.name), f, undefined, { progress: p => say(t('sending', { name: f.name, p: Math.round(p * 100) })) })
        say(t('sent', { name: f.name }))
        cardChanged(folder)
      } catch (e) {
        say(`${f.name}: ${errorText(e)}`, true)
      } finally {
        busy = false
      }
      if (folder === path) await load()
    }
  }

  // Files dropped anywhere on the window are sent to the folder shown.
  const win = body
  win.addEventListener('dragover', e => {
    if (![...e.dataTransfer.types].includes('Files')) return
    e.preventDefault()
    win.classList.add('drop')
  })
  win.addEventListener('dragleave', e => { if (!win.contains(e.relatedTarget)) win.classList.remove('drop') })
  win.addEventListener('drop', e => {
    e.preventDefault()
    win.classList.remove('drop')
    upload([...e.dataTransfer.files].filter(f => f.size || f.type))
  })

  body.classList.add('pane', 'files-pane')
  body.append(
    h('div', { class: 'row' }, crumbs,
      h('button', { type: 'button', class: 'btn', text: t('newFolder'), onClick: newFolder }),
      h('button', { type: 'button', class: 'btn primary', text: t('upload'), onClick: () => picker.click() }), picker),
    h('div', { class: 'table-box' },
      h('table', { class: 'files' },
        h('thead', {}, h('tr', {},
          h('th', { scope: 'col', text: t('colName') }),
          h('th', { scope: 'col', class: 'num', text: t('colSize') }),
          h('th', { scope: 'col', class: 'num', text: t('colTime') }),
          h('th', { scope: 'col', class: 'acts' }, h('span', { class: 'sr', text: t('colActions') })))),
        rows)),
    ask, message,
    h('div', { class: 'foot' }, h('span', { text: t('dropHint') }), space))
  load('/')
  return {}
}
