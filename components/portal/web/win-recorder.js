// Recorder: the recordings on the card by day, to listen to, download and delete.
import { fileUrl, list as folder } from './api.js'
import { cardChanged, localNow, onCardChange } from './device.js'
import { runOnDevice } from './device-app.js'
import { h, icon, PATHS } from './dom.js'
import { clock, errorText, locale, longDate, size, t, when } from './i18n.js'
import { byDay, MOST, recordings } from './recordings.js'
import { hint, moveInList } from './shortcuts.js'
import { duration, makeAsk, makePlayer, playIcon, removeFile } from './sound-player.js'

export function makeRecorder(body, { menu, openApp }) {
  let all = [], busy = false, gone = false, loads = 0
  const say = (text, error) => {
    message.textContent = text
    message.classList.toggle('error', !!error)
  }
  const more = h('button', { type: 'button', class: 'ib', 'aria-label': t('colActions'), title: t('colActions'), 'aria-haspopup': 'menu',
    onClick: e => menu(e, [{ text: t('shopRun'), run: () => runOnDevice('recorder', say, openApp) },
      { text: t('menuShowFiles'), run: () => openApp('files', '/recordings') },
      { text: t('prefsReload'), key: 'prefsReload', scope: 'recorder', run: () => load() }]) }, icon('M3 8h.1M8 8h.1M13 8h.1', { stroke: 2.4 }))
  const count = h('span', { class: 'sound-time' })
  const tools = h('div', { class: 'file-toolbar' }, count, h('span', { class: 'grow' }), more)
  const days = h('div'), empty = h('p', { class: 'empty' }), main = h('div', { class: 'recorder-body' }, days, empty)
  const message = h('p', { class: 'msg', role: 'status' }), space = h('span')
  const player = makePlayer(marks), { box, ask } = makeAsk(on => { tools.inert = main.inert = on })
  body.classList.add('files-pane', 'recorder-pane')
  body.append(tools, main, box, message, player.bar, h('div', { class: 'file-foot' }, space))

  function heading(day) {
    if (day === null) return t('recorderUndated')
    const ago = Math.floor(localNow() / 86400) - day, s = day * 86400
    const text = ago === 0 || ago === 1 ? new Intl.RelativeTimeFormat(locale(), { numeric: 'auto' }).format(-ago, 'day')
      : new Date(s * 1000).getUTCFullYear() === new Date(localNow() * 1000).getUTCFullYear() ? longDate(s) : when(s, localNow())
    return text[0].toUpperCase() + text.slice(1)
  }
  function row(r) {
    const name = t('recorderOne', { n: r.number }), mark = h('span', { class: 'sound-mark' }), item = (key, d, props) =>
      hint(h(props.href ? 'a' : 'button', { class: 'ib', 'aria-label': `${t(key)}: ${name}`, ...props }, icon(d)), key, 'recorder')
    r.name = name
    r.button = h('button', { type: 'button', onClick: () => player.path === r.path ? player.toggle()
      : player.play({ path: r.path, title: name, detail: r.time ? when(r.time, localNow()) : '', seconds: r.seconds }) },
    mark, h('div', {}, h('strong', { text: name }), h('small', { text: byDay([r])[0].day === null ? '' : clock(r.time) })),
    h('span', { class: 'sound-time', text: duration(r.seconds) }))
    r.mark = () => {
      const mine = player.path === r.path
      mark.replaceChildren(playIcon(mine && player.on))
      r.button.setAttribute('aria-current', String(mine))
    }
    r.row = h('li', { title: `${r.file} · ${size(r.size)}`, onContextmenu: e => menu(e, [
      { text: t(player.on && player.path === r.path ? 'soundPause' : 'soundPlay'), run: () => r.button.click() },
      { text: t('menuDownload'), href: fileUrl(r.path, true), download: r.file }, null,
      { text: t('menuDelete'), key: 'menuDelete', scope: 'recorder', danger: true, run: () => remove(r) }]) }, r.button,
    item('menuDownload', PATHS.download, { href: fileUrl(r.path, true), download: r.file }),
    item('menuDelete', PATHS.trash, { type: 'button', onClick: () => remove(r) }))
    r.mark()
    return r.row
  }
  function marks() { for (const r of all) r.mark() }

  async function load() {
    if (busy) return
    const mine = ++loads
    let r, error = ''
    if (!all.length) empty.textContent = t('loading')
    try { r = await folder('/recordings') } catch (e) {
      if (e.word === 'missing') r = { entries: [] }
      else error = errorText(e)
    }
    if (mine !== loads || gone) return
    if (!all.length) empty.textContent = ''
    say(error, !!error)
    if (error) return
    all = recordings(r.entries)
    const over = all[MOST]?.number
    days.replaceChildren(...byDay(all).map(({ day, list }) => {
      const title = heading(day)
      return h('section', { 'aria-label': title }, h('h2', { text: title }), h('ol', { class: 'sounds' }, list.map(r =>
        [r.number === over && h('li', { class: 'recorder-over', text: t('recorderOver', { n: MOST }) }), row(r)]).flat()))
    }))
    empty.textContent = all.length ? '' : t('recorderNone')
    count.textContent = all.length ? [t('recorderCount', { n: all.length }), duration(all.reduce((n, r) => n + r.seconds, 0))].join(' · ') : ''
    space.textContent = r.total ? t('space', { free: size(r.free), total: size(r.total) }) : ''
  }
  async function remove(r) {
    if (busy || !await ask(t('confirmDelete', { name: r.name }), t('yesDelete'))) return
    busy = true
    let error
    const i = all.indexOf(r)
    if (player.path === r.path) player.stop()
    try {
      await removeFile(r.path)
      cardChanged('/recordings')
    } catch (e) { error = errorText(e) }
    busy = false
    if (gone) return
    await load()
    if (error) say(error, true)
    all[Math.min(i, all.length - 1)]?.button.focus()
  }
  const walk = to => moveInList(all.map(r => r.button), to)
  const commands = {
    prefsReload: () => load(), keyUp: () => walk('ArrowUp'), keyDown: () => walk('ArrowDown'),
    menuDelete: () => { const r = all.find(r => r.row.contains(document.activeElement)); if (r) remove(r) },
  }
  const off = onCardChange(path => { if (box.hidden && (!path || path === '/' || path === '/recordings')) load() })
  load()
  return {
    get commands() { return busy || !box.hidden ? null : commands },
    dispose() { gone = true; off(); player.stop() },
  }
}
