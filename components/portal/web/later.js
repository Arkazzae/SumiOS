// A window whose script and styles come when it first opens, so that the desktop starts without them.
import { h } from './dom.js'
import { t } from './i18n.js'

const styles = new Map()
export function style(name) {
  if (!styles.has(name)) styles.set(name, new Promise((done, fail) => {
    const link = h('link', { rel: 'stylesheet', href: `/${name}.css`, onLoad: done, onError: () => {
      styles.delete(name)
      link.remove()
      fail(Error(name))
    } })
    document.head.append(link)
  }))
  return styles.get(name)
}

export const later = (load, ...sheets) => (body, ctx, arg) => {
  let inst, state, gone = false
  async function start() {
    body.replaceChildren(h('p', { class: 'empty', role: 'status', text: t('loading') }))
    try {
      const [make] = await Promise.all([load(), ...sheets.map(style)])
      if (gone) return
      body.replaceChildren()
      inst = make(body, ctx, arg)
      if (state) inst.active?.(...state)
    } catch (e) {
      if (gone) return
      console.error(e)
      body.replaceChildren(h('p', { class: 'empty', role: 'status' }, t('e_offline'), ' ',
        h('button', { type: 'button', class: 'btn', text: t('prefsReload'), onClick: start })))
    }
  }
  start()
  return {
    open(next) { if (inst) inst.open?.(next); else arg = next },
    active(...now) { state = now; inst?.active?.(...now) },
    dirty: () => inst?.dirty?.(),
    get commands() { return inst?.commands },
    dispose() { gone = true; inst?.dispose?.() },
  }
}
