// What the mock's card holds for the windows of single apps. Dates are counted from today, so
// that the calendar is never empty.

import { crc32, deflateRawSync, deflateSync } from 'node:zlib'
import { bookFolder, bookId, COVER_H, COVER_W, isEpub } from '../../components/portal/web/book-files.js'

const two = n => String(n).padStart(2, '0')

function calendar(file, pl) {
  const day = (offset, time) => {
    const d = new Date()
    d.setDate(d.getDate() + offset)
    return `${d.getFullYear()}${two(d.getMonth() + 1)}${two(d.getDate())}` + (time ? `T${time}00` : '')
  }
  const fromMonday = (new Date().getDay() + 6) % 7
  const week = (weekday, weeks = 0) => weekday - fromMonday + 7 * weeks
  let n = 0
  const event = (title, start, end, ...more) => ['BEGIN:VEVENT', `UID:${two(++n)}a7c1e2@sumios`, 'DTSTAMP:20260901T080000Z',
    `SUMMARY:${title.replace(/,/g, '\\,')}`, (start.length > 8 ? 'DTSTART:' : 'DTSTART;VALUE=DATE:') + start,
    (end.length > 8 ? 'DTEND:' : 'DTEND;VALUE=DATE:') + end, ...more, 'END:VEVENT']
  const whole = (...events) => ['BEGIN:VCALENDAR', 'VERSION:2.0', 'PRODID:-//SumiOS//Calendar//EN', ...events.flat(),
    'END:VCALENDAR', ''].join('\r\n')
  file('/calendar/calendar.ics', whole(
    event(pl ? 'Basen' : 'Swimming', day(week(1, -6), '1830'), day(week(1, -6), '1930'), 'RRULE:FREQ=WEEKLY', 'COLOR:blue',
      `EXDATE:${day(week(1, 1), '1830')}`),
    event(pl ? 'Angielski z Martą' : 'Spanish with Marta', day(week(3, -8), '1700'), day(week(3, -8), '1800'), 'RRULE:FREQ=WEEKLY;INTERVAL=2', 'COLOR:green'),
    event(pl ? 'Dentysta' : 'Dentist', day(2, '0915'), day(2, '1000'), 'COLOR:red', 'BEGIN:VALARM', 'ACTION:DISPLAY',
      'DESCRIPTION:Dentist', 'TRIGGER:-PT1H', 'END:VALARM'),
    event(pl ? 'Oddać książki do biblioteki' : 'Return the library books', day(0, '1600'), day(0, '1630'), 'COLOR:gold'),
    event(pl ? 'Kolacja u Ewy' : 'Dinner at Ewa’s', day(0, '1900'), day(0, '2200'), 'COLOR:purple'),
    event(pl ? 'Góry z Olą i Tomkiem, schronisko na Turbaczu' : 'Mountains with Ola and Tomek, the hut on Turbacz', day(week(4, 1)), day(week(7, 1)), 'COLOR:green'),
    event(pl ? 'Czynsz' : 'Rent', day(-new Date().getDate() - 20).slice(0, 6) + '10', day(-new Date().getDate() - 20).slice(0, 6) + '11', 'RRULE:FREQ=MONTHLY', 'COLOR:gold'),
    event(pl ? 'Przegląd roweru' : 'Bike service', day(-6, '1100'), day(-6, '1130'), 'COLOR:blue'),
    event(pl ? 'Kino' : 'Cinema', day(-3, '2015'), day(-3, '2230'), 'COLOR:purple'),
  ), 60 * 5)
  // A calendar another program made: only for reading, like on the device.
  const birthday = (name, offset, year) => event(name, String(year) + day(offset).slice(4), String(year) + day(offset + 1).slice(4), 'RRULE:FREQ=YEARLY')
  file(`/calendar/${pl ? 'Urodziny' : 'Birthdays'}.ics`, whole(birthday(pl ? 'Urodziny Oli' : 'Ola’s birthday', 4, 1994),
    birthday(pl ? 'Urodziny taty' : 'Dad’s birthday', 17, 1961)), 60 * 24 * 40)
}

