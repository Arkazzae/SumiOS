// The files of the Calendar app, read and changed by the rules of apps/calendar (ics.c, date.c).
// A file is held as a string with one character for each byte, so that every line which is not
// touched goes back to the card as it was, its folds, line ends and wrong bytes included.
// Days count from 1 January 1970, minutes from its midnight, both in local time. No DOM here.

export const DAY = 1440
export const TITLE_BYTES = 120 // Longer ones would be cut when the event is changed on the device.
export const FILES_MAX = 8
const VALUE = 255, EXDATES = 16
const FREQS = ['', 'DAILY', 'WEEKLY', 'MONTHLY', 'YEARLY']
const DAYS = ['MO', 'TU', 'WE', 'TH', 'FR', 'SA', 'SU']
const COLOURS = ['blue', 'red', 'green', 'gold', 'purple']
export const INKS = ['#5B9BF3', '#F0665B', '#3FB465', '#F5BF2B', '#BC78E0'] // How the Portal shows them.
const OTHERS = [2, 4, 1, 3, 0] // The colour of each further file whose events name none.

export function toBinary(bytes) {
  let out = ''
  for (let i = 0; i < bytes.length; i += 8192) out += String.fromCharCode(...bytes.subarray(i, i + 8192))
  return out
}
export const toBytes = s => Uint8Array.from(s, c => c.charCodeAt(0))
const utf8 = s => new TextDecoder().decode(toBytes(s))
const binary = s => toBinary(new TextEncoder().encode(s))
export const byteLength = s => new TextEncoder().encode(s).length

// --- Days ---

export const dayOf = minute => Math.floor(minute / DAY)
export const toDay = (y, m, d) => Date.UTC(y, m - 1, d) / 864e5
export function fromDay(day) {
  const date = new Date(day * 864e5)
  return [date.getUTCFullYear(), date.getUTCMonth() + 1, date.getUTCDate()]
}
export const weekday = day => ((day + 3) % 7 + 7) % 7 // 0 is Monday.
const monthDays = (y, m) => new Date(Date.UTC(y, m, 0)).getUTCDate()
const upTo = (n, step) => Math.ceil(n / step) * step

// The first day from `day` on that the rule gives, without the days left out and the end.
function candidate(e, day) {
  const first = dayOf(e.start)
  if (day <= first) return first
  if (e.odd || !e.freq) return null
  if (e.freq === 1) {
    let c = first + upTo(day - first, e.interval)
    for (let i = 0; i < 7; i++, c += e.interval) if (!e.days || e.days >> weekday(c) & 1) return c
    return null
  }
  if (e.freq === 2) {
    const days = e.days || 1 << weekday(first), week0 = first - weekday(first), step = 7 * e.interval
    let week = week0 + upTo(day - weekday(day) - week0, step)
    day = Math.max(day, week)
    for (let i = 0; i < 2; i++, week += step, day = week)
      for (let c = day; c < week + 7; c++) if (days >> weekday(c) & 1) return c
    return null
  }
  // Months without the date of the first occurrence are left out.
  const [y, m, d] = fromDay(first), [y2, m2] = fromDay(day), step = e.interval * (e.freq === 4 ? 12 : 1)
  let k = upTo((y2 - y) * 12 + m2 - m, step)
  for (let i = 0; i < 60; i++, k += step) {
    const at = y * 12 + m - 1 + k, year = Math.floor(at / 12), month = at % 12 + 1
    if (year > 5000) break
    if (d > monthDays(year, month)) continue
    const c = toDay(year, month, d)
    if (c >= day) return c
  }
  return null
}

function next(e, from) {
  const first = dayOf(e.start), time = e.start - first * DAY
  let day = Math.max(from, first)
  for (let tries = 0; tries <= EXDATES; tries++) {
    const found = candidate(e, day)
    if (found === null || found * DAY + time > e.until) return null
    if (!e.exdates.includes(found)) return found * DAY + time
    day = found + 1
  }
  return null
}

// --- Reading ---

// 20261222, 20261222T183000 or 20261222T173000Z, as [minute, whole day].
function parseWhen(v, zone) {
  const m = /^(\d{4})(\d\d)(\d\d)(?:T(\d\d)(\d\d)(\d\d)(Z?))?$/i.exec(v)
  if (!m) return null
  const [y, mo, d, h = 0, min = 0, s = 0] = m.slice(1, 7).map(x => x && +x)
  if (y < 1900 || y > 4000 || mo < 1 || mo > 12 || d < 1 || d > monthDays(y, mo) || h > 23 || min > 59 || s > 60) return null
  const minute = toDay(y, mo, d) * DAY + h * 60 + min
  return [m[7] ? minute + zone(minute) : minute, m[4] === undefined]
}

