// What the right end of the bar opens: the state of the Cardputer with its light and sound, and
// the month with what comes next.
import { bytes, get, list, post } from './api.js'
import { device, localNow, refresh, zoneAt } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { clock, errorText, locale, longDate, t } from './i18n.js'
import { look, setLook } from './look.js'

const SUN = 'M8 5.2a2.8 2.8 0 1 0 0 5.6 2.8 2.8 0 0 0 0-5.6zM8 1.4v1.4M8 13.2v1.4M1.4 8h1.4M13.2 8h1.4M3.3 3.3l1 1M11.7 11.7l1 1M12.7 3.3l-1 1M4.3 11.7l-1 1'
const SOUND = 'M2.5 6.2v3.6H5L8.2 12.6V3.4L5 6.2zM10.6 5.8a3 3 0 0 1 0 4.4M12.4 4a5.6 5.6 0 0 1 0 8'
const MOON = 'M13 9.6A5.6 5.6 0 0 1 6.4 3a5.4 5.4 0 1 0 6.6 6.6z'

export function fillState(box, { openApp, logout, toggleFull, popups }) {
  const s = device.status, go = (id, arg) => () => { popups.close(false); openApp(id, arg) }
  const line = (text, run) => h('button', { type: 'button', class: 'panel-line', onClick: run }, text)
  const message = h('p', { class: 'msg', role: 'status' })
  let base = null
  // The same settings as in the Settings window, saved at once.
  function slider(name, min, label, path) {
    const input = h('input', { type: 'range', min, max: 10, 'aria-label': label, disabled: true, onInput: fill, onChange: save })
    function fill() { input.style.setProperty('--part', (input.value - min) / (10 - min) * 100 + '%') }
    async function save() {
      const value = Number(input.value)
      try {
        show(await post('/api/settings', { version: base.version, [name]: value }))
        message.textContent = ''
      } catch (e) {
        message.textContent = errorText(e)
        // Someone changed another setting on the device: take its state and try once more.
        try {
          show(await get('/api/settings'))
          if (e.status !== 409 || base[name] === value) return
          show(await post('/api/settings', { version: base.version, [name]: value }))
          message.textContent = ''
        } catch {}
      }
    }
    return { name, input, fill, row: h('label', { class: 'panel-slider', title: label }, icon(path, { size: 18, stroke: 1.5 }), input) }
  }
  const sliders = [slider('brightness', 1, t('prefsLight'), SUN), slider('volume', 0, t('prefsVolume'), SOUND)]
  function show(data) {
    base = data
    for (const { name, input, fill, row } of sliders) {
      row.hidden = !(name in data)
      input.disabled = false
      if (document.activeElement !== input || !input.matches(':active')) input.value = data[name]
      fill()
    }
  }
  get('/api/settings').then(show, () => { for (const { row } of sliders) row.hidden = true })

  const chip = (label, path, on, run) => h('button', { type: 'button', class: 'chip', 'aria-pressed': String(on), onClick: e => {
    run()
    e.currentTarget.setAttribute('aria-pressed', String(e.currentTarget.getAttribute('aria-pressed') !== 'true'))
  } }, icon(path, { size: 18, stroke: 1.5 }), label)
  const state = [s?.battery && t(s.battery.charging ? 'charging' : 'battery', { n: s.battery.percent }),
    s?.usb === true && 'USB', s?.wifi ? t('wifi', { name: s.wifi.name }) : t('noWifi')].filter(Boolean)
  box.replaceChildren(
    h('div', { class: 'panel-lines' },
      line(state[0] ?? '', go('settings', { panel: 0 })), line(state.slice(1).join(', '), go('settings', { panel: 2 })),
      s?.app ? line(t('appRunning', { name: s.app.name }), go('screen')) : null),
    ...sliders.map(one => one.row), message,
    h('div', { class: 'chips' },
      chip(t('lookDark'), MOON, look.mode === 'dark', () => setLook({ mode: look.mode === 'dark' ? 'light' : 'dark' })),
      document.fullscreenEnabled ? chip(t('full'), PATHS.fullOn, !!document.fullscreenElement, toggleFull) : null),
    h('button', { type: 'button', class: 'panel-leave', onClick: () => { popups.close(false); logout() } },
      icon(PATHS.logout, { stroke: 1.4 }), t('logout')))
  refresh()
}

// The reckoning of days comes with the calendar's own script, the first time.
export async function fillMonth(box, { openApp, popups }) {
  const { dayOf, FILES_MAX, fromDay, INKS, occurrences, parseCalendar, toBinary, toDay, weekday } = await import('./calendar-ics.js')
  const now = localNow(), today = dayOf(now / 60), [year, month] = fromDay(today), first = toDay(year, month, 1)
  const format = (options, day) => new Intl.DateTimeFormat(locale(), { timeZone: 'UTC', ...options }).format(day * 864e5)
  const from = first - weekday(first)
  const next = h('div', { class: 'panel-lines' })
  box.replaceChildren(h('h2', { text: longDate(now) }),
    h('div', { class: 'mini-month' }, Array.from({ length: 7 }, (_, i) => h('small', { text: format({ weekday: 'narrow' }, 4 + i), title: format({ weekday: 'long' }, 4 + i) })),
      Array.from({ length: 42 }, (_, i) => {
        const day = from + i
        return h('span', { class: day === today ? 'today' : fromDay(day)[1] !== month ? 'other' : '', 'aria-current': day === today ? 'date' : null, text: fromDay(day)[2] })
      })),
    next, h('button', { type: 'button', class: 'btn', text: t('open', { name: t('calendar') }), onClick: () => { popups.close(false); openApp('calendar') } }))
  // The next three events, from the files the Calendar window reads.
  try {
    const { entries } = await list('/calendar')
    const files = entries.filter(e => !e.dir && /.\.ics$/i.test(e.name)).slice(0, FILES_MAX)
    const found = await Promise.all(files.map(async (e, i) => parseCalendar(toBinary(await bytes('/calendar/' + e.name)), i, zoneAt).events))
    const soon = occurrences(found.flat(), today, today + 60, now / 60).slice(0, 3)
    next.replaceChildren(...soon.map(({ e, start }) => h('div', { class: 'panel-event' }, h('i', { style: { background: INKS[e.colour] } }), h('strong', { text: e.title }), h('small', {
      text: [dayOf(start) === today ? null : format({ day: 'numeric', month: 'short' }, dayOf(start)), e.allDay ? t('calAllDay') : clock(start * 60)].filter(Boolean).join(', ') }))))
  } catch {}
}