function flashcards(file, pl) {
  const deck = (name, cards, days) => file(`/flashcards/${name}.tsv`, cards.map(card => card.join('\t') + '\n').join(''), 60 * 24 * days)
  deck(pl ? 'Hiszpański, kuchnia' : 'Spanish, the kitchen', [['la cuchara', 'łyżka', 'spoon'], ['el tenedor', 'widelec', 'fork'],
    ['el cuchillo', 'nóż', 'knife'], ['la olla', 'garnek', 'pot'], ['la sartén', 'patelnia', 'frying pan'], ['el horno', 'piekarnik', 'oven'],
    ['la nevera', 'lodówka', 'fridge'], ['hervir', 'gotować we wrzątku', 'to boil'], ['pelar', 'obierać', 'to peel'],
    ['una pizca de sal', 'szczypta soli', 'a pinch of salt'], ['¿Me pasas el aceite?', 'Podasz mi olej?', 'Could you pass me the oil?']]
    .map(([q, a, b]) => [q, pl ? a : b]), 1)
  deck(pl ? 'Alfabet Morse’a' : 'Morse code', [['A', '.-'], ['B', '-...'], ['C', '-.-.'], ['D', '-..'], ['E', '.'], ['F', '..-.'], ['G', '--.'],
    ['H', '....'], ['I', '..'], ['J', '.---'], ['K', '-.-'], ['L', '.-..'], ['M', '--'], ['N', '-.'], ['O', '---'], ['P', '.--.'], ['Q', '--.-'],
    ['R', '.-.'], ['S', '...'], ['T', '-'], ['U', '..-'], ['V', '...-'], ['W', '.--'], ['X', '-..-'], ['Y', '-.--'], ['Z', '--..']], 9)
  deck(pl ? 'Chmury' : 'Clouds', pl
    ? [['Cirrus', 'Wysoka, z kryształków lodu, wygląda jak pióra. Często zapowiada zmianę pogody.'], ['Cumulus', 'Kłębiasta, z płaską podstawą. Pogodny dzień.'],
      ['Stratus', 'Niska, szara warstwa. Mżawka.'], ['Cumulonimbus', 'Burzowa, sięga kilkunastu kilometrów i ma wierzch jak kowadło.'], ['Nimbostratus', 'Ciemna warstwa, z której długo pada.']]
    : [['Cirrus', 'High, made of ice crystals, looks like feathers. Often comes before a change of weather.'], ['Cumulus', 'Heaped, with a flat base. A fair day.'],
      ['Stratus', 'A low grey layer. Drizzle.'], ['Cumulonimbus', 'A storm cloud, over ten kilometres tall with a top like an anvil.'], ['Nimbostratus', 'A dark layer with long rain.']], 30)
}

// --- Books, invented, with covers drawn here ---

