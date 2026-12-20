import { h, icon, PATHS } from './dom.js'
import { list } from './api.js'
import { t } from './i18n.js'
import { el, label, button, rows, tool } from './service.js'

const confirm = (action, name) => window.confirm(t('netConfirm', { action, name }))

export async function showHost(ui) {
  const { id, panel, send, hosts, index, run, ctx } = ui
  const ask = (action, arg = '') => send(action, index + '\n' + arg)
  if (id === 'ssh') {
    const output = h('div', { class: 'ssh-output', role: 'log' })
    const cmd = h('input', { name: 'command', maxlength: 512, required: true, spellcheck: false, autocomplete: 'off',
      placeholder: t('netCommand'), 'aria-label': t('netCommand') })
    const name = hosts[index][0]
    const form = h('form', { class: 'ssh-cmd', onSubmit(e) {
      e.preventDefault()
      const line = cmd.value.trim()
      if (!line) return
      run(async () => {
        output.append(el('ssh-line', label(name + ' $ '), label(line)))
        cmd.value = ''
        try {
          const result = await ask('exec', line)
          output.append(h('pre', { text: result }))
          while (output.childElementCount > 80) output.firstElementChild.remove()
        } finally {
          output.scrollTop = output.scrollHeight
          setTimeout(() => cmd.focus())
        }
      })
    } }, label('$'), cmd, h('button', { type: 'submit', class: 'primary', text: t('netRun') }))
    const clear = button(t('netClear'), () => output.replaceChildren())
    panel.append(el('svc-labelbar', label(hosts[index][1] || name), clear),
      output, form, el('svc-help', t('netExecOnce')))
    return
  }
  if (id === 'docker') {
    const items = el('svc-list'), detail = el('container-detail')
    panel.append(el('svc-columns', items, detail))
    async function refresh(selected) {
      const data = rows(await ask('list'))
      items.replaceChildren()
      const show = row => {
        const [key, name, state, image] = row
        for (const [i, b] of [...items.children].entries()) b.setAttribute('aria-pressed', String(row === data[i]))
        const log = h('pre', { class: 'container-log', text: t('netLogHint') })
        const action = kind => button(t('net_' + kind), () => run(async () => {
          if (kind === 'logs') {
            log.textContent = await ask('logs', key) || t('netEmpty')
            log.scrollTop = log.scrollHeight
          } else if (confirm(t('net_' + kind), name)) {
            await ask(kind, key)
            await refresh(key)
          }
        }), kind === 'logs' ? 'primary' : '')
        detail.replaceChildren(h('h2', { text: name }), label(image, 'svc-byline'),
          el('svc-actions', action('logs'), action(state === 'running' ? 'stop' : 'start'), action('restart')), log)
      }
      for (const row of data) {
        const [, name, state, image] = row
        const title = ['running', 'exited', 'paused', 'created', 'restarting'].includes(state) ? t('net_' + state) : state
        items.append(button([el('svc-main', h('strong', { text: name }), label(image)),
          label(title, state === 'running' ? 'running' : 'svc-date')], () => show(row), 'svc-container'))
      }
      if (data.length) show(data.find(row => row[0] === selected) || data[0])
      else detail.replaceChildren(el('svc-empty', t('netEmpty')))
    }
    await refresh()
    return
  }

  let path = []
  const remote = el('ftp-side'), card = el('ftp-side')
  panel.append(el('ftp-pair', remote, card))
  function entry(name, isDir, size, local) {
    const pathIcon = icon(isDir ? PATHS.folder : PATHS.file, { box: 256, size: 23, fill: true })
    const action = t(local ? 'netUpload' : 'netDownload')
    const pick = () => run(async () => {
      if (isDir) return refresh([...path, name])
      if (!confirm(action, name)) return
      await ask(local ? 'put' : 'get', [...path, name].join('/') + '\n' + size)
      await refresh(path)
      return t('netDone')
    })
    const b = button([pathIcon, label(name), label(isDir ? '›' : Math.ceil(size / 1024) + ' KB'),
      isDir ? null : label(local ? '←' : '→')], pick, 'ftp-item')
    b.title = isDir ? name : action + ' · ' + name
    return b
  }
  async function refresh(parts) {
    const data = rows(await ask('list', parts.join('/')))
    const files = await list('/ftp').catch(e => {
      if (e.word === 'missing' || e.status === 404) return { entries: [] }
      throw e
    })
    path = parts
    const back = tool('back', t('netBack'), () => run(() => refresh(path.slice(0, -1))))
    back.disabled = !path.length
    remote.replaceChildren(el('svc-labelbar', back, label(hosts[index][0] + ' /' + path.join('/'))),
      ...data.map(([name, type, size]) => entry(name, type === 'dir', +size, false)))
    card.replaceChildren(el('svc-labelbar', label('microSD /ftp'), button(t('files'), () => ctx.openApp('files', '/ftp'))),
      ...files.entries.filter(f => !f.dir && !f.name.startsWith('.')).map(f => entry(f.name, false, f.size, true)))
    if (!data.length) remote.append(el('svc-empty', t('netEmpty')))
    if (card.childElementCount === 1) card.append(el('svc-empty', t('netFtpHelp')))
  }
  await refresh(path)
}
