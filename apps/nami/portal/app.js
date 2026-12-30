// The Nami window in the Portal: albums and tracks of a Subsonic server from the app's account.
'use strict'

const { t, h, el, label, button, rows, tool, icon, panel, run } = ui
const TEXTS = {
  en: { title: 'Library', albums: 'Albums', page_prev: 'Previous page', page_next: 'Next page', end: 'End of the list.',
    pick: 'Choose a track to play', error: 'Playback failed', pause: 'Pause', resume: 'Resume', stop: 'Stop',
    next: 'Next track', prev: 'Previous track' },
  pl: { title: 'Biblioteka', albums: 'Albumy', page_prev: 'Poprzednia strona', page_next: 'Następna strona', end: 'To już koniec listy.',
    pick: 'Wybierz utwór do odtworzenia', error: 'Błąd odtwarzania', pause: 'Pauza', resume: 'Wznów', stop: 'Zatrzymaj',
    next: 'Następny utwór', prev: 'Poprzedni utwór' },
  ru: { title: 'Медиатека', albums: 'Альбомы', page_prev: 'Предыдущая страница', page_next: 'Следующая страница', end: 'Это конец списка.',
    pick: 'Выберите трек', error: 'Ошибка воспроизведения', pause: 'Пауза', resume: 'Продолжить', stop: 'Остановить',
    next: 'Следующий трек', prev: 'Предыдущий трек' },
  es: { title: 'Biblioteca', albums: 'Álbumes', page_prev: 'Página anterior', page_next: 'Página siguiente', end: 'Fin de la lista.',
    pick: 'Elige una canción', error: 'Error al reproducir', pause: 'Pausar', resume: 'Continuar', stop: 'Detener', next: 'Canción siguiente',
    prev: 'Canción anterior' },
  fr: { title: 'Bibliothèque', albums: 'Albums', page_prev: 'Page précédente', page_next: 'Page suivante', end: 'Fin de la liste.',
    pick: 'Choisissez un titre à écouter', error: 'Lecture impossible', pause: 'Pause', resume: 'Reprendre', stop: 'Arrêter', next: 'Titre suivant',
    prev: 'Titre précédent' },
  de: { title: 'Mediathek', albums: 'Alben', page_prev: 'Vorige Seite', page_next: 'Nächste Seite', end: 'Ende der Liste.',
    pick: 'Wähle einen Titel zum Abspielen', error: 'Wiedergabe fehlgeschlagen', pause: 'Pause', resume: 'Fortsetzen', stop: 'Stoppen',
    next: 'Nächster Titel', prev: 'Voriger Titel' },
}

// A cover of 96 x 96: the server's, as RGB565 from the device, or one of five drawn ones.
function cover(i, data) {
  const canvas = h('canvas', { width: 96, height: 96, 'aria-hidden': 'true' })
  const ctx = canvas.getContext('2d')
  const img = ctx.createImageData(96, 96)
  const wire = data?.byteLength === 18432 ? new DataView(data.buffer, data.byteOffset) : null
  let p = OFFSETS[i % 5], left = 0, value
  for (let k = 0; k < 9216; k++) {
    if (wire) value = wire.getUint16(2 * k, true)
    else if (!left--) {
      left = RUNS.charCodeAt(p++) - 1
      value = COLOURS[RUNS.charCodeAt(p++)]
    }
    const at = k * 4
    img.data[at] = (value >>> 11) * 255 / 31
    img.data[at + 1] = ((value >>> 5) & 63) * 255 / 63
    img.data[at + 2] = (value & 31) * 255 / 31
    img.data[at + 3] = 255
  }
  ctx.putImageData(img, 0, 0)
  return canvas
}

const time = n => Math.floor(n / 60) + ':' + String(Math.floor(n % 60)).padStart(2, '0')
const transport = {
  pause: 'M3 2h3v12H3ZM10 2h3v12h-3Z', resume: 'M4 2L14 8 4 14Z', stop: 'M3 3h10v10H3Z',
  prev: 'M2 3h2v10H2ZM14 3L5 8l9 5Z', next: 'M12 3h2v10h-2ZM2 3l9 5-9 5Z',
}

// Whether the window is on the desktop. Minimized, its page still counts as visible.
let seen = true
new IntersectionObserver(all => { seen = all.at(-1).isIntersecting }).observe(ui.root)

