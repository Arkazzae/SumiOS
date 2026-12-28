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

export function sampleApps(file, language) {
  const pl = language === 'pl'
  calendar(file, pl)
}
