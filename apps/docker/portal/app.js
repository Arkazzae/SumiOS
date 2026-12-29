// The Docker window in the Portal: the containers of a host from the app's account, their logs and
// their controls. The device talks to the engine, and only an account that allows controls has them.
'use strict'

const { t, h, el, label, button, rows, run, panel } = ui
const TEXTS = {
  en: { title: 'Containers', hint: 'Select Logs to read recent entries.', logs: 'Logs', start: 'Start', stop: 'Stop', restart: 'Restart',
    ask: '{action} “{name}”?', running: 'Running', exited: 'Exited', paused: 'Paused', created: 'Created', restarting: 'Restarting' },
  pl: { title: 'Kontenery', hint: 'Wybierz Logi, aby odczytać ostatnie wpisy.', logs: 'Logi', start: 'Uruchom', stop: 'Zatrzymaj', restart: 'Uruchom ponownie',
    ask: '{action} „{name}”?', running: 'Działa', exited: 'Zatrzymany', paused: 'Wstrzymany', created: 'Utworzony', restarting: 'Uruchamia się' },
  ru: { title: 'Контейнеры', hint: 'Нажмите «Журнал», чтобы увидеть последние записи.', logs: 'Журнал', start: 'Запустить', stop: 'Остановить', restart: 'Перезапустить',
    ask: '{action} «{name}»?', running: 'Работает', exited: 'Остановлен', paused: 'На паузе', created: 'Создан', restarting: 'Запускается' },
  es: { title: 'Contenedores', hint: 'Elige Registros para ver las últimas entradas.', logs: 'Registros', start: 'Iniciar', stop: 'Detener',
    restart: 'Reiniciar', ask: '¿{action} «{name}»?', running: 'En marcha', exited: 'Detenido', paused: 'En pausa', created: 'Creado',
    restarting: 'Reiniciando' },
  fr: { title: 'Conteneurs', hint: 'Choisissez Journal pour lire les dernières entrées.', logs: 'Journal', start: 'Démarrer', stop: 'Arrêter',
    restart: 'Redémarrer', ask: '{action} « {name} » ?', running: 'En marche', exited: 'Arrêté', paused: 'En pause', created: 'Créé',
    restarting: 'Redémarrage' },
  de: { title: 'Container', hint: 'Wähle Logs für die neuesten Einträge.', logs: 'Logs', start: 'Starten', stop: 'Stoppen', restart: 'Neu starten',
    ask: '„{name}“: {action}?', running: 'Läuft', exited: 'Beendet', paused: 'Pausiert', created: 'Erstellt', restarting: 'Neustart' },
}
const STATES = ['running', 'exited', 'paused', 'created', 'restarting']

// A container is: id, name, state, image.
ui.start(TEXTS, async () => {
  if (!await ui.profile()) return t('setup')
  const ask = (action, arg = '') => sumi.service(action, ui.index + '\n' + arg)
  const items = el('svc-list'), detail = el('container-detail')
  panel.append(el('svc-columns', items, detail))

  async function refresh(selected) {
    const data = rows(await ask('list'))
    function show(row) {
      const [key, name, state, image] = row
      for (const [i, b] of [...items.children].entries()) b.setAttribute('aria-pressed', String(row === data[i]))
      const log = h('pre', { class: 'container-log', text: t('hint') })
      const logs = () => run(async () => {
        log.textContent = await ask('logs', key) || t('empty')
        log.scrollTop = log.scrollHeight
      })
      const control = kind => button(t(kind), async () => {
        if (!await sumi.confirm(t('ask', { action: t(kind), name }), { ok: t(kind) })) return
        run(async () => {
          await ask(kind, key)
          await refresh(key)
        })
      })
      detail.replaceChildren(h('h2', { text: name }), label(image, 'svc-byline'),
        el('svc-actions', button(t('logs'), logs, 'primary'), control(state === 'running' ? 'stop' : 'start'), control('restart')), log)
    }
    items.replaceChildren(...data.map(row => {
      const [, name, state, image] = row
      return button([el('svc-main', h('strong', { text: name }), label(image)),
        label(STATES.includes(state) ? t(state) : state, state === 'running' ? 'running' : 'svc-date')], () => show(row), 'container')
    }))
    if (data.length) show(data.find(row => row[0] === selected) || data[0])
    else detail.replaceChildren(el('svc-empty', t('empty')))
  }
  await refresh()
})
