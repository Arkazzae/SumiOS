// The parts app windows in the Portal share, as window.ui: elements, the bar at the top, one task
// at a time, errors in words, the profile menu and a list with a reader. A window that wants them
// loads sumi.js, ui.js and ui.css, in that order; the build adds the files its index.html names.
//
//   const { t, el, label, button, panel } = ui
//   ui.start({ en: { title: 'Host' }, pl: { title: 'Host' } }, async () => {
//     if (!await ui.profile()) return
//     panel.append(label(await sumi.service('list', String(ui.index))))
//   })
(() => {
  'use strict'
  const COMMON = {
    en: {
      reload: 'Refresh', account: 'Account settings', loading: 'Loading', back: 'Back', retry: 'Try again',
      profile: 'Active profile', setup: 'Complete a profile to connect.', connect: 'Could not connect',
      search: 'Search this list', empty: 'No results', noText: 'No text preview available.',
      failure: 'The operation failed. Check your account, card and connection.',
      offline: 'Check the Cardputer’s Wi-Fi connection.',
      denied: 'Access denied. Check the profile and permissions.',
      limit: 'Too much data. Shorten the text or reduce the number of profiles.',
      busy: 'Cardputer is finishing another task. Try again shortly.',
      changed: 'The data changed. Refresh the list and check your selection.',
      discard: 'Discard unsaved changes?',
    },
    pl: {
      reload: 'Odśwież', account: 'Ustawienia konta', loading: 'Wczytywanie', back: 'Wróć', retry: 'Spróbuj ponownie',
      profile: 'Aktywny profil', setup: 'Uzupełnij profil, aby nawiązać połączenie.', connect: 'Nie udało się połączyć',
      search: 'Szukaj na liście', empty: 'Brak wyników', noText: 'Brak podglądu tekstu.',
      failure: 'Nie udało się wykonać operacji. Sprawdź konto, kartę i połączenie.',
      offline: 'Sprawdź połączenie Wi-Fi Cardputera.',
      denied: 'Odmowa dostępu. Sprawdź dane i uprawnienia profilu.',
      limit: 'Dane są za duże. Skróć tekst lub zmniejsz liczbę profili.',
      busy: 'Cardputer kończy inne zadanie. Spróbuj ponownie za chwilę.',
      changed: 'Dane uległy zmianie. Odśwież listę i sprawdź wybór.',
      discard: 'Odrzucić niezapisane zmiany?',
    },
    ru: {
      reload: 'Обновить', account: 'Настройки аккаунта', loading: 'Загрузка', back: 'Назад', retry: 'Повторить',
      profile: 'Активный профиль', setup: 'Заполните профиль, чтобы подключиться.', connect: 'Не удалось подключиться',
      search: 'Поиск в списке', empty: 'Ничего не найдено', noText: 'Нет текста для просмотра.',
      failure: 'Операция не удалась. Проверьте аккаунт, карту и соединение.',
      offline: 'Проверьте подключение Cardputer к Wi-Fi.',
      denied: 'Доступ запрещён. Проверьте данные и разрешения профиля.',
      limit: 'Слишком много данных. Сократите текст или число профилей.',
      busy: 'Cardputer заканчивает другую задачу. Повторите чуть позже.',
      changed: 'Данные изменились. Обновите список и проверьте выбор.',
      discard: 'Отменить несохранённые изменения?',
    },
    es: {
      reload: 'Actualizar', account: 'Ajustes de la cuenta', loading: 'Cargando', back: 'Volver',
      retry: 'Reintentar', profile: 'Perfil activo', setup: 'Completa un perfil para conectarte.',
      connect: 'No se pudo conectar', search: 'Buscar en la lista', empty: 'Sin resultados',
      noText: 'No hay vista previa del texto.',
      failure: 'No se pudo completar la operación. Revisa la cuenta, la tarjeta y la conexión.',
      offline: 'Revisa la conexión Wi-Fi del Cardputer.',
      denied: 'Acceso denegado. Revisa los datos y los permisos del perfil.',
      limit: 'Demasiados datos. Acorta el texto o reduce el número de perfiles.',
      busy: 'El Cardputer está terminando otra tarea. Reinténtalo en un momento.',
      changed: 'Los datos han cambiado. Actualiza la lista y revisa la selección.',
      discard: '¿Descartar los cambios sin guardar?',
    },
    fr: {
      reload: 'Actualiser', account: 'Réglages du compte', loading: 'Chargement', back: 'Retour',
      retry: 'Réessayer', profile: 'Profil actif', setup: 'Remplissez un profil pour vous connecter.',
      connect: 'Connexion impossible', search: 'Rechercher dans la liste', empty: 'Aucun résultat',
      noText: 'Aucun aperçu du texte.',
      failure: 'L’opération a échoué. Vérifiez le compte, la carte et la connexion.',
      offline: 'Vérifiez la connexion Wi-Fi du Cardputer.',
      denied: 'Accès refusé. Vérifiez le profil et ses autorisations.',
      limit: 'Trop de données. Raccourcissez le texte ou réduisez le nombre de profils.',
      busy: 'Le Cardputer termine une autre tâche. Réessayez dans un instant.',
      changed: 'Les données ont changé. Actualisez la liste et vérifiez votre choix.',
      discard: 'Abandonner les modifications non enregistrées ?',
    },
    de: {
      reload: 'Aktualisieren', account: 'Kontoeinstellungen', loading: 'Lade', back: 'Zurück',
      retry: 'Erneut versuchen', profile: 'Aktives Profil',
      setup: 'Vervollständige ein Profil, um dich zu verbinden.', connect: 'Verbindung fehlgeschlagen',
      search: 'Liste durchsuchen', empty: 'Keine Treffer', noText: 'Keine Textvorschau verfügbar.',
      failure: 'Vorgang fehlgeschlagen. Prüfe Konto, Karte und Verbindung.',
      offline: 'Prüfe die WLAN-Verbindung des Cardputers.',
      denied: 'Zugriff verweigert. Prüfe Profil und Berechtigungen.',
      limit: 'Zu viele Daten. Kürze den Text oder verwende weniger Profile.',
      busy: 'Der Cardputer ist noch beschäftigt. Versuche es gleich erneut.',
      changed: 'Daten geändert. Aktualisiere die Liste und prüfe deine Auswahl.',
      discard: 'Ungespeicherte Änderungen verwerfen?',
    },
  }
  let texts = COMMON.en
  const t = (key, vars = {}) => (texts[key] ?? key).replace(/\{(\w+)\}/g, (_, k) => vars[k] ?? '')
  // As fold() of the Portal's i18n.js.
  const fold = s => s.toLowerCase().replaceAll('ł', 'l').normalize('NFD')
    .replace(/(и\u0306)|\p{M}/gu, '$1').normalize('NFC')
  const rows = s => s ? s.replace(/\n$/, '').split('\n').map(line => line.split('\t')) : []

  // Elements are built here, so no text from the device goes through innerHTML.
  function h(tag, props = {}, ...children) {
    const node = document.createElement(tag)
    for (const [k, v] of Object.entries(props)) {
      if (v === undefined || v === null || v === false) continue
      if (k.startsWith('on')) node.addEventListener(k.slice(2).toLowerCase(), v)
      else if (k === 'class') node.className = v
      else if (k === 'text') node.textContent = v
      else if (k in node && typeof v !== 'string') node[k] = v
      else node.setAttribute(k, v === true ? '' : v)
    }
    for (const c of children.flat()) if (c !== null && c !== undefined && c !== false) node.append(c)
    return node
  }
  // A path on a 16 x 16 grid, drawn as a line or, with `fill`, as a shape.
  function icon(d, { size = 16, fill = false } = {}) {
    const ns = 'http://www.w3.org/2000/svg'
    const svg = document.createElementNS(ns, 'svg'), path = document.createElementNS(ns, 'path')
    const set = (node, all) => { for (const [k, v] of Object.entries(all)) node.setAttribute(k, v) }
    set(svg, { width: size, height: size, viewBox: '0 0 16 16', 'aria-hidden': 'true' })
    set(path, fill ? { d, fill: 'currentColor' } : { d, fill: 'none', stroke: 'currentColor', 'stroke-width': 1.6,
      'stroke-linecap': 'round', 'stroke-linejoin': 'round' })
    svg.append(path)
    return svg
  }
  const el = (cls, ...kids) => h('div', { class: cls }, ...kids)
  const label = (text, cls = '') => h('span', { class: cls, text })
  const button = (text, act, cls = '') => h('button', { type: 'button', class: cls, onClick: act }, text)
  // The sandbox lets no form be submitted, not even to its own script. So the button and Enter in
  // a one-line field check the fields and call `act`.
  function form(cls, act, submit, kids) {
    const go = () => { if (node.reportValidity()) act() }
    const node = h('form', { class: cls, onKeydown(e) {
      if (e.key !== 'Enter' || e.isComposing || e.target.tagName !== 'INPUT') return
      e.preventDefault()
      go()
    } }, ...kids(button(submit, go, 'primary')))
    return node
  }
  const PATHS = {
    reload: 'M13.5 6A5.7 5.7 0 1 0 13 11M13.5 2v4h-4',
    account: 'M3 14v-1a5 4 0 0 1 10 0v1M11 5a3 3 0 1 1-6 0 3 3 0 0 1 6 0',
    back: 'M10 3L5 8l5 5', next: 'M6 3l5 5-5 5', search: 'M11 11l3 3M12 7a5 5 0 1 1-10 0 5 5 0 0 1 10 0',
  }
  const tool = (key, title, act) => h('button', { type: 'button', class: 'svc-tool', title, 'aria-label': title, onClick: act },
    icon(PATHS[key], { size: 18 }))

  const panel = el('svc-panel'), head = el('svc-context'), bar = el('svc-top', head)
  const status = h('div', { class: 'svc-status', role: 'status' })
  const root = el('svc', bar, panel, status)
  let busy = false, unsaved = false, index = 0, view = 0, home = async () => {}
  const say = s => { status.textContent = s }

  // Says whether leaving the view would lose something typed. The Portal asks before it closes the
  // window, and `leave` before anything here goes on: true when it may.
  function edited(on) {
    if (on !== unsaved) sumi.unsaved(unsaved = on)
  }
  async function leave() {
    if (unsaved && !await sumi.confirm(t('discard'))) return false
    edited(false)
    return true
  }

  // Empties the window for a new view. A task that finds the view changed drops its answer.
  function clear() {
    view++
    edited(false)
    head.replaceChildren(el('svc-name', t('title')))
    panel.replaceChildren()
    panel.scrollTop = 0
    root.classList.remove('detail')
  }

  // One task at a time. What it returns, or what went wrong, stands in the line at the bottom.
  async function run(task) {
    if (busy) return
    busy = true
    root.setAttribute('aria-busy', 'true')
    panel.inert = bar.inert = true
    say(t('loading') + '…')
    try {
      say((await task()) ?? '')
    } catch (e) {
      if (e.code === -2) {
        say(t('setup'))
        sumi.account()
      } else {
        const word = ({ '-3': 'offline', '-4': 'denied', '-6': 'limit', '-7': 'busy', '-8': 'changed' })[e.code]
        const message = t(e.word === 'too-large' ? 'limit' : word || 'failure')
        if (!panel.childElementCount) {
          panel.append(el('svc-guide', h('h2', { text: t('connect') }), h('p', { text: message }),
            el('svc-actions', button(t('account'), () => sumi.account()), button(t('retry'), open, 'primary'))))
          say('')
        } else say(message)
      }
    } finally {
      panel.inert = bar.inert = busy = false
      root.removeAttribute('aria-busy')
    }
  }
  const open = () => run(async () => {
    clear()
    return home()
  })

  const reload = async () => { if (await leave()) open() }

  // The profiles of the account, as the service lists them, with a menu in the bar. Gives the row
  // of the active one, whose number is ui.index, or null after opening the account form.
  async function profile(action = 'hosts', column = 0) {
    const all = rows(await sumi.service(action))
    if (!all.length) {
      sumi.account()
      return null
    }
    if (index >= all.length) index = 0
    head.append(h('select', { 'aria-label': t('profile'), async onChange(e) {
      const picked = +e.target.value
      e.target.value = index
      if (!await leave()) return
      index = picked
      open()
    } },
      all.map((r, i) => h('option', { value: i, selected: i === index, text: r[column] }))))
    return all[index]
  }

  // A list with filters, a search and a reader beside it. `tabs` are [name, value]; `has(item,
  // value)` says whether an item is under a filter; `entry(item)` gives what its row shows;
  // `open(item)` reads it and calls `detail`.
  function reader({ items, tabs, has, entry, open: read, dress = () => {} }) {
    const list = el('svc-list'), article = h('article', { class: 'svc-article' }), filters = el('svc-tabs')
    const search = h('input', { type: 'search', placeholder: t('search'), 'aria-label': t('search'), onInput: draw })
    head.append(h('label', { class: 'svc-search' }, icon(PATHS.search), search))
    panel.append(filters, el('svc-columns', list, article))
    let filter = '', selected = null
    for (const [name, value] of tabs) {
      const b = button(name, () => { filter = value; draw() })
      b.dataset.filter = value
      filters.append(b)
    }
    async function back() {
      if (!await leave()) return
      root.classList.remove('detail')
      selected = null
      article.replaceChildren()
      draw()
    }
    // Shows `kids` beside the list, under a bar with the way back and `actions`.
    function detail(item, actions, ...kids) {
      selected = item
      root.classList.add('detail')
      article.replaceChildren(el('svc-articlebar', tool('back', t('back'), back), ...actions), ...kids)
      article.scrollTop = 0
      draw()
    }
    function draw() {
      for (const b of filters.querySelectorAll('[data-filter]')) b.setAttribute('aria-pressed', String(b.dataset.filter === filter))
      const query = fold(search.value)
      const matching = items.filter(r => (!filter || has(r, filter)) && fold(r.join(' ')).includes(query))
      list.replaceChildren(...matching.map(r => {
        const row = el('svc-row', button(entry(r), async () => { if (await leave()) run(() => read(r)) }, 'svc-entry'))
        row.classList.toggle('selected', selected === r)
        dress(row, r)
        return row
      }))
      if (!matching.length) list.append(el('svc-empty', t('empty')))
    }
    draw()
    return { detail, back, draw, filters }
  }

  // Shows the window once the Portal has said its language, then runs `first` for its view.
  // Refresh and another profile run it again.
  async function start(own, first) {
    home = first
    const { language } = await sumi.ready()
    const lang = own[language] ? language : 'en'
    texts = { ...COMMON.en, ...own.en, ...COMMON[lang], ...own[lang] }
    document.documentElement.lang = lang
    bar.append(tool('reload', t('reload'), reload), tool('account', t('account'), () => sumi.account()))
    document.body.append(root)
    await open()
  }

  window.ui = Object.freeze({ t, h, icon, el, label, button, form, tool, rows, fold, panel, head, root, say, run, clear,
    open, profile, reader, start, edited, leave, get index() { return index }, get view() { return view } })
})()
