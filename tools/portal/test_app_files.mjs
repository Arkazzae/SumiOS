// The files that the windows of single apps read and write, by the rules of the apps in apps/.
// Run: node --test tools/portal/test_app_files.mjs
import assert from 'node:assert/strict'
import { test } from 'node:test'
import { addEvent, changeEvent, DAY, locks, occurrences, parseCalendar, refind, removeEvent, toBinary, toBytes,
  toDay } from '../../components/portal/web/calendar-ics.js'
import { CARDS_MAX, checkDeck, newCard, oneLine, parseDeck, parseRows, SIZE_MAX, writeDeck } from '../../components/portal/web/cards-tsv.js'

const utc = () => 0
const bin = s => toBinary(new TextEncoder().encode(s))
const at = (y, m, d, h = 0, min = 0) => toDay(y, m, d) * DAY + h * 60 + min

// What another program may write: its own parts, folds in the middle of a letter and of a name,
// parameters with a colon, lower case, a byte that is no UTF-8 and lines no reader knows.
const foreign = eol => (bin(`BEGIN:VCALENDAR
PRODID:-//Example Corp.//Planner 7//EN
VERSION:2.0
X-WR-CALNAME:Praca
BEGIN:VTIMEZONE
TZID:Europe/Warsaw
BEGIN:STANDARD
DTSTART:19701025T030000
RRULE:FREQ=YEARLY;BYDAY=-1SU;BYMONTH=10
END:STANDARD
END:VTIMEZONE
BEGIN:VEVENT
UID:first@example
DTSTART;TZID=Europe/Warsaw:20270104T090000
DTEND;TZID=Europe/Warsaw:20270104T093000
RRULE:FREQ=WEEKLY;BYDAY=MO,WE;UNTIL=20270301T090000Z
EXDATE;TZID=Europe/Warsaw:20270106T090000
SUMMARY;LANGUAGE=pl:Narada\\, sala 4 i bardzo długi tytuł\\; który
  ma jeszcze drugą linię
ATTENDEE;CN="Ola: dział A";PARTSTAT=ACCEPTED:mailto:ola@example.com
DESCRIPTION:Pierwsza linia\\nDruga\\, z przecinkiem\\nTrzecia bardzo długa kt
\tóra jest zawinięta tabulatorem
X-BROKEN:`) + '\xFF\xC5' + bin(`
BEGIN:VALARM
TRIGGER:-PT15M
SUMMARY:Alarm ma swój tytuł
DURATION:PT5M
END:VALARM
x-lower-case:kept
END:VEVENT
BEGIN:VEVENT
UID:second@example
DTSTART:20270105T170000Z
DURATION:PT1H30M
SUMMARY:Second
END:VEVENT
END:VCALENDAR
`)).replace(/\n/g, eol)

test('Calendar changes one property and leaves every other line of a foreign file as it was', () => {
  for (const eol of ['\r\n', '\n']) {
    const file = foreign(eol), { events, broken } = parseCalendar(file, 0, utc)
    assert.equal(broken, 0)
    assert.deepEqual(events.map(e => e.title), ['Narada, sala 4 i bardzo długi tytuł; który ma jeszcze drugą linię', 'Second'])
    const e = events[0], out = changeEvent(file, e, e, { ...e, title: 'Krótko, bez \\ sali' })
    const removed = file.slice(file.indexOf('SUMMARY;LANGUAGE'), file.indexOf('ATTENDEE'))
    const added = bin('SUMMARY:Krótko\\, bez \\\\ sali') + eol
    assert.equal(removed.split(eol).length, 3, 'the folded title goes with both its lines')
    const kept = file.replace(removed, ''), end = kept.indexOf('END:VEVENT')
    assert.equal(out, kept.slice(0, end) + added + kept.slice(end))
    assert.deepEqual(toBytes(out).length, out.length)
    assert.equal(parseCalendar(out, 0, utc).events[0].title, 'Krótko, bez \\ sali')
    // Nothing changed, nothing written.
    assert.equal(changeEvent(file, e, e, { ...e }), file)
  }
})

