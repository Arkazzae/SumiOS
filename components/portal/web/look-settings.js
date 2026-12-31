// The look of the desktop in Settings: dark or light, the accent, the wallpaper and the dock.
import { bytes, list } from './api.js'
import { onCardChange } from './device.js'
import { h } from './dom.js'
import { t } from './i18n.js'
import { ACCENTS, accentOf, autoAccent, drawingCanvas, drawWall, look, onLook, setLook, useDrawing, walls } from './look.js'

const MOST = 12 // How many of the newest drawings are offered.

export function makeLook(root) {
  let read = false, gone = false
  const drawings = h('div', { class: 'look-walls', role: 'group', 'aria-label': t('lookDrawings') })
  const own = h('section', { hidden: true }, h('h3', { text: t('lookDrawings') }), drawings)

  const modes = ['dark', 'light'].map(mode => h('button', { type: 'button', text: t(mode === 'dark' ? 'lookDark' : 'lookLight'),
    onClick: () => setLook({ mode }) }))
  const names = t('lookAccents')
  const accents = ['auto', ...Object.keys(ACCENTS)].map((id, i) => {
    const name = i ? names[i - 1] : t('lookAuto')
    return { id, el: h('button', { type: 'button', class: 'swatch' + (i ? '' : ' auto'), 'aria-label': name, title: name,
      onClick: () => setLook({ accent: id }) }) }
  })
  const picture = (name, id, canvas, run) => {
    const el = h('button', { type: 'button', class: 'look-wall', onClick: run }, canvas, h('span', { text: name }))
    return { id, el, canvas }
  }
  const scenes = walls.map((id, i) => picture(t('lookWalls')[i], id, h('canvas'), () => setLook({ wall: id })))
  let papers = []
  const toggle = (key, text) => {
    const input = h('input', { type: 'checkbox', role: 'switch', onChange: () => setLook({ [key]: input.checked }) })
    return { key, input, row: h('label', { class: 'pref-row' }, h('span', { text }), input) }
  }
  const toggles = [toggle('tiles', t('tiles')), toggle('hideDock', t('lookDock'))]

  root.append(
    h('div', { class: 'pref-group' },
      h('div', { class: 'pref-row' }, h('span', { text: t('lookMode') }), h('div', { class: 'segments', role: 'group', 'aria-label': t('lookMode') }, modes)),
      h('div', { class: 'pref-row' }, h('span', { text: t('lookAccent') }), h('div', { class: 'swatches', role: 'group', 'aria-label': t('lookAccent') }, accents.map(one => one.el)))),
    h('section', {}, h('h3', { text: t('lookWall') }), h('div', { class: 'look-walls', role: 'group', 'aria-label': t('lookWall') }, scenes.map(one => one.el))),
    own, h('div', { class: 'pref-group' }, toggles.map(one => one.row)), h('p', { class: 'quiet small', text: t('lookLocal') }))

  let mode
  function show() {
    modes.forEach((el, i) => el.setAttribute('aria-pressed', String(look.mode === (i ? 'light' : 'dark'))))
    for (const { id, el } of accents) {
      el.style.background = id === 'auto' ? autoAccent() : accentOf(id)
      el.setAttribute('aria-pressed', String(look.accent === id))
    }
    for (const { id, el } of [...scenes, ...papers]) el.setAttribute('aria-pressed', String(look.wall === id))
    for (const { key, input } of toggles) input.checked = look[key]
    if (mode === look.mode) return
    mode = look.mode
    for (const { id, canvas } of scenes) drawWall(canvas, id, 288, 180)
  }

  async function load() {
    if (read) return
    read = true
    try {
      const { entries } = await list('/drawings')
      const found = entries.filter(e => !e.dir && /\.bmp$/i.test(e.name)).sort((a, b) => b.time - a.time).slice(0, MOST)
      const next = []
      for (const e of found) {
        const path = '/drawings/' + e.name
        try {
          const canvas = drawingCanvas(await bytes(path))
          next.push(picture(e.name.slice(0, -4), path, canvas, () => useDrawing(path, canvas)))
        } catch {} // Not a drawing of the app, so it cannot be a wallpaper either.
        if (gone) return
      }
      papers = next
      drawings.replaceChildren(...papers.map(one => one.el))
      own.hidden = !papers.length
      show()
    } catch { read = false }
  }
  const stops = [onLook(show), onCardChange(folder => {
    if (folder && !folder.startsWith('/drawings')) return
    read = false
    if (!root.hidden) load()
  })]
  show()
  return { load, dispose() { gone = true; for (const stop of stops) stop() } }
}