// How much of a pixel a shape covers, from the distance to its edge.
let wide = 304
const edge = d => Math.max(0, Math.min(1, .5 - d * wide))
const mix = (a, b, k) => a.map((c, i) => c + (b[i] - c) * k)
const rgb = hex => [hex >> 16, hex >> 8 & 255, hex & 255]
const disc = (x, y, cx, cy, r) => edge(Math.hypot(x - cx, y - cy) - r)
// Colour at x from 0 to 1 and y from 0 to 1.41.
const ART = {
  lake(x, y) {
    let c = mix(rgb(0x1b2c4a), rgb(0xd97b5a), Math.min(1, y / .85))
    c = mix(c, rgb(0xf7dca6), disc(x, y, .5, .62, .19))
    if (y > .84) {
      c = mix(rgb(0x20405c), rgb(0x0e1a2c), (y - .84) / .57)
      for (let i = 0; i < 7; i++) c = mix(c, rgb(0xf7c98f), edge(Math.max(Math.abs(y - .9 - i * .055) - .009, Math.abs(x - .5) - .2 + i * .022)))
    }
    return c
  },
  hills(x, y) {
    let c = rgb(0xf1e4c8)
    c = mix(c, rgb(0xe0563b), disc(x, y, .7, .42, .13))
    ;[[.62, .13, 5, .4, 0x8fae9b], [.8, .1, 7, 1.7, 0x55826f], [.98, .09, 4.4, 3.4, 0x2c5648], [1.18, .06, 6, 5, 0x15332c]]
      .forEach(([at, high, bend, shift, colour]) => { c = mix(c, rgb(colour), edge((at + high * Math.sin(x * bend + shift) - y) * .8)) })
    return c
  },
  rings(x, y) {
    const d = Math.hypot(x - .5, y - .7), ring = Math.floor(d / .075)
    const c = rgb([0xf4c542, 0x17325c, 0xe9e2d0, 0xc8402f, 0x17325c, 0xe9e2d0][ring % 6])
    return mix(c, rgb(0x17325c), edge(.45 - d))
  },
  city(x, y) {
    let c = mix(rgb(0x2a1f4d), rgb(0xa54a78), y / 1.41)
    ;[[.02, .2, .62], [.2, .15, .84], [.36, .2, .5], [.57, .13, .75], [.71, .27, .6]].forEach(([left, across, top], i) => {
      const inside = Math.max(left - x, x - left - across, top - y)
      c = mix(c, rgb(0x150f2b), edge(inside))
      const u = (x - left) % .055, v = (y - top) % .08, lit = (Math.floor((x - left) / .055) * 7 + Math.floor((y - top) / .08) * 5 + i * 3) % 4 === 0
      if (inside < -.02 && lit) c = mix(c, rgb(0xf6cf6b), edge(Math.max(Math.abs(u - .03) - .011, Math.abs(v - .05) - .017)))
    })
    return c
  },
}
const paint = (art, w, h) => {
  const out = Buffer.alloc(w * h * 3)
  wide = w
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) out.set(ART[art]((x + .5) / w, (y + .5) / w).map(Math.round), 3 * (y * w + x))
  return out
}
function png(pixels, w, h) {
  const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type), data]), out = Buffer.alloc(body.length + 8)
    out.writeUInt32BE(data.length)
    body.copy(out, 4)
    out.writeUInt32BE(crc32(body), body.length + 4)
    return out
  }
  const head = Buffer.alloc(13), rows = Buffer.alloc((w * 3 + 1) * h)
  head.writeUInt32BE(w)
  head.writeUInt32BE(h, 4)
  head.set([8, 2], 8)
  for (let y = 0; y < h; y++) pixels.copy(rows, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3)
  return Buffer.concat([Buffer.from('\x89PNG\r\n\x1a\n', 'latin1'), chunk('IHDR', head), chunk('IDAT', deflateSync(rows)), chunk('IEND', Buffer.alloc(0))])
}
export function zip(parts) {
  const body = [], list = []
  let at = 0
  for (const [name, data, packed = true] of parts) {
    const raw = Buffer.from(data), bytes = packed ? deflateRawSync(raw) : raw, path = Buffer.from(name), head = Buffer.alloc(30), entry = Buffer.alloc(46)
    head.writeUInt32LE(0x04034b50)
    head.writeUInt16LE(20, 4)
    head.writeUInt16LE(packed ? 8 : 0, 8)
    head.writeUInt32LE(crc32(raw), 14)
    head.writeUInt32LE(bytes.length, 18)
    head.writeUInt32LE(raw.length, 22)
    head.writeUInt16LE(path.length, 26)
    entry.writeUInt32LE(0x02014b50)
    entry.writeUInt16LE(20, 4)
    head.copy(entry, 6, 4, 30)
    entry.writeUInt32LE(at, 42)
    body.push(head, path, bytes)
    list.push(entry, path)
    at += 30 + path.length + bytes.length
  }
  const directory = Buffer.concat(list), end = Buffer.alloc(22)
  end.writeUInt32LE(0x06054b50)
  end.writeUInt16LE(parts.length, 8)
  end.writeUInt16LE(parts.length, 10)
  end.writeUInt32LE(directory.length, 12)
  end.writeUInt32LE(at, 16)
  return Buffer.concat([...body, directory, end])
}
const xml = s => s.replace(/&/g, '&amp;').replace(/</g, '&lt;')
function epub({ title, author, art, chapters }) {
  const page = i => `<?xml version="1.0" encoding="UTF-8"?>\n<html xmlns="http://www.w3.org/1999/xhtml"><head><title>${i + 1}</title></head><body><h2>${i + 1}</h2>` +
    chapters[i].map(p => `<p>${xml(p)}</p>`).join('') + '</body></html>'
  return zip([['mimetype', 'application/epub+zip', false],
    ['META-INF/container.xml', '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/book.opf" media-type="application/oebps-package+xml"/></rootfiles></container>'],
    ['OEBPS/book.opf', '<?xml version="1.0" encoding="UTF-8"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/">' +
      `<dc:title>${xml(title)}</dc:title><dc:creator>${xml(author)}</dc:creator></metadata><manifest>` +
      (art ? '<item id="cover" href="images/cover.png" media-type="image/png" properties="cover-image"/>' : '') +
      chapters.map((_, i) => `<item id="c${i}" href="text/${i}.xhtml" media-type="application/xhtml+xml"/>`).join('') + '</manifest><spine>' +
      chapters.map((_, i) => `<itemref idref="c${i}"/>`).join('') + '</spine></package>'],
    ...(art ? [['OEBPS/images/cover.png', png(paint(art, 304, 428), 304, 428), false]] : []),
    ...chapters.map((_, i) => [`OEBPS/text/${i}.xhtml`, page(i)])])
}