function parseDuration(v) {
  const m = /^\+?P((?:\d+[WD])*)(T(?:\d+[HMS])*)*$/i.exec(v)
  if (!m || !/\d/.test(v)) return null
  let total = 0
  for (const [, n, unit] of v.toUpperCase().matchAll(/(\d+)([A-Z])/g)) total += n * { W: 7 * DAY, D: DAY, H: 60, M: 1, S: 0 }[unit]
  return total > 5e7 ? null : total
}

const WORDS = [['red crimson tomato coral salmon maroon pink', 1], ['green lime olive teal', 2],
  ['yellow gold orange khaki amber', 3], ['purple violet magenta orchid plum indigo fuchsia lavender', 4]]
  .flatMap(([words, colour]) => words.split(' ').map(word => [word, colour]))
const RGB = [[0x1B, 0x66, 0xD9], [0xD4, 0x37, 0x2B], [0x1B, 0x7F, 0x3B], [0xF5, 0xBF, 0x2B], [0x8A, 0x35, 0xB0]]
function parseColour(v) {
  v = v.slice(0, 31).toLowerCase()
  if (/^#[\da-f]{6}$/.test(v)) {
    const far = RGB.map(rgb => rgb.reduce((n, c, i) => n + (parseInt(v.slice(1 + 2 * i, 3 + 2 * i), 16) - c) ** 2, 0))
    return far.indexOf(Math.min(...far))
  }
  return WORDS.find(([word]) => v.includes(word))?.[1] ?? 0
}

function parseRule(e, v, zone) {
  if (e.rules++) e.odd = true
  if (!v) return
  for (const part of v.replace(/;$/, '').split(';')) {
    const at = part.indexOf('='), key = part.slice(0, at).toUpperCase(), value = part.slice(at + 1).toUpperCase()
    const n = /^\d{1,6}$/.test(value) ? +value : 0
    const until = key === 'UNTIL' && parseWhen(value, zone)
    if (at < 0) e.odd = true
    else if (key === 'FREQ') {
      e.freq = Math.max(0, FREQS.indexOf(value, 1))
      if (!e.freq) e.odd = true
    } else if (key === 'INTERVAL' && n >= 1 && n <= 255) e.interval = n
    else if (key === 'COUNT' && n >= 1 && n <= 1000) e.count = n
    else if (until) e.until = until[0] + (until[1] ? DAY - 1 : 0)
    else if (key === 'BYDAY') {
      e.fixed = true
      for (const day of value ? value.replace(/,$/, '').split(',') : []) {
        const k = DAYS.indexOf(day)
        if (k < 0) e.odd = true
        else e.days |= 1 << k
      }
    } else if (key === 'BYMONTHDAY' && n >= 1 && n <= 31) { e.fixed = true; e.ruleDay = n }
    else if (key === 'BYMONTH' && n >= 1 && n <= 12) { e.fixed = true; e.ruleMonth = n }
    else if (key !== 'WKST') e.odd = true
  }
}

// What the rule says, checked against the first occurrence once both are known.
function settle(e) {
  if (!e.rules) return
  const [, m, d] = fromDay(dayOf(e.start))
  if (!e.freq || (e.ruleDay && e.ruleDay !== d) || (e.ruleMonth && (e.ruleMonth !== m || e.freq !== 4)) ||
      (e.days && e.freq > 2)) e.odd = true
  if (e.odd || !e.count) return
  const open = { ...e, until: Infinity, exdates: [] }
  let at = e.start
  for (let i = 1; i < e.count; i++) {
    const found = next(open, dayOf(at) + 1)
    if (found === null) break
    at = found
  }
  e.until = Math.min(e.until, at)
}

