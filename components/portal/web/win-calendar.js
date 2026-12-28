// Calendar: the events of /calendar, by the rules of apps/calendar. New ones and changes go to
// calendar.ics. Other .ics files there are shown and never written, as on the device.
import { bytes, put, q, request } from './api.js'
import { appItems, files, makeAsk, makeFolder, moreButton } from './app-parts.js'
import { addEvent, byteLength, changeEvent, changes, DAY, dayOf, FILES_MAX, fromDay, locks, occurrences, parseCalendar,
  refind, removeEvent, TITLE_BYTES, toBinary, toBytes, toDay, touches, weekday } from './calendar-ics.js'
import { cardChanged, device, localNow, onCardChange } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { errorText, locale, t } from './i18n.js'
import { hint } from './shortcuts.js'

const FOLDER = '/calendar', OWN = 'calendar.ics'
const INK = ['#5B9BF3', '#F0665B', '#3FB465', '#F5BF2B', '#BC78E0'] // The app's five, lighter for a dark window.
const AHEAD = 366 // Days the app looks ahead for what comes next.
const units = ['', 'day', 'week', 'month', 'year']

const text = (options, day) => new Intl.DateTimeFormat(locale(), { timeZone: 'UTC', ...options }).format(day * 864e5)
const clock = minute => { const m = minute - dayOf(minute) * DAY; return Math.floor(m / 60) + ':' + String(m % 60).padStart(2, '0') }
const iso = day => new Date(day * 864e5).toISOString().slice(0, 10)
const two = n => String(n).padStart(2, '0')

// The device says how far its zone is from UTC today. When the computer is in the same place it
// also knows the summer time of other days.
function zone(minute) {
  const here = -new Date().getTimezoneOffset(), set = device.status?.zone ?? here
  return set === here ? -new Date(minute * 6e4).getTimezoneOffset() : set
}

