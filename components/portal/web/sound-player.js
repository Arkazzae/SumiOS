// What the windows with sound share: the bar that plays a file of the card, and a question under the list.
import { fileUrl, request } from './api.js'
import { h, icon } from './dom.js'
import { t } from './i18n.js'

export const duration = s => Number.isFinite(s) ? `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, '0')}` : ''
const PLAY = 'M4.5 2.5v11l9-5.5z', PAUSE = 'M4.5 2.5h2.5v11H4.5zM9 2.5h2.5v11H9z'
export const playIcon = on => icon(on ? PAUSE : PLAY, { fill: true })

// `changed` hears that the sound started, stopped or went to another file. With `step` there are
// buttons for the file before and after, and the next one follows by itself.
export function makePlayer(changed, step) {
  const audio = new Audio()
  let now = null, failed = false
  const title = h('strong'), detail = h('small'), time = h('span', { class: 'sound-time' })
  const button = h('button', { type: 'button', class: 'btn white', onClick: () => toggle() })
  const jump = (key, d, by) => h('button', { type: 'button', class: 'ib', 'aria-label': t(key), title: t(key), onClick: () => step(by) }, icon(d))
  // The Cardputer sends a file from its start, so the place can only be chosen where a browser has it all.
  const place = h('input', { type: 'range', min: 0, step: 1, 'aria-label': t('soundPlace'), onInput: () => { audio.currentTime = place.value } })
  const bar = h('div', { class: 'sound-bar', role: 'group', 'aria-label': t('soundPlayer'), hidden: true },
    step && jump('soundPrev', 'M12.5 3v10l-7-5zM3.5 3v10', -1), button, step && jump('soundNext', 'M3.5 3v10l7-5zM12.5 3v10', 1),
    h('div', {}, title, detail), time, place)
  function draw() {
    const on = !audio.paused && !failed, all = Number.isFinite(audio.duration) && audio.duration || now?.seconds || 0
    button.replaceChildren(playIcon(on))
    button.setAttribute('aria-label', t(on ? 'soundPause' : 'soundPlay'))
    detail.textContent = failed ? t('soundFailed') : now?.detail ?? ''
    detail.className = failed ? 'error' : ''
    time.textContent = duration(audio.currentTime) + (all ? ' / ' + duration(all) : '')
    place.max = all
    place.value = audio.currentTime
    place.disabled = !(audio.seekable.length && audio.seekable.end(0) > 1)
    place.style.setProperty('--done', (all ? Math.min(100, audio.currentTime / all * 100) : 0) + '%')
  }
  function update() { draw(); changed() }
  const start = () => audio.play().catch(e => {
    if (e.name === 'AbortError') return
    failed = e.name !== 'NotAllowedError'
    update()
  })
  function toggle() {
    if (!now) return
    if (failed) return play(now)
    if (audio.paused) start()
    else audio.pause()
  }
  function tell(sound) {
    now = sound
    title.textContent = title.title = now.title
    draw()
  }
  function play(sound) {
    failed = false
    tell(sound)
    bar.hidden = false
    audio.src = fileUrl(now.path)
    start()
    update()
  }
  // The connection goes too, as the Cardputer has few and keeps the file open meanwhile.
  function stop() {
    now = null
    bar.hidden = true
    audio.pause()
    audio.removeAttribute('src')
    audio.load()
    changed()
  }
  audio.addEventListener('timeupdate', draw)
  audio.addEventListener('durationchange', draw)
  for (const type of ['play', 'pause']) audio.addEventListener(type, () => now && update())
  audio.addEventListener('ended', () => step?.(1))
  audio.addEventListener('error', () => { if (now) { failed = true; update() } })
  return { bar, play, tell, toggle, stop, get path() { return now?.path }, get on() { return !!now && !audio.paused && !failed } }
}

// The Cardputer closes a file a moment after the browser lets go of it.
export async function removeFile(path) {
  for (let left = 8; ; left--) {
    try { return await request('DELETE', fileUrl(path)) } catch (e) {
      if (e.word !== 'busy' || !left) throw e
      await new Promise(done => setTimeout(done, 300))
    }
  }
}

// Asks under the list. True for yes, or the text of the field when there is one.
export function makeAsk(lock = () => {}) {
  const box = h('form', { class: 'ask', role: 'alertdialog', 'aria-labelledby': 'sound-ask', hidden: true })
  function ask(question, yes, { field, danger = true } = {}) {
    const back = document.activeElement
    return new Promise(done => {
      const answer = v => {
        box.hidden = true
        box.replaceChildren()
        lock(false)
        if (back?.isConnected) back.focus()
        done(v)
      }
      const input = field && h('input', { class: 'field', 'aria-label': question, placeholder: field })
      const no = h('button', { type: 'button', class: 'btn', text: t(input ? 'cancel' : 'no'), onClick: () => answer(false) })
      box.replaceChildren(h('p', { id: 'sound-ask', text: question }), input ?? '', no,
        h('button', { type: 'submit', class: danger ? 'btn danger' : 'btn primary', text: yes }))
      box.onsubmit = e => { e.preventDefault(); if (!input || input.value.trim()) answer(input ? input.value.trim() : true) }
      box.onkeydown = e => { if (e.key === 'Escape') { e.preventDefault(); e.stopPropagation(); answer(false) } }
      box.hidden = false
      lock(true)
      ;(input ?? no).focus()
    })
  }
  return { box, ask }
}
