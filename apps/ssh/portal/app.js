// The SSH window in the Portal: one command at a time on a host from the app's account. The device
// makes the connection and checks the host's key, so neither the password nor the key is here.
'use strict'

const { t, h, el, label, button, panel } = ui
const TEXTS = {
  en: { title: 'Host', command: 'Server command', run: 'Run', clear: 'Clear', once: 'Each command runs in a separate SSH session.' },
  pl: { title: 'Host', command: 'Polecenie na serwerze', run: 'Wykonaj', clear: 'Wyczyść', once: 'Każde polecenie uruchamia się w osobnej sesji SSH.' },
  ru: { title: 'Хост', command: 'Команда на сервере', run: 'Выполнить', clear: 'Очистить', once: 'Каждая команда выполняется в отдельном сеансе SSH.' },
  es: { title: 'Host', command: 'Comando para el servidor', run: 'Ejecutar', clear: 'Borrar',
    once: 'Cada comando se ejecuta en una sesión SSH distinta.' },
  fr: { title: 'Hôte', command: 'Commande sur le serveur', run: 'Exécuter', clear: 'Effacer',
    once: 'Chaque commande s’exécute dans sa propre session SSH.' },
  de: { title: 'Host', command: 'Serverbefehl', run: 'Ausführen', clear: 'Leeren', once: 'Jeder Befehl läuft in einer eigenen SSH-Sitzung.' },
}

// A host is: profile name, address.
ui.start(TEXTS, async () => {
  const host = await ui.profile()
  if (!host) return t('setup')
  const index = ui.index
  const output = h('div', { class: 'ssh-output', role: 'log' })
  const cmd = h('input', { name: 'command', maxlength: 512, required: true, spellcheck: false, autocomplete: 'off',
    placeholder: t('command'), 'aria-label': t('command') })
  function execute() {
    const line = cmd.value.trim()
    if (!line) return
    ui.run(async () => {
      output.append(el('ssh-line', label(host[0] + ' $ '), label(line)))
      cmd.value = ''
      try {
        output.append(h('pre', { text: await sumi.service('exec', index + '\n' + line) }))
        while (output.childElementCount > 80) output.firstElementChild.remove()
      } finally {
        output.scrollTop = output.scrollHeight
        setTimeout(() => cmd.focus())
      }
    })
  }
  panel.append(el('svc-labelbar', label(host[1] || host[0]), button(t('clear'), () => output.replaceChildren())), output,
    ui.form('ssh-cmd', execute, t('run'), run => [label('$'), cmd, run]), el('ssh-once', t('once')))
})