export function makeCalendar(body, { menu, openApp }) {
  let events = [], known = [], broken = 0, tooMany = false
  let today = dayOf(localNow() / 60), chosen = today, [year, month] = fromDay(today)
  let editing = null, start = '', busy = false, saving = false, disposed = false, first = 0, last = 0, lines = 2

  // --- The month ---

  const heading = h('h2', { 'aria-live': 'polite' })
  const arrow = (id, d, step) => hint(h('button', { type: 'button', class: 'ib', 'aria-label': t(id), onClick: () => turn(step) },
    icon(d)), id, 'calendar')
  const status = h('p', { class: 'msg', role: 'status' })
  const say = (message, error = false) => {
    status.textContent = message
    status.classList.toggle('error', error)
  }
  const add = hint(h('button', { type: 'button', class: 'btn white', 'aria-label': t('calNew'), onClick: () => fresh() },
    icon('M3 8h10M8 3v10'), h('span', { text: t('calNew') })), 'calNew', 'calendar')
  const more = moreButton(t('calMore'), e => menu(e, [...appItems('calendar', FOLDER, say, openApp), null,
    { text: t('prefsReload'), key: 'prefsReload', scope: 'calendar', run: load }]))
  const grid = h('div', { class: 'cal-grid', role: 'grid' })
  const panel = h('div', { class: 'cal-side' })
  const { bar: question, ask, close: closeQuestion } = makeAsk()
  const names = h('div', { class: 'cal-row cal-names', role: 'row' }, Array.from({ length: 7 }, (_, i) =>
    h('span', { role: 'columnheader', text: text({ weekday: 'short' }, 4 + i), 'aria-label': text({ weekday: 'long' }, 4 + i) })))
  const monthBox = h('div', { class: 'cal-month' }, grid)
  body.classList.add('cal-pane')
  body.append(h('div', { class: 'cal-bar' }, arrow('calPrev', 'M10 3L5 8l5 5', -1), arrow('calNext', 'M6 3l5 5-5 5', 1), heading,
    hint(h('button', { type: 'button', class: 'btn', text: t('calToday'), onClick: goToday }), 'calToday', 'calendar'),
    h('span', { class: 'grow' }), more, add), h('div', { class: 'cal-main' }, monthBox, panel), question, status)

  const inMonth = day => { const [y, m] = fromDay(day); return y === year && m === month }
  // The next or previous month, on the same date or the last one there is.
  function turn(step) {
    const [y, m, d] = fromDay(toDay(year, month + step, 1))
    const [, , date] = fromDay(chosen)
    choose(Math.min(toDay(y, m, d) + date - 1, toDay(y, m + 1, 1) - 1))
  }
  function goToday() { choose(today) }

  const mark = e => h('i', { style: { background: INK[e.colour] }, 'aria-hidden': 'true' })
  function cell(day, found) {
    const mine = found.filter(o => touches(o, day)), shown = mine.length > lines ? mine.slice(0, lines - 1) : mine
    return h('button', { type: 'button', role: 'gridcell', class: 'cal-day' + (inMonth(day) ? '' : ' other') + (day === today ? ' today' : ''),
      'data-day': day, tabindex: day === chosen ? 0 : -1, 'aria-selected': String(day === chosen), 'aria-current': day === today ? 'date' : null,
      'aria-label': [text({ weekday: 'long', day: 'numeric', month: 'long' }, day), ...mine.map(o => o.e.title)].join(', '),
      onClick: () => choose(day), onDblclick: () => fresh(day) },
    h('b', { text: fromDay(day)[2] }),
    h('span', { class: 'cal-names-of', 'aria-hidden': 'true' }, shown.map(({ e }) => h('span', { class: e.cancelled ? 'off' : '' }, mark(e), e.title)),
      mine.length > shown.length ? h('small', { text: '+' + (mine.length - shown.length) }) : null),
    h('span', { class: 'cal-marks' }, mine.slice(0, 3).map(({ e }) => mark(e))))
  }
  function drawMonth() {
    heading.textContent = text({ month: 'long' }, toDay(year, month, 1)) + ' ' + year
    grid.setAttribute('aria-label', heading.textContent)
    const from = toDay(year, month, 1)
    first = from - weekday(from)
    last = first + Math.ceil((toDay(year, month + 1, 1) - first) / 7) * 7 - 1
    const found = occurrences(events, first, last), focus = grid.contains(document.activeElement)
    const weeks = Array.from({ length: (last - first + 1) / 7 }, (_, w) =>
      h('div', { class: 'cal-row', role: 'row' }, Array.from({ length: 7 }, (_, i) => cell(first + 7 * w + i, found))))
    grid.replaceChildren(names, ...weeks)
    if (focus) focusDay()
  }
  const focusDay = () => grid.querySelector('[tabindex="0"]').focus({ preventScroll: true })
  grid.addEventListener('keydown', e => {
    if (e.ctrlKey || e.metaKey || e.altKey || e.shiftKey || !e.target.dataset.day) return
    const at = weekday(chosen)
    const step = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -7, ArrowDown: 7, Home: -at, End: 6 - at }[e.key]
    if (step === undefined) return
    e.preventDefault()
    choose(chosen + step)
  })
  // As many titles as a day has room for.
  const resize = new ResizeObserver(() => {
    const row = grid.lastElementChild
    if (!row?.offsetHeight) return
    const room = Math.max(1, Math.floor((row.offsetHeight - 32) / 19))
    if (room !== lines) { lines = room; drawMonth() }
  })
  resize.observe(monthBox)

  function choose(day) {
    if (saving || !leave()) return
    chosen = day
    ;[year, month] = fromDay(day)
    drawMonth()
    drawDay()
  }

  // --- The chosen day and what comes next ---

  const short = day => day === today ? t('calToday') : text({ weekday: 'short', day: 'numeric', month: 'short',
    ...(fromDay(day)[0] === fromDay(today)[0] ? {} : { year: 'numeric' }) }, day)
  const span = ({ e, start }, day) => {
    const end = start + e.length
    if (e.allDay) return e.length > DAY ? `${short(dayOf(start))} – ${short(dayOf(end) - 1)}` : t('calAllDay')
    if (!e.length) return clock(start)
    const far = dayOf(end) !== dayOf(start) && end - start >= DAY
    return far ? `${short(dayOf(start))} ${clock(start)} – ${short(dayOf(end))} ${clock(end)}` : clock(start) + '–' + clock(end)
  }
  function repeats(e) {
    if (e.odd) return t('calOdd')
    if (!e.freq) return ''
    const every = e.interval === 1 ? t('calRepeats')[e.freq] : t('calEvery', { span: new Intl.NumberFormat(locale(),
      { style: 'unit', unit: units[e.freq], unitDisplay: 'long' }).format(e.interval) })
    return every + (e.until === Infinity ? '' : ' ' + t('calUntil', { day: text({ day: 'numeric', month: 'long', year: 'numeric' }, dayOf(e.until)) }))
  }
  function row(o, withDay) {
    const { e } = o, title = e.title || t('untitled')
    const many = e.length > DAY || (!e.allDay && e.length >= DAY) // Then the span says the day.
    const small = [withDay && !many ? short(dayOf(o.start)) : '', span(o), repeats(e), e.file ? known[e.file].name : ''].filter(Boolean).join(' · ')
    return h('li', {}, h('button', { type: 'button', class: 'cal-event' + (e.cancelled ? ' off' : ''), onClick: () => edit(e) },
      mark(e), h('span', {}, h('strong', { text: title }), h('small', { text: small }))))
  }
  function drawDay() {
    editing = null
    closeQuestion()
    body.classList.remove('editing')
    const now = Math.floor(localNow() / 60)
    const mine = occurrences(events, chosen, chosen).filter(o => touches(o, chosen))
    const next = occurrences(events, today, today + AHEAD, now)
      .filter(o => !mine.some(m => m.e === o.e && m.start === o.start)).slice(0, 12)
    panel.replaceChildren(h('h3', { text: text({ weekday: 'long', day: 'numeric', month: 'long' }, chosen) }),
      mine.length ? h('ul', {}, mine.map(o => row(o))) : h('p', { class: 'quiet', text: t('calEmpty') }),
      h('h4', { text: t('calUpcoming') }),
      next.length ? h('ul', {}, next.map(o => row(o, true))) : h('p', { class: 'quiet', text: t('calNoNext') }),
      ...[broken ? t('calBroken', { n: broken }) : '', tooMany ? t('calFiles', { n: FILES_MAX }) : '']
        .filter(Boolean).map(line => h('p', { class: 'cal-note', text: line })))
    panel.scrollTop = 0
  }

  // --- One event ---

  let form
  const dirty = () => !!editing && JSON.stringify(form.read()) !== start
  // Asks before typed text goes.
  const leave = () => !dirty() || window.confirm(t('keyDiscard'))
  function cancel() {
    if (saving || !leave()) return
    drawDay()
    focusDay()
  }
  function fresh(day = chosen) {
    if (saving || !leave()) return
    const now = Math.floor(localNow() / 60), hour = day === today ? Math.min(23, Math.floor(now % DAY / 60) + 1) : 12
    open({ file: 0, title: '', start: day * DAY + hour * 60, length: 60, allDay: false, freq: 0, interval: 1, colour: 0,
      exdates: [], until: Infinity }, true)
  }
  function edit(e) { if (!saving && leave()) open(e, false) }

  function open(e, isNew) {
    editing = { e, isNew }
    form = makeForm(e, isNew)
    start = JSON.stringify(form.read())
    body.classList.add('editing')
    panel.replaceChildren(form.el)
    panel.scrollTop = 0
    form.focus()
  }

  function makeForm(e, isNew) {
    const lock = isNew ? {} : locks(e), readOnly = !!e.file
    const allDay = h('input', { type: 'checkbox', checked: e.allDay, onChange: () => { times(); changed() } })
    const title = h('input', { class: 'field', value: e.title, 'aria-label': t('calTitle'), placeholder: t('calTitle'), maxlength: 400 })
    const input = (type, value, label) => h('input', { type, class: 'field', value, required: true, 'aria-label': label,
      ...(type === 'date' ? { min: '1900-01-01', max: '3999-12-31' } : {}) })
    const end = e.start + e.length - (e.allDay ? DAY : 0)
    const time = minute => { const m = minute - dayOf(minute) * DAY; return two(Math.floor(m / 60)) + ':' + two(m % 60) }
    const fromDate = input('date', iso(dayOf(e.start)), t('calStart')), toDate = input('date', iso(dayOf(end)), t('calEnd'))
    const fromTime = input('time', e.allDay ? '12:00' : time(e.start), t('calStart')), toTime = input('time', e.allDay ? '13:00' : time(end), t('calEnd'))
    const repeat = h('select', { class: 'field' })
    const choices = [0, 1, 2, 3, 4].map(freq => [freq, 1])
    choices.splice(3, 0, [2, 2])
    // The rule the event has comes first when no choice says it.
    const own = !isNew && (e.odd || e.until !== Infinity || !choices.some(([f, n]) => f === e.freq && n === e.interval))
    if (own) repeat.append(h('option', { value: 'own', text: repeats(e) }))
    for (const [freq, interval] of choices) repeat.append(h('option', { value: freq + ' ' + interval,
      text: freq ? repeats({ freq, interval, until: Infinity }) : t('calRepeats')[0] }))
    repeat.value = own ? 'own' : e.freq + ' ' + e.interval
    const colours = h('fieldset', { class: 'cal-colours' }, h('legend', { text: t('calColour') }), INK.map((ink, i) =>
      h('label', { title: t('calColours')[i], style: { color: ink } }, h('input', { type: 'radio', name: 'cal-colour', value: String(i),
        checked: i === e.colour, 'aria-label': t('calColours')[i] }))))
    const problem = h('p', { class: 'cal-note', role: 'status', hidden: true })
    const save = hint(h('button', { type: 'submit', class: 'btn white', text: t('save') }), 'save', 'calendar')
    const minute = (date, clock) => {
      const [y, m, d] = date.value.split('-').map(Number), [hours, minutes] = clock.value.split(':').map(Number)
      return toDay(y, m, d) * DAY + (allDay.checked ? 0 : hours * 60 + minutes)
    }
    const read = () => {
      const from = minute(fromDate, fromTime), rule = repeat.value === 'own' ? [e.freq, e.interval] : repeat.value.split(' ').map(Number)
      return { title: title.value === e.title ? e.title : title.value.trim(), start: from,
        length: minute(toDate, toTime) - from + (allDay.checked ? DAY : 0), allDay: allDay.checked, freq: rule[0], interval: rule[1],
        colour: +colours.querySelector(':checked').value }
    }
    // What stops saving, known before it is tried.
    function wrong() {
      const draft = read()
      if (Number.isNaN(draft.start) || Number.isNaN(draft.length)) return t('calNoDate')
      if (draft.length < 0 || (draft.allDay && !draft.length)) return t('calBackwards')
      if (draft.title !== e.title && byteLength(draft.title) > TITLE_BYTES) return t('calLong')
      return ''
    }
    function changed() {
      const message = wrong()
      problem.textContent = message
      problem.hidden = !message
      save.disabled = !!message || !title.value.trim()
    }
    function times() {
      for (const clock of [fromTime, toTime]) clock.hidden = allDay.checked
    }
    // The end follows the start, so that the length stays.
    let before = minute(fromDate, fromTime)
    for (const el of [fromDate, fromTime]) el.addEventListener('change', () => {
      const from = minute(fromDate, fromTime), to = minute(toDate, toTime) + from - before
      if (Number.isNaN(from)) return
      if (!Number.isNaN(to)) { toDate.value = iso(dayOf(to)); if (!allDay.checked) toTime.value = time(to) }
      before = from
      changed()
    })
    const field = (label, ...inputs) => h('div', { class: 'cal-field' }, h('span', { text: label, 'aria-hidden': 'true' }), ...inputs)
    const notes = readOnly ? [t('calReadOnly', { file: known[e.file].name })]
      : [e.freq && !e.odd ? t('calSeries') : '', lock.time ? t(e.odd ? 'calOddKept' : 'calMoved') : lock.day ? t('calFixed') : '']
    fromDate.disabled = toDate.disabled = allDay.disabled = lock.time || lock.day || false
    fromTime.disabled = toTime.disabled = !!lock.time
    repeat.disabled = !!e.odd
    repeat.setAttribute('aria-label', t('calRepeat'))
    const fields = h('fieldset', { class: 'cal-fields', disabled: readOnly }, title,
      h('label', { class: 'cal-check' }, allDay, t('calAllDay')),
      field(t('calStart'), fromDate, fromTime), field(t('calEnd'), toDate, toTime), field(t('calRepeat'), repeat), colours)
    const el = h('form', { class: 'cal-form', noValidate: true, onSubmit: ev => { ev.preventDefault(); if (!save.disabled) store() }, onInput: changed },
      h('div', { class: 'cal-form-head' }, h('h3', { text: t(isNew ? 'calNew' : 'calEvent') }),
        h('button', { type: 'button', class: 'ib', 'aria-label': t('close'), title: t('close'), onClick: cancel }, icon(PATHS.close, { box: 14, size: 13 }))),
      fields, ...notes.filter(Boolean).map(line => h('p', { class: 'cal-note', text: line })), problem,
      h('div', { class: 'cal-actions' }, readOnly ? null : [isNew ? null : h('button', { type: 'button', class: 'btn danger', text: t('menuDelete'),
        onClick: remove }), h('span', { class: 'grow' }), h('button', { type: 'button', class: 'btn', text: t('cancel'), onClick: cancel }), save]))
    el.addEventListener('keydown', ev => {
      if (ev.key !== 'Escape' || ev.defaultPrevented) return
      ev.preventDefault()
      cancel()
    })
    times()
    changed()
    return { el, read, valid: () => !save.disabled, focus: () => (readOnly ? el.querySelector('.ib') : title).focus({ preventScroll: true }) }
  }

  // --- The card ---

  // calendar.ics as it is on the card now. A calendar.new beside it is a change of the device that
  // was cut short: without calendar.ics it is the whole file, and only its name is missing.
  async function listing() {
    const { entries, missing } = await files(FOLDER)
    const named = name => entries.find(e => e.name.toLowerCase() === name)
    let own = named(OWN)
    const made = named('calendar.new')
    if (!own && made) {
      own = await (await request('POST', '/api/move?from=' + q(FOLDER + '/' + made.name) + '&to=' + q(FOLDER + '/' + OWN))).json()
    }
    const others = entries.filter(e => e !== own && /.\.ics$/i.test(e.name)).sort((a, b) => a.name < b.name ? -1 : 1)
    return { own, others, missing }
  }
  const read = async entry => ({ ...entry, data: toBinary(await bytes(FOLDER + '/' + entry.name)) })

  function parse() {
    events = []
    broken = 0
    for (const [i, file] of known.entries()) {
      if (!file.data) continue
      const got = parseCalendar(file.data, i, zone)
      events.push(...got.events)
      broken += got.broken
    }
  }
  function draw() {
    today = dayOf(localNow() / 60)
    drawMonth()
    if (!editing) drawDay()
  }

  async function load() {
    if (busy) return
    busy = true
    say(t('loading'))
    try {
      const { own, others } = await listing()
      const found = [own ? await read(own) : { name: OWN, time: 0, data: '' }]
      for (const entry of others.slice(0, FILES_MAX - 1)) found.push(await read(entry))
      if (disposed) return
      known = found
      tooMany = others.length >= FILES_MAX
      parse()
      say('')
    } catch (e) {
      say(errorText(e), true)
    } finally {
      busy = false
      if (!disposed) draw()
    }
  }

  // The file is read again before every change, and the event is looked for in what is there now.
  // An upload over something newer is refused by the device and tried once more.
  async function write(change, day) {
    if (busy) return
    busy = saving = true
    panel.inert = true
    say(t('saving'))
    try {
      for (let tries = 0; ; tries++) {
        const { own, missing } = await listing()
        if (missing) await makeFolder(FOLDER)
        const file = own ? await read(own) : { name: OWN, time: 0, data: '' }
        const before = parseCalendar(file.data, 0, zone)
        const [data, count] = change(file.data, before)
        // Never put a file on the card that does not read back as expected.
        if (parseCalendar(data, 0, zone).events.length !== before.events.length + count) throw Error('check')
        try {
          const entry = await put(FOLDER + '/' + file.name, new Blob([toBytes(data)]), file.time)
          known[0] = { ...entry, data }
          break
        } catch (e) {
          if (e.word !== 'changed' || tries) throw e
        }
      }
      if (disposed) return
      parse()
      editing = null
      if (day !== undefined) { chosen = day; [year, month] = fromDay(day) }
      draw()
      say('')
      cardChanged(FOLDER)
      focusDay()
    } catch (e) {
      say(e.gone ? t('calGone') : e.word ? errorText(e) : t('calRefused'), true)
      // What was typed stays, and saving it adds an event.
      if (e.gone && editing) editing.isNew = true
    } finally {
      busy = saving = false
      panel.inert = false
    }
  }
  function find(now) {
    const e = refind(now.events, editing.e)
    if (!e) throw Object.assign(Error('gone'), { gone: true })
    return e
  }
  function store() {
    if (!editing || editing.e.file || !form.valid()) return
    const draft = form.read(), was = editing.e
    if (!editing.isNew && !Object.values(changes(was, draft)).some(Boolean)) return drawDay()
    write((data, now) => {
      if (editing.isNew) {
        const id = [...crypto.getRandomValues(new Uint32Array(2))].map(n => n.toString(16).padStart(8, '0')).join('') + '@sumios'
        return [addEvent(data, draft, id, Date.now() / 1000 + device.skew), 1]
      }
      const e = find(now), what = changes(was, draft), lock = locks(e)
      if ((what.time && lock.time) || (what.day && lock.day)) throw Object.assign(Error('gone'), { gone: true })
      return [changeEvent(data, e, was, draft), 0]
    }, dayOf(draft.start))
  }
  async function remove() {
    const { e } = editing
    if (busy || !await ask(t(e.freq ? 'calDeleteAll' : 'calDeleteOne', { name: e.title || t('untitled') }), t('yesDelete'))) return
    write((data, now) => [removeEvent(data, find(now)), -1])
  }

  const off = onCardChange(folder => { if (!busy && !editing && (!folder || folder === FOLDER)) load() })
  // A day may end while the window is open.
  const tick = setInterval(() => { if (!busy && !editing && !panel.contains(document.activeElement)) draw() }, 60000)
  draw()
  load()
  return {
    dirty,
    commands: { calNew: () => fresh(), calToday: goToday, calPrev: () => turn(-1), calNext: () => turn(1),
      prefsReload: load, save: store },
    dispose() { disposed = true; clearInterval(tick); off(); resize.disconnect() },
  }
}
