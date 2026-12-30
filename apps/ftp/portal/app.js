// The FTP window in the Portal: the folders of a server from the app's account. It reads nothing
// on the memory card. To move a file it asks the Portal, which puts the question to the person.
'use strict'

const { t, h, el, icon, label, button, rows, run, panel } = ui
const TEXTS = {
  en: { title: 'File server', get: 'Download to card', put: 'Upload from card', done: 'Transfer complete.',
    help: 'Downloaded files go to /ftp on the card, and uploads come from there. The Portal asks before each transfer.',
    stopped: 'The upload did not finish. The Portal shows below how each file went.',
    exists: 'The file was not downloaded. The name is already taken in /ftp, or the file changed. Refresh the list.',
    blocked: 'You declined twice in a row. Close this window and open it again to move files.',
    b: 'B', kb: 'KB' },
  pl: { title: 'Serwer plików', get: 'Pobierz na kartę', put: 'Wyślij z karty', done: 'Przesyłanie zakończone.',
    help: 'Pobrane pliki trafiają do /ftp na karcie, stamtąd też są wysyłane. Portal pyta przed każdym przesłaniem.',
    stopped: 'Nie wysłano wszystkiego. Portal pokazuje niżej wynik dla każdego pliku.',
    exists: 'Pliku nie pobrano. Taka nazwa już jest w /ftp lub plik się zmienił. Odśwież listę.',
    blocked: 'Dwie odmowy z rzędu. Aby przesyłać pliki, zamknij to okno i otwórz je ponownie.',
    b: 'B', kb: 'KB' },
  ru: { title: 'Файловый сервер', get: 'Скачать на карту', put: 'Отправить с карты', done: 'Передача завершена.',
    help: 'Скачанные файлы попадают в /ftp на карте, оттуда же файлы и отправляются. Портал спрашивает перед каждой передачей.',
    stopped: 'Отправлено не всё. Портал ниже показывает итог по каждому файлу.',
    exists: 'Файл не скачан. Такое имя уже есть в /ftp, или файл изменился. Обновите список.',
    blocked: 'Два отказа подряд. Чтобы передавать файлы, закройте это окно и откройте его снова.',
    b: 'Б', kb: 'КБ' },
  es: { title: 'Servidor de archivos', get: 'Descargar a la tarjeta', put: 'Subir desde la tarjeta', done: 'Transferencia terminada.',
    help: 'Los archivos descargados se guardan en /ftp, en la tarjeta, y los que subes salen de ahí. El Portal pregunta antes de cada transferencia.',
    stopped: 'No se ha subido todo. El Portal muestra abajo el resultado de cada archivo.',
    exists: 'El archivo no se ha descargado. Ya hay uno con ese nombre en /ftp, o el archivo ha cambiado. Actualiza la lista.',
    blocked: 'Has dicho que no dos veces seguidas. Para transferir archivos, cierra esta ventana y vuelve a abrirla.', b: 'B', kb: 'KB' },
  fr: { title: 'Serveur de fichiers', get: 'Télécharger sur la carte', put: 'Envoyer depuis la carte', done: 'Transfert terminé.',
    help: 'Les fichiers téléchargés vont dans /ftp sur la carte, et les envois partent de là. Le portail demande confirmation avant chaque transfert.',
    stopped: 'L’envoi n’est pas allé au bout. Le portail indique ci-dessous le résultat pour chaque fichier.',
    exists: 'Le fichier n’a pas été téléchargé. Ce nom existe déjà dans /ftp, ou le fichier a changé. Actualisez la liste.',
    blocked: 'Vous avez refusé deux fois de suite. Pour transférer des fichiers, fermez cette fenêtre et rouvrez-la.', b: 'o', kb: 'Ko' },
  de: { title: 'Dateiserver', get: 'Auf Karte laden', put: 'Von Karte hochladen', done: 'Übertragung abgeschlossen.',
    help: 'Downloads landen unter /ftp auf der Karte. Von dort lädst du auch Dateien hoch. Das Portal fragt vor jeder Übertragung nach.',
    stopped: 'Upload unterbrochen. Unten siehst du den Status jeder Datei.',
    exists: 'Download abgebrochen. Der Name ist in /ftp schon vergeben oder die Datei wurde geändert. Aktualisiere die Liste.',
    blocked: 'Du hast zweimal hintereinander abgelehnt. Schließe dieses Fenster und öffne es erneut, um Dateien zu übertragen.', b: 'B', kb: 'KB' },
}
const FOLDER = 'M1.5 4.5v8a1 1 0 0 0 1 1h11a1 1 0 0 0 1-1v-7a1 1 0 0 0-1-1H8L6.5 3h-4a1 1 0 0 0-1 1z'
const FILE = 'M4 1.5h5.5L12.5 5v9.5h-9V2zM9 2v3.5h3.5'
const size = n => n < 1024 ? n + ' ' + t('b') : Math.ceil(n / 1024) + ' ' + t('kb')

// A row is: name, dir or file, bytes.
ui.start(TEXTS, async () => {
  if (!await ui.profile()) return t('setup')
  const profile = ui.index
  let path = []

  // Moves files after the Portal's own question, then lists the folder again.
  const move = (call, file) => run(async () => {
    try {
      if (await sumi[call]({ profile, folder: path.join('/'), ...file }) !== 'done') return
    } catch (e) {
      if (e.word === 'blocked') return t('blocked')
      if (call === 'receive' && e.code === -8) return t('exists')
      // Some of the files may be there, so the folder is listed again.
      if (call === 'receive' || e.word !== 'failed' || e.code === -2) throw e
      await show(path)
      return t('stopped')
    }
    await show(path)
    return t('done')
  })

  async function show(parts) {
    const data = rows(await sumi.service('list', profile + '\n' + parts.join('/')))
    path = parts
    const back = ui.tool('back', t('back'), () => run(() => show(path.slice(0, -1))))
    back.disabled = !path.length
    panel.replaceChildren(
      el('ftp-bar', back, label('/' + path.join('/')), button(t('put'), () => move('send'), 'primary')),
      el('ftp-list', ...data.map(([name, type, bytes]) => {
        const dir = type === 'dir'
        const row = button([icon(dir ? FOLDER : FILE, { size: 20 }), label(name), label(dir ? '' : size(+bytes)), label(dir ? '›' : '↓')],
          dir ? () => run(() => show([...path, name])) : () => move('receive', { name, size: +bytes }), 'ftp-item')
        row.title = dir ? name : t('get') + ' · ' + name
        return row
      }), data.length ? null : el('svc-empty', t('empty'))),
      h('p', { class: 'ftp-help', text: t('help') }))
  }
  await show(path)
})