// The device plays the music. This window lists it, starts it and shows what plays.
ui.start(TEXTS, async () => {
  if (!await ui.profile('servers')) return t('setup')
  const { index, view } = ui
  const current = () => ui.view === view
  const ask = (action, ...args) => sumi.service(action, [index, ...args].join('\t'))
  const albums = el('nami-albums'), tracks = el('nami-tracks'), footer = el('nami-player')
  let page = 0, playing = false, waitUntil = 0, picked = -1, activePage = -1
  panel.append(el('nami-library', albums, tracks), footer)
  const pager = (i, more, move) => {
    const prev = tool('back', t('page_prev'), () => run(() => move(i - 1)))
    const next = tool('next', t('page_next'), () => run(() => move(i + 1)))
    prev.disabled = !i
    next.disabled = !more
    return el('nami-pages', prev, label(String(i + 1)), next)
  }
  async function state() {
    const result = await ask('state')
    if (!current()) return
    const [mode, , seconds, duration, name] = result.split('\t')
    playing = !!mode && !['0', '5'].includes(mode)
    if (playing) waitUntil = 0
    const control = key => {
      const b = button(icon(transport[key], { fill: true, size: 19 }), () => run(async () => {
        await ask(key)
        if (key === 'stop') waitUntil = 0
        await state()
      }), key === 'pause' || key === 'resume' ? 'play' : '')
      b.setAttribute('aria-label', t(key))
      b.title = t(key)
      return b
    }
    footer.replaceChildren(
      el('svc-main', h('strong', { text: name || t('pick') }), label(mode === '5' ? t('error') : 'Cardputer · Subsonic')),
      playing ? label(time(+seconds) + (+duration ? ' / ' + time(+duration) : ''), 'svc-date') : null,
      ...(playing ? [control('prev'), control(mode === '3' ? 'resume' : 'pause'), control('next'), control('stop')] : []))
  }
  async function library(next) {
    const data = rows(await ask('albums', next))
    if (!data.length && next) return t('end')
    page = next
    albums.replaceChildren(el('nami-heading', h('strong', { text: t('albums') }), pager(page, data.length === 20, library)))
    const show = async (i, slice = 0) => {
      const [id, title, artist, year] = data[i]
      const songs = rows(await ask('tracks', id, slice))
      if (slice && !songs.length) return t('end')
      const changed = i !== picked || page !== activePage
      picked = i
      activePage = page
      for (const [k, item] of [...albums.querySelectorAll('.nami-album')].entries()) item.setAttribute('aria-pressed', String(k === i))
      const art = el('nami-cover', !changed && tracks.querySelector('canvas') || cover(i))
      const top = el('nami-info', art, el('svc-main', h('h2', { text: title }), label([artist, year].filter(Boolean).join(' · '))))
      const table = el('nami-songs')
      songs.forEach(([name, seconds], n) => {
        const start = () => run(async () => {
          await ask('play', id, slice, n)
          // Playback starts on a separate device task. The first state can still be idle.
          waitUntil = Date.now() + 15000
          await state()
        })
        table.append(button([label(String(1 + n)), h('strong', { text: name }), label(time(+seconds || 0))], start, 'nami-song'))
      })
      if (!songs.length) table.append(el('svc-empty', t('empty')))
      tracks.replaceChildren(top, table, pager(slice, !!songs.length, n => show(i, n)))
      if (changed) {
        const bytes = await ask('cover', id).catch(() => null)
        if (bytes?.length === 18432 && current()) {
          art.replaceChildren(cover(i, bytes))
          albums.querySelectorAll('.nami-album')[i].firstChild.replaceWith(cover(i, bytes))
        }
      }
    }
    data.forEach(([, title, artist], i) => {
      albums.append(button([cover(i), el('svc-main', h('strong', { text: title }), label(artist))],
        () => run(() => show(i)), 'nami-album'))
    })
    if (!data.length) tracks.replaceChildren(el('svc-empty', t('empty')))
    else await show(0)
  }
  await library(0)
  if (!current()) return
  await state()
  let polling = false
  // The state is asked for while something plays and the window can be seen.
  const timer = setInterval(async () => {
    if (!current()) return clearInterval(timer)
    if (polling || (!playing && Date.now() >= waitUntil) || document.hidden || !seen || panel.inert) return
    polling = true
    try { await state() } catch { playing = false } finally { polling = false }
  }, 4000)
})