test('Calendar moves an event with its left out days and keeps the parts inside it', () => {
  const file = foreign('\r\n').replace(';BYDAY=MO,WE', ''), [e] = parseCalendar(file, 0, utc).events
  const out = changeEvent(file, e, e, { ...e, start: e.start + DAY + 60, length: 45 })
  const [moved] = parseCalendar(out, 0, utc).events
  assert.equal(moved.start, at(2027, 1, 5, 10))
  assert.equal(moved.length, 45)
  assert.deepEqual(moved.exdates, [toDay(2027, 1, 7)])
  assert.match(out, /DURATION:PT5M\r\nEND:VALARM/)
  assert.match(out, /RRULE:FREQ=WEEKLY;UNTIL=20270301T090000Z\r\n/)
  assert(!out.includes('DTSTART;TZID=Europe/Warsaw:2027'))
})

test('Calendar adds and deletes in files of any ending', () => {
  const draft = { title: 'ż'.repeat(60), start: at(2027, 2, 3, 23, 30), length: 90, allDay: false, freq: 2, interval: 2, colour: 3 }
  const made = addEvent('', draft, 'one@sumios', 1.8e9)
  assert(made.split('\r\n').every(line => line.length <= 75))
  const [e] = parseCalendar(made, 0, utc).events
  for (const key of Object.keys(draft)) assert.equal(e[key], draft[key], key)
  assert.match(made, /DTSTAMP:20270115T080000Z\r\n/)
  assert.match(made, /DTSTART:20270203T233000\r\nDTEND:20270204T010000\r\n/)
  const file = foreign('\n'), more = addEvent(file, { ...draft, allDay: true, start: at(2027, 2, 3), length: DAY }, 'x', 1.8e9)
  const end = file.indexOf('END:VCALENDAR')
  assert(more.startsWith(file.slice(0, end)) && more.endsWith(file.slice(end)) && !more.includes('\r'))
  assert.match(more, /DTSTART;VALUE=DATE:20270203\nDTEND;VALUE=DATE:20270204\n/)
  const last = parseCalendar(more, 0, utc).events.at(-1)
  assert.equal(removeEvent(more, last), file)
  // A file cut short gets its missing line end first.
  const cut = made.slice(0, made.indexOf('END:VCALENDAR') - 2)
  assert.equal(parseCalendar(addEvent(cut, draft, 'two', 1.8e9), 0, utc).events.length, 2)
  assert(addEvent(cut, draft, 'two', 1.8e9).startsWith(cut + '\r\nBEGIN:VEVENT'))
})

test('Calendar finds the days of events as the app does', () => {
  const event = (...lines) => bin(['BEGIN:VEVENT', ...lines, 'END:VEVENT', ''].join('\r\n'))
  const days = (file, from, to) => occurrences(parseCalendar(file, 0, () => 60).events, from, to)
    .map(o => new Date(o.start * 6e4).toISOString().slice(0, 16))
  const january = [toDay(2027, 1, 1), toDay(2027, 1, 31)]
  assert.deepEqual(days(event('DTSTART:20261231T233000Z'), ...january), ['2027-01-01T00:30'], 'UTC becomes local time')
  assert.deepEqual(days(event('DTSTART:20250131T080000', 'RRULE:FREQ=MONTHLY'), toDay(2027, 1, 1), toDay(2027, 4, 1)),
    ['2027-01-31T08:00', '2027-03-31T08:00'], 'months without the date are left out')
  assert.deepEqual(days(event('DTSTART:20270104T080000', 'RRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,FR;COUNT=4', 'EXDATE:20270108T080000'),
    ...january), ['2027-01-04T08:00', '2027-01-18T08:00', '2027-01-22T08:00'])
  assert.deepEqual(days(event('DTSTART;VALUE=DATE:20261230', 'DTEND;VALUE=DATE:20270103'), ...january), ['2026-12-30T00:00'])
  // One day of a series has an event of its own, another is cancelled.
  const series = event('UID:s', 'DTSTART:20270104T080000', 'RRULE:FREQ=DAILY;COUNT=4') +
    event('UID:s', 'RECURRENCE-ID:20270105T080000', 'DTSTART:20270105T120000') +
    event('UID:s', 'RECURRENCE-ID:20270106T080000', 'DTSTART:20270106T080000', 'STATUS:CANCELLED')
  assert.deepEqual(days(series, ...january), ['2027-01-04T08:00', '2027-01-05T12:00', '2027-01-07T08:00'])
  const [first] = parseCalendar(series, 0, utc).events
  assert.deepEqual(locks(first), { time: true, day: false })
  // A rule the app does not follow shows once and stays.
  const odd = event('DTSTART:20270104T080000', 'RRULE:FREQ=MONTHLY;BYDAY=1MO')
  assert.deepEqual(days(odd, toDay(2027, 1, 1), toDay(2027, 12, 31)), ['2027-01-04T08:00'])
  assert.equal(locks(parseCalendar(odd, 0, utc).events[0]).time, true)
})

