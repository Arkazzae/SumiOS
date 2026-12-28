// What the mock's card holds for the windows of single apps. Dates are counted from today, so
// that the calendar is never empty.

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

export function sampleApps(file, language) {
  const pl = language === 'pl'
  calendar(file, pl)
  flashcards(file, pl)
}