// What the app keeps about books, as apps/reader/files.c and shelf.c write it.
function sum(bytes) {
  let hash = 2166136261
  for (const byte of bytes) hash = Math.imul(hash ^ byte, 16777619)
  return (hash ^ 0x5EED) >>> 0
}
export function shelfFile(books) {
  const list = Buffer.alloc(28 * books.length), head = Buffer.alloc(8)
  books.forEach(({ name, recent = 0, read = 0xffff, key }, i) => {
    list.writeUInt32LE(bookId(name), 28 * i)
    list.writeUInt32LE(recent, 28 * i + 4)
    list.writeUInt16LE(i, 28 * i + 8)
    list.writeUInt16LE(read, 28 * i + 10)
    list.write(key, 28 * i + 12, 16, 'latin1')
  })
  head[0] = 1
  head.writeUInt16LE(books.length, 2)
  head.writeUInt32LE(sum(list), 4)
  return Buffer.concat([head, list])
}
export function infoFile({ name, size, title, author = '', cover, trouble = 0 }) {
  const out = Buffer.alloc(220)
  out.set([isEpub(name) ? 2 : 3, cover ? 2 : 1, trouble, cover ? 1 : 0])
  out.writeUInt32LE(size, 4)
  out.write(title, 22, 127)
  out.write(author, 150, 63)
  out.writeUInt32LE(sum(out.subarray(0, 216)), 216)
  return out
}
function coverFile(art) {
  const pixels = paint(art, COVER_W, COVER_H), out = Buffer.alloc(COVER_W * COVER_H * 2)
  for (let i = 0; i < COVER_W * COVER_H; i++)
    out.writeUInt16LE(pixels[3 * i] >> 3 << 11 | pixels[3 * i + 1] >> 2 << 5 | pixels[3 * i + 2] >> 3, 2 * i)
  return out
}

