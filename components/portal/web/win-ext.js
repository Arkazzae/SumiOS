// A window an app brought: its page in a sandboxed frame, served by the device from the app's
// extension file, and the Portal's own account form for the app. The page reaches the device
// only through the checks in ext-bridge.js.
import { h, icon } from './dom.js'
import { makeBridge } from './ext-bridge.js'
import { makeFolder } from './ext-folder.js'
import { language, t } from './i18n.js'
import { el, call, accountForm } from './service.js'

export function makeExtension(id, declared) {
  return (body, ctx, first) => {
    const root = el('ext')
    body.append(root)
    let live = true, edited = false, unsaved = false, frame = null, bridge = null
    const alive = () => live
    const send = (action, arg, binary) => call(id, action, arg, alive, binary)

    // For the life of the window, so that a refusal still counts after its page is loaded again.
    const files = declared.folder && makeFolder(declared.folder, root, send)
    const discard = () => !(edited || unsaved) || window.confirm(t('keyDiscard'))

    function showFrame() {
      files?.stop()
      bridge?.dispose()
      edited = unsaved = false
      frame = h('iframe', { class: 'ext-frame', title: t(id), src: `/x/${id}/index.html`,
        sandbox: 'allow-scripts', referrerpolicy: 'no-referrer', allow: '' })
      const own = frame
      bridge = makeBridge({ id, declared, frame: () => own.contentWindow, send,
        account: () => { if (discard()) showAccount() }, unsaved: on => { unsaved = on },
        transfer: asked => files.transfer(asked, () => live && frame === own), hello: () => ({ language: language() }) })
      // A page that goes somewhere else loses the bridge: only the app's own page gets answers.
      let loads = 0
      frame.addEventListener('load', () => {
        if (++loads > 1 && frame === own) failed(t('netFailure'))
      })
      root.replaceChildren(frame)
    }
    function failed(text) {
      files?.stop()
      bridge?.dispose()
      unsaved = false
      bridge = frame = null
      root.replaceChildren(el('svc', el('svc-guide', h('h2', { text: t('netConnectError') }), h('p', { text }),
        el('svc-actions', h('button', { type: 'button', class: 'primary', text: t('netRetry'), onClick: showFrame })))))
    }

    async function showAccount() {
      files?.stop()
      bridge?.dispose()
      edited = unsaved = false
      bridge = frame = null
      const panel = el('svc-panel'), status = h('div', { class: 'svc-status', role: 'status' })
      const view = el('svc svc-ext', el('svc-top', el('svc-context', el('svc-name', t('netAccount'))),
        h('button', { type: 'button', class: 'svc-tool', title: t('netBack'), 'aria-label': t('netBack'),
          onClick: () => { if (discard()) showFrame() } }, icon('M10 3L5 8l5 5', { size: 18 }))), panel, status)
      root.replaceChildren(view)
      const say = s => { status.textContent = s }
      say(t('loading') + '…')
      let source
      try {
        source = await send('settings')
      } catch (e) {
        if (!live) return
        say('')
        if (e.word === 'https')
          panel.append(el('svc-guide', h('h2', { text: t('netHttps') }), h('p', { text: t('netTlsSteps') }),
            h('code', { text: 'https://' + location.hostname })))
        else panel.append(el('svc-guide', h('h2', { text: t('netConnectError') }), h('p', { text: t('netFailure') })))
        return
      }
      say('')
      const form = accountForm(id, source, async ini => {
        if (new TextEncoder().encode(ini).length >= 4096) return say(t('netLimit'))
        view.inert = true
        say(t('loading') + '…')
        try {
          await send('save', ini)
          showFrame()
        } catch (e) {
          if (live) say(t(e.body?.code === -4 ? 'netDenied' : 'netFailure'))
        } finally {
          view.inert = false
        }
      }, () => {
        edited = false
        if (!source) ctx.close()
        else showFrame()
      })
      for (const kind of ['input', 'change']) form.addEventListener(kind, () => { edited = true })
      form.addEventListener('click', e => { if (e.target.closest('.remove,.svc-add')) edited = true })
      panel.append(form)
    }

    // A click inside the frame stays in the frame, so its focus raises the window instead.
    const focused = () => {
      if (frame && document.activeElement === frame)
        body.dispatchEvent(new PointerEvent('pointerdown', { bubbles: true }))
    }
    const listener = e => { bridge?.handle(e) }
    window.addEventListener('message', listener)
    window.addEventListener('blur', focused)
    const open = arg => {
      if (!discard()) return
      if (arg === 'settings' && declared.account !== undefined) showAccount()
      else showFrame()
    }
    open(first)
    return {
      open, dirty: () => edited || unsaved, commands: { prefsReload: () => open() },
      dispose() {
        live = false
        files?.stop()
        bridge?.dispose()
        window.removeEventListener('message', listener)
        window.removeEventListener('blur', focused)
        root.replaceChildren()
      },
    }
  }
}
