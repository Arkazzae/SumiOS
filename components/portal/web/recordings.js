// The recordings of /recordings as apps/recorder/app.c lists them: S and four digits, the newest number first.
export const MOST = 64
export function recordings(entries) {
  return entries.filter(e => !e.dir && /^S\d{4}\.wav$/i.test(e.name) && e.name[0] === 'S' && e.size >= 44)
    // Always 11,025 samples of 16 bits a second after 44 bytes, so the size tells the length.
    .map(e => ({ file: e.name, path: '/recordings/' + e.name, number: Number(e.name.slice(1, 5)), seconds: Math.floor((e.size - 44) / 22050), size: e.size, time: e.time }))
    .sort((a, b) => b.number - a.number)
}

// Neighbours of one day together. A time from before the device had a clock gives no day.
export function byDay(list) {
  const days = []
  for (const r of list) {
    const day = r.time > 1577836800 ? Math.floor(r.time / 86400) : null
    if (days.at(-1)?.day !== day) days.push({ day, list: [] })
    days.at(-1).list.push(r)
  }
  return days
}