// One line with its folds, as [name, value, where the next line starts]. A line break before a
// space or a tab goes on with the line.
function lineAt(s, at) {
  let end = s.indexOf('\n', at)
  while (end >= 0 && (s[end + 1] === ' ' || s[end + 1] === '\t')) end = s.indexOf('\n', end + 1)
  const after = end < 0 ? s.length : end + 1
  // An attached picture can be long. Nothing after the first bytes of one is of use.
  const line = s.slice(at, Math.min(after, at + 65536)).replace(/\r/g, '').replace(/\n[ \t]/g, '').replace(/\n$/, '')
  const [, name, value] = /^([^:;]*)(?:;(?:[^":]|"[^"]*")*)?:([^]*)$/.exec(line) ?? [, '', '']
  return [name.toUpperCase(), value, after]
}

// `file` is the place of the file in the list: 0 for calendar.ics, the only one the app writes.
// `zone(minute)` gives the minutes local time is ahead of UTC at that minute in UTC.
export function parseCalendar(s, file, zone) {
  const events = []
  let e = null, depth = 0, broken = 0, end = 0
  for (let at = 0, after; at < s.length; at = after) {
    let name, value
    ;[name, value, after] = lineAt(s, at)
    const word = value.toUpperCase()
    if (name === 'BEGIN') {
      if (word === 'VEVENT') {
        // An event cannot hold another: the one that is open was cut short.
        if (e) { broken++; depth = e.depth - 1 }
        e = { file, at, depth: depth + 1, until: Infinity, interval: 1, freq: 0, days: 0, rules: 0, exdates: [],
          uid: '', title: '', colour: file ? OTHERS[(file - 1) % 5] : 0, replaces: null }
      }
      depth++
      continue
    }
    if (name === 'END') {
      if (e && depth === e.depth && word === 'VEVENT') {
        if (e.start === undefined) broken++
        else {
          e.size = after - at + (at - e.at)
          let length = e.end !== undefined ? e.end - e.start : e.duration ?? (e.allDay ? DAY : 0)
          length = Math.max(0, length)
          e.length = e.allDay ? Math.max(DAY, upTo(length, DAY)) : length
          settle(e)
          events.push(e)
        }
        e = null
      }
      if (word === 'VCALENDAR' && !end) end = at
      depth = Math.max(0, depth - 1)
      continue
    }
    if (!e || depth !== e.depth) continue
    const short = value.slice(0, VALUE)
    const when = /^(DTSTART|DTEND|RECURRENCE-ID)$/.test(name) && parseWhen(short, zone)
    if (name === 'SUMMARY')
      e.title = utf8(value.replace(/\\([^])/g, (_, c) => c === 'n' || c === 'N' ? ' ' : c))
    else if (name === 'DTSTART' && when) [e.start, e.allDay] = when
    else if (name === 'DTEND' && when) e.end = when[0]
    else if (name === 'RECURRENCE-ID' && when) e.replaces = when[0]
    else if (name === 'DURATION') e.duration = parseDuration(short) ?? undefined
    else if (name === 'RRULE') {
      if (value.length > VALUE) e.odd = true
      else parseRule(e, value, zone)
    } else if (name === 'EXDATE') {
      for (const item of value.split(',')) {
        const found = parseWhen(item, zone)
        if (found && e.exdates.length < EXDATES) e.exdates.push(dayOf(found[0]))
        else if (found) e.odd = true
      }
    } else if (name === 'COLOR') e.colour = parseColour(value)
    else if (name === 'UID') e.uid = short
    else if (name === 'STATUS') e.cancelled = word === 'CANCELLED'
  }
  if (e) broken++
  const moved = new Set(events.filter(e => e.replaces !== null).map(e => e.uid))
  for (const e of events) e.moved = !!e.freq && e.replaces === null && moved.has(e.uid)
  return { events, broken, end }
}

// --- Occurrences ---

const series = (e, start) => e.file + '\n' + e.uid + '\n' + start

// Every occurrence that touches the days `first` to `last` and has not ended at minute `after`.
export function occurrences(events, first, last, after = -Infinity) {
  const found = [], replaced = new Set()
  for (const e of events) if (e.replaces !== null) replaced.add(series(e, e.replaces))
  for (const e of events) {
    // One that is cancelled only takes its occurrence away.
    if (e.cancelled && e.replaces !== null) continue
    const long = Math.max(e.length, 1)
    for (let from = first - Math.ceil(e.length / DAY); ;) {
      const start = next(e, from)
      if (start === null || dayOf(start) > last) break
      from = dayOf(start) + 1
      if (e.moved && replaced.has(series(e, start))) continue
      if (start + long > Math.max(after, first * DAY)) found.push({ e, start })
    }
  }
  return found.sort((a, b) => a.start - b.start || b.e.allDay - a.e.allDay)
}
export const touches = ({ e, start }, day) => start < (day + 1) * DAY && start + Math.max(e.length, 1) > day * DAY

// --- Changing calendar.ics ---

// "NAME:value", folded after 75 bytes between characters.
function line(name, value, eol, escape) {
  let rest = name + ':' + (escape ? binary(value).replace(/[\\;,]/g, '\\$&') : value), out = ''
  while (rest) {
    let take = out ? 74 : 75
    while (take < rest.length && (rest.charCodeAt(take) & 0xC0) === 0x80) take--
    out += (out ? ' ' : '') + rest.slice(0, take) + eol
    rest = rest.slice(take)
  }
  return out
}
const two = n => String(n).padStart(2, '0')
function stamp(minute, dateOnly) {
  const [y, m, d] = fromDay(dayOf(minute)), time = minute - dayOf(minute) * DAY
  return String(y).padStart(4, '0') + two(m) + two(d) + (dateOnly ? '' : 'T' + two(Math.floor(time / 60)) + two(time % 60) + '00')
}
function timeLines(draft, eol) {
  const kind = draft.allDay ? ';VALUE=DATE' : ''
  return line('DTSTART' + kind, stamp(draft.start, draft.allDay), eol) +
    (draft.length ? line('DTEND' + kind, stamp(draft.start + draft.length, draft.allDay), eol) : '')
}
const ruleLine = (draft, eol) => draft.freq
  ? line('RRULE', 'FREQ=' + FREQS[draft.freq] + (draft.interval > 1 ? ';INTERVAL=' + draft.interval : ''), eol) : ''

// A draft has title, start, length, allDay, freq, interval and colour, as an event does.
export function changes(e, draft) {
  return {
    title: draft.title !== e.title,
    time: draft.start !== e.start || draft.length !== e.length || draft.allDay !== e.allDay,
    day: dayOf(draft.start) !== dayOf(e.start) || draft.allDay !== e.allDay,
    rule: draft.freq !== e.freq || draft.interval !== e.interval,
    colour: draft.colour !== e.colour,
  }
}

// What has to stay in an event. Days moved apart by events of their own name the old time in
// other blocks of the file. A rule that names its days would not agree with another first day.
export const locks = e => ({
  time: !!e.odd || (!!e.freq && (e.moved || e.exdates.length === EXDATES)),
  day: !!e.fixed,
})

// The line ends of the file, for the lines that are added to it.
const ends = s => /\r?\n/.exec(s)?.[0] ?? '\r\n'

export function addEvent(s, draft, id, now) {
  const eol = ends(s)
  const event = 'BEGIN:VEVENT' + eol + line('UID', id, eol) + line('DTSTAMP', stamp(dayOf(now / 60) * DAY +
    Math.floor(now / 60) % DAY).slice(0, -2) + two(Math.floor(now) % 60) + 'Z', eol) + line('SUMMARY', draft.title, eol, true) +
    timeLines(draft, eol) + ruleLine(draft, eol) + line('COLOR', COLOURS[draft.colour], eol) + 'END:VEVENT' + eol
  if (!s) return ['BEGIN:VCALENDAR', 'VERSION:2.0', 'PRODID:-//SumiOS//Calendar//EN', ''].join(eol) + event + 'END:VCALENDAR' + eol
  const at = parseCalendar(s, 0, () => 0).end || s.length
  return s.slice(0, at) + (at === s.length && !s.endsWith('\n') ? eol : '') + event + s.slice(at)
}

// Leaves out the properties that change, wherever they are in the event, and puts the new ones in
// front of its end. `was` is the event the draft was made from, `e` where it is now.
export function changeEvent(s, e, was, draft) {
  const what = changes(was, draft), eol = ends(s), gone = new Set(), end = e.at + e.size
  let lines = ''
  if (what.title) { gone.add('SUMMARY'); lines += line('SUMMARY', draft.title, eol, true) }
  if (what.time) { for (const name of ['DTSTART', 'DTEND', 'DURATION']) gone.add(name); lines += timeLines(draft, eol) }
  if (what.rule) { gone.add('RRULE'); lines += ruleLine(draft, eol) }
  if (what.time && e.exdates.length) {
    // The days left out move along, or other programs would bring them back.
    const by = dayOf(draft.start) - dayOf(e.start), time = draft.start - dayOf(draft.start) * DAY
    gone.add('EXDATE')
    lines += line('EXDATE' + (draft.allDay ? ';VALUE=DATE' : ''),
      e.exdates.map(day => stamp((day + by) * DAY + time, draft.allDay)).join(','), eol)
  }
  if (what.colour) { gone.add('COLOR'); lines += line('COLOR', COLOURS[draft.colour], eol) }
  let out = s.slice(0, e.at), depth = 0
  for (let at = e.at, after; at < end; at = after) {
    let name
    ;[name, , after] = lineAt(s, at)
    if (name === 'BEGIN') depth++
    if (name === 'END' && !--depth) out += lines
    if (depth !== 1 || !gone.has(name)) out += s.slice(at, after)
  }
  return out + s.slice(end)
}

export const removeEvent = (s, e) => s.slice(0, e.at) + s.slice(e.at + e.size)

// An event that was opened, in a newer reading of the file. Of several alike only the one in the
// same place will do.
export function refind(events, was) {
  const like = events.filter(e => e.uid === was.uid && e.start === was.start && e.title === was.title && e.replaces === was.replaces)
  return like.find(e => e.at === was.at && e.size === was.size) ?? (like.length === 1 ? like[0] : null)
}