test('Calendar finds an opened event again only when it is surely the same', () => {
  const file = foreign('\r\n'), second = parseCalendar(file, 0, utc).events[1]
  const changed = addEvent(removeEvent(file, parseCalendar(file, 0, utc).events[0]), { ...second, title: 'New' }, 'n', 1.8e9)
  assert.equal(refind(parseCalendar(changed, 0, utc).events, second).title, 'Second')
  const block = file.slice(second.at, second.at + second.size)
  assert.equal(refind(parseCalendar('X\r\n' + block + block, 0, utc).events, second), null)
  assert.equal(refind(parseCalendar(block.replace('Second', 'Third'), 0, utc).events, second), null)
})

const utf8 = s => new TextEncoder().encode(s)
const sides = deck => deck.cards.map(({ q, a }) => [q, a])

test('a deck stays the same bytes but for the cards that changed', () => {
  const file = '\ufeff\r\n4+5\t9\r\n\n\nDog\tPies\tthe animal\nkot\tcat\rskipped by the app\r\n\r\n'
  const deck = parseDeck(utf8(file))
  assert.deepEqual(sides(deck), [['4+5', '9'], ['Dog', 'Pies\tthe animal'], ['kot', 'cat']])
  assert.equal(writeDeck(deck), file)
  assert(checkDeck(deck).ok)
  deck.cards[0].a = 'dziewięć'
  deck.cards.push(newCard('koń', 'horse'), newCard())
  assert.equal(writeDeck(deck), file.replace('9', 'dziewięć').replace('app\r\n\r\n', 'app\r\nkoń\thorse\r\n\r\n'))
  // A last line without its end gets one before the next card.
  const open = parseDeck(utf8('a\tb'))
  open.cards.push(newCard('c', 'd'))
  assert.equal(writeDeck(open), 'a\tb\nc\td\n')
})

test('what the app refuses is known before saving', () => {
  const check = s => checkDeck(parseDeck(utf8(s)))
  assert.equal(check('a\tb\nnothing\n').half, 1)
  assert.equal(check('\tb\n').half, 0)
  assert.equal(check('a\tb\n\t\n').half, 1)
  assert(!check('\n\n').ok)
  assert(check('a\tb\n'.repeat(CARDS_MAX)).ok)
  assert(!check('a\tb\n'.repeat(CARDS_MAX + 1)).ok)
  assert(check('a\t' + 'b'.repeat(SIZE_MAX - 2)).ok)
  assert(!check('a\t' + 'b'.repeat(SIZE_MAX - 1)).ok)
  assert.equal(parseDeck(Uint8Array.of(97, 9, 0xb1)), null, 'not UTF-8')
  assert.equal(parseDeck(utf8('a\t\0b')), null)
  assert.equal(oneLine('one\r\ntwo\tthree\u0007'), 'one two three')
})

test('rows of a spreadsheet are read with their quotes', () => {
  assert.deepEqual(parseRows('a\tb\r\n\r\nc\td\r\n'), [['a', 'b'], ['c', 'd']])
  assert.deepEqual(parseRows('"two\nlines"\t"a ""word"""\n"open\tx"y\n'), [['two lines', 'a "word"'], ['"open', 'x"y']])
  assert.deepEqual(parseRows('one\n two \nthree'), [['one'], ['two'], ['three']])
  assert.deepEqual(parseRows('a\t\tc'), [['a', '', 'c']])
})