function books(pl) {
  const chapters = pl
    ? [['Łódź stała przy pomoście od września i nikt nie pytał, czyja jest.', 'Rano mgła zeszła niżej niż zwykle. Słychać było tylko wiosło, które obijało się o deski.'],
      ['Klucz wisiał tam, gdzie zawsze, za listwą przy oknie.', 'W środku pachniało kawą i mokrym drewnem. Ktoś zostawił na stole mapę z jednym kółkiem.']]
    : [['The boat had stood by the pier since September and nobody asked whose it was.', 'In the morning the fog came lower than usual. Only an oar could be heard, knocking on the boards.'],
      ['The key hung where it always did, behind the board by the window.', 'It smelled of coffee and wet wood inside. Someone had left a map on the table with a single circle on it.']]
  const book = (name, title, author, art, more) => ({ name, title, author, art, data: epub({ title, author, art, chapters }), ...more })
  return pl ? [
    book('lodz_przy_pomoscie.epub', 'Łódź przy pomoście', 'Hanna Wierzba', 'lake', { recent: 9, read: 430, key: 'lodzprzypomoscie' }),
    book('Sto wzgorz.epub', 'Sto wzgórz', 'Tomasz Zaręba', 'hills', { recent: 8, read: 80, key: 'stowzgorz' }),
    book('nocna zmiana.epub', 'Nocna zmiana', 'Olga Krynicka', 'city', { recent: 5, read: 1000, key: 'nocnazmiana' }),
    book('kregi.epub', 'Kręgi na wodzie i inne opowiadania', 'Marek Sowiński', 'rings'),
    book('atlas.epub', 'Mały atlas chmur', 'Ewa Lipska-Nowak', null),
    { name: 'przepisy_babci.txt', data: 'Zupa z dyni\n\nPiecz dynię, aż zmięknie. Dodaj cebulę i szczyptę gałki.\n' },
    { name: 'List do siebie.txt', data: 'Otwórz za rok.\n' },
  ] : [
    book('the_boat_by_the_pier.epub', 'The Boat by the Pier', 'Hannah Willow', 'lake', { recent: 9, read: 430, key: 'theboatbythepier' }),
    book('A hundred hills.epub', 'A Hundred Hills', 'Thomas Hazel', 'hills', { recent: 8, read: 80, key: 'ahundredhills' }),
    book('night shift.epub', 'Night Shift', 'Olga Crane', 'city', { recent: 5, read: 1000, key: 'nightshift' }),
    book('rings.epub', 'Rings on the Water and Other Stories', 'Mark Sowden', 'rings'),
    book('atlas.epub', 'A Small Atlas of Clouds', 'Eva Lind-Novak', null),
    { name: 'grandma_recipes.txt', data: 'Pumpkin soup\n\nRoast the pumpkin until soft. Add an onion and a pinch of nutmeg.\n' },
    { name: 'A letter to myself.txt', data: 'Open in a year.\n' },
  ]
}
// The covers take a moment to draw, so once is enough.
const shelves = new Map()
export function sampleBooks(pl) {
  if (!shelves.has(pl)) shelves.set(pl, books(pl))
  return shelves.get(pl)
}
function reader(file, pl) {
  const all = sampleBooks(pl), opened = all.filter(book => book.recent)
  all.forEach(({ name, data }, i) => file('/books/' + name, data, 60 * 24 * (3 + 11 * i)))
  file('/books/.reader/shelf', shelfFile(opened), 60)
  for (const book of opened) {
    const folder = bookFolder(bookId(book.name))
    file(folder + '/info', infoFile({ ...book, size: book.data.length, cover: book.art }), 60)
    file(folder + '/cover', coverFile(book.art), 60)
  }
}

export function sampleApps(file, language) {
  const pl = language === 'pl'
  calendar(file, pl)
  flashcards(file, pl)
  reader(file, pl)
}
