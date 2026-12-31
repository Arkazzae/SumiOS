// Sushi: one text goes from the computer to /sushi/inbox.txt, where the app picks it up. The text may
// hold a password, so it lives in the field alone and goes from there once it is sent.
import { list, put } from './api.js'
import { makeAsk, makeFolder } from './app-parts.js'
import { cardChanged, onCardChange, onStatus, overWifi, refresh } from './device.js'
import { h } from './dom.js'
import { errorText, locale, t } from './i18n.js'
import { hint } from './shortcuts.js'

const FOLDER = '/sushi', FILE = FOLDER + '/inbox.txt'
const MOST = 8192 // apps/sushi/ops.h, DATA_MAX
const SHOWN = 16 * MOST // A longer file is not worth showing for its first lines.
const EVERY = 15000 // As the status of the device.

export function makeSushi(body, { frame }) {
  // `state` is what became of the last text. `problem` stays until the next change, or until a look
  // at the card that failed with it works again: then it is in `lost` too.
  let state = '', problem = '', lost = '', known = false, busy = false, visible = false, fresh = true, disposed = false
  let file = null // The bytes of a dropped file, as the field changes the ends of its lines.

  const field = h('textarea', { class: 'note-text', 'aria-label': t('sushiText'), placeholder: t('sushiText'), spellcheck: 'false',
    autocomplete: 'off', autocapitalize: 'off', autocorrect: 'off', onInput: changed })
  const count = h('span'), meter = h('progress', { max: MOST, 'aria-hidden': 'true' })
  const room = h('span', { class: 'note-progress' }, meter, count)
  const button = hint(h('button', { type: 'button', class: 'btn white', text: t('sushiSend'), onClick: send }), 'sushiSend', 'sushi')
  const wifi = h('div', { class: 'note-banner', role: 'note', hidden: true, text: t('sushiWifi') })
  const status = h('p', { class: 'msg', role: 'status' })
  const { bar: question, ask, close: closeQuestion } = makeAsk()
  body.classList.add('notes-pane', 'sushi-pane')
  const bar = h('div', { class: 'note-bar' }, h('span', { class: 'grow' }), room, button)
  body.append(bar, wifi, h('div', { class: 'note-sheet' }, field), question, status)
  frame({ bar })

  const number = n => new Intl.NumberFormat(locale()).format(n)
  const bytes = () => file && field.value === file.shown ? file.bytes : new TextEncoder().encode(field.value)

  function draw() {
    const n = bytes().length, over = n > MOST
    count.textContent = t('sushiSize', { n: number(n), max: number(MOST) })
    meter.value = n
    room.classList.toggle('over', over)
    button.disabled = busy || !n || over
    field.readOnly = busy
    const wrong = problem || (over ? t('sushiOver', { n: number(n - MOST) }) : '')
    status.textContent = wrong || (busy ? t('sushiSending') : state === 'sushiTaken' ? t(state) : [state && t(state), t('sushiHow')].filter(Boolean).join(' '))
    status.classList.toggle('error', !!wrong)
  }
  function changed() {
    problem = ''
    draw()
  }
  const showWifi = () => { wifi.hidden = !overWifi() }

  async function look(timer) {
    try {
      const { entries } = await list(FOLDER, timer)
      return { folder: true, entry: entries.find(e => e.name.toLowerCase() === 'inbox.txt') }
    } catch (e) {
      if (e.word !== 'missing') throw e
      return { folder: false }
    }
  }
  // Whether a text still waits. When it goes the app has it, unless somebody deleted it here.
  const waits = () => state === 'sushiSent' || state === 'sushiWaits'
  async function check(changedHere) {
    if (busy) return
    try {
      const { folder, entry } = await look(true)
      if (busy || disposed) return
      if (entry) state = waits() ? state : 'sushiWaits'
      else if (waits()) state = folder && !changedHere ? 'sushiTaken' : ''
      if (problem === lost) problem = ''
      lost = ''
      known = true
    } catch (e) {
      if (busy || disposed) return
      if (problem === lost) problem = errorText(e)
      lost = errorText(e)
    }
    draw()
  }
  const due = () => { if (visible && !document.hidden && (!known || lost || waits())) check() }

  async function send() {
    if (button.disabled) return
    const warned = !wifi.hidden
    busy = true
    problem = ''
    draw()
    try {
      // The cable may have gone since the page last asked, and nobody has read the warning yet.
      await refresh()
      if (disposed) return
      if (overWifi() && !warned) return problem = t('sushiWifi')
      const { folder, entry } = await look()
      known = true
      if (entry) {
        state = 'sushiWaits'
        status.textContent = ''
        if (!await ask(t(state) + ' ' + t('sushiAsk'), t('yesReplace')) || disposed) return
        draw()
      }
      if (!folder) await makeFolder(FOLDER)
      // The device keeps the bytes apart until it has them all, so the app never sees half a text.
      await put(FILE, new Blob([bytes()]), entry?.time ?? 0)
      field.value = ''
      file = null
      state = 'sushiSent'
      cardChanged(FOLDER)
    } catch (e) {
      if (e.word === 'changed') state = 'sushiWaits' // Another one came meanwhile.
      else problem = errorText(e)
    } finally {
      busy = false
      if (!disposed) {
        draw()
        if ([document.body, button].includes(document.activeElement)) field.focus({ preventScroll: true })
      }
    }
  }

  // --- A file dropped on the window ---

  async function take(dropped) {
    if (busy || !dropped || (field.value && !window.confirm(t('keyDiscard')))) return
    if (dropped.size > SHOWN) problem = t('sushiOver', { n: number(dropped.size - MOST) }) + ' ' + t('sushiFiles')
    else try {
      const data = new Uint8Array(await dropped.arrayBuffer())
      const text = new TextDecoder('utf-8', { fatal: true }).decode(data)
      if (/[^\P{Cc}\t\n\r]/u.test(text)) throw Error('bytes')
      if (busy || disposed) return
      field.value = text
      file = { bytes: data, shown: field.value }
      problem = ''
    } catch { problem = t('sushiBytes') + ' ' + t('sushiFiles') }
    if (!disposed) draw()
  }
  // Text that is dragged goes into the field by itself.
  const holds = e => [...e.dataTransfer.types].includes('Files')
  body.addEventListener('dragover', e => {
    if (!holds(e)) return
    e.preventDefault()
    if (!busy) body.classList.add('drop')
  })
  body.addEventListener('dragleave', e => { if (!body.contains(e.relatedTarget)) body.classList.remove('drop') })
  body.addEventListener('drop', e => {
    body.classList.remove('drop')
    if (!holds(e)) return
    e.preventDefault()
    take(e.dataTransfer.files[0])
  })

  const timer = setInterval(due, EVERY)
  document.addEventListener('visibilitychange', due)
  const offStatus = onStatus(showWifi), offCard = onCardChange(folder => { if (!folder || folder === FOLDER) check(true) })
  showWifi()
  draw()
  return {
    dirty: () => !!field.value,
    commands: { sushiSend: send },
    active(on, shown) {
      const came = shown && !visible
      visible = shown
      if (came) due()
      if (on && fresh && matchMedia('(pointer: fine)').matches) field.focus({ preventScroll: true })
      if (on) fresh = false
    },
    dispose() {
      disposed = true
      closeQuestion()
      clearInterval(timer)
      document.removeEventListener('visibilitychange', due)
      offStatus()
      offCard()
      field.value = ''
      file = null
    },
  }
}
