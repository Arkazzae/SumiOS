import { h, icon, PATHS } from './dom.js'
import { list } from './api.js'
import { t } from './i18n.js'
import { el, label, button, rows, tool } from './service.js'

const confirm = (action, name) => window.confirm(t('netConfirm', { action, name }))

export async function showHost(ui) {
  const { panel, send, hosts, index, run, ctx } = ui
  const ask = (action, arg = '') => send(action, index + '\n' + arg)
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
