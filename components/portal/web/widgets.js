// The desktop and the widget picker share the same previews and card reads.
import { bytes, fileUrl, list, text } from './api.js'
import { decode, PALETTE, W, H } from './bmp.js'
import { device, localNow, onCardChange, onStatus } from './device.js'
import { h } from './dom.js'
import { clock, longDate, t, when, zoneName } from './i18n.js'
import { notePreview } from './win-notes.js'

export function makeWidgets({ openApp, menu, showGallery, renderPill }) {
  const done = h('button', { type: 'button', class: 'btn white', text: t('widgetDone'), onClick: () => showGallery(false) })
  const heading = h('div', { class: 'widget-heading', hidden: true },
    h('div', {}, h('h1', { text: t('widgets') }), h('p', { text: t('widgetHint') })), done)
  const grid = h('section', { class: 'wgs', 'aria-label': t('widgets') }, heading)
  const items = []
  let editing = false

  function widget(id, title, tile, empty) {
    // Store only visibility, never card content. Storage may be disabled in the browser.
    const key = 'sumios.widget.' + id
    const toggle = h('input', { type: 'checkbox', role: 'switch', checked: true })
    try { toggle.checked = localStorage.getItem(key) !== 'off' } catch {}
    const label = h('label', { class: 'widget-label', hidden: true }, t(title), toggle)
    const placeholder = empty && h('div', { class: 'widget-empty', text: t(empty), hidden: true })
    const item = h('div', { class: 'widget wg-' + id }, tile, placeholder, label)
    grid.append(item)
    const visible = () => editing || toggle.checked
    function update() {
      item.hidden = !editing && (!toggle.checked || tile.hidden)
      label.hidden = !editing
      tile.inert = editing
      if (placeholder) placeholder.hidden = !editing || !tile.hidden
    }
    toggle.onchange = () => {
      try { localStorage.setItem(key, toggle.checked ? 'on' : 'off') } catch {}
      update()
    }
    const actions = [
      { text: t('widgets'), run: () => showGallery(true) },
      { text: t('widgetHide'), run: () => toggle.click() },
    ]
    item.oncontextmenu = e => { if (!editing) menu(e, actions) }
    function bind(folder, name) {
      const path = folder + '/' + name
      tile.onclick = () => openApp(id, path)
      tile.oncontextmenu = e => menu(e, [
        { text: t('menuOpen'), run: tile.onclick },
        { text: t('menuShowFiles'), run: () => openApp('files', folder) },
        { text: t('menuDownload'), href: fileUrl(path, true), download: name },
        null, ...actions,
      ])
    }
    update()
    items.push(update)
    return { visible, update, bind }
  }

  const dateLine = h('div', { class: 'date' })
  const time = h('div', { class: 'clock' })
  const zone = h('div', { class: 'quiet small' })
  widget('clock', 'widgetClock', h('div', { class: 'clock-block' }, dateLine, time, zone))
  const noteTile = h('button', { type: 'button', class: 'tw tile-note', hidden: true })
  const paintTile = h('button', { type: 'button', class: 'tw tile-paint', hidden: true })
  const note = widget('notes', 'notes', noteTile, 'noNotes')
  const paint = widget('paint', 'widgetPaint', paintTile, 'widgetNoPaint')

  function renderClock() {
    const now = localNow()
    dateLine.textContent = longDate(now)
    time.textContent = clock(now)
    zone.textContent = device.status ? t('deviceTime', { zone: zoneName(device.status.zone) }) : ''
    renderPill(device.status)
  }

  async function newest(folder, ending, timer) {
    try {
      const r = await list(folder, timer)
      return r.entries.filter(e => !e.dir && e.name.toLowerCase().endsWith(ending)).sort((a, b) => b.time - a.time)[0] ?? null
    } catch {
      return null
    }
  }

  async function renderNote(timer) {
    if (!note.visible()) return
    const e = await newest('/notes', '.txt', timer)
    if (e) {
      const title = e.name.slice(0, -4)
      let body = ''
      try { body = await text(`/notes/${e.name}`, timer) } catch {}
      noteTile.replaceChildren(
        h('span', { class: 'tile-head' }, h('span', { text: t('notes') }), h('span', { text: when(e.time, localNow()) })),
        h('span', { class: 'tile-title', text: title }), notePreview(body, 3))
      noteTile.setAttribute('aria-label', `${t('open', { name: t('notes') })}: ${title}`)
      note.bind('/notes', e.name)
    }
    noteTile.hidden = !e
    note.update()
  }

  async function renderPaint(timer) {
    if (!paint.visible()) return
    const e = await newest('/drawings', '.bmp', timer)
    let pixels = null
    if (e) try { pixels = decode(await bytes(`/drawings/${e.name}`, timer)) } catch {}
    if (pixels) {
      const canvas = h('canvas', { width: W, height: H, class: 'thumb' })
      const ctx = canvas.getContext('2d'), img = ctx.createImageData(W, H)
      pixels.forEach((p, i) => {
        const c = PALETTE[p]
        img.data.set([c >> 16, c >> 8 & 255, c & 255, 255], i * 4)
      })
      ctx.putImageData(img, 0, 0)
      const name = e.name.slice(0, -4)
      paintTile.replaceChildren(h('span', { class: 'tile-crop' }, canvas),
        h('span', { class: 'tile-foot' }, h('span', { class: 'tile-name', text: name }), h('span', { class: 'quiet', text: when(e.time, localNow()) })))
      paintTile.setAttribute('aria-label', `${t('open', { name: t('paint') })}: ${name}`)
      paint.bind('/drawings', e.name)
    }
    paintTile.hidden = !pixels
    paint.update()
  }

  function refresh(folder, timer) {
    if (!folder || folder.startsWith('/notes')) renderNote(timer)
    if (!folder || folder.startsWith('/drawings')) renderPaint(timer)
  }
  const offStatus = onStatus(renderClock), offCard = onCardChange(refresh)
  const clockTimer = setInterval(renderClock, 1000), cardTimer = setInterval(() => refresh('', true), 30000)
  renderClock()
  refresh()
  return {
    grid, refresh,
    edit(on) {
      editing = on
      heading.hidden = !on
      for (const update of items) update()
      if (on) {
        refresh()
        done.focus({ preventScroll: true })
      }
    },
    dispose() {
      clearInterval(clockTimer)
      clearInterval(cardTimer)
      offStatus()
      offCard()
    },
  }
}
