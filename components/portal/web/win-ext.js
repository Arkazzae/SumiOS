// A window an app brought: its page in a sandboxed frame, served by the device from the app's
// extension file, and the Portal's own account form for the app. The page reaches the device
// only through the checks in ext-bridge.js.
import { h, icon } from './dom.js'
import { makeBridge } from './ext-bridge.js'
import { makeFolder } from './ext-folder.js'
import { EN, errorText, language, t } from './i18n.js'
import { el, call } from './service.js'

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

    function showAccount() {
      files?.stop()
      bridge?.dispose()
      edited = unsaved = false
      bridge = frame = null
      const status = h('p', { class: 'account-status', role: 'status' }), form = h('div', { class: 'account-form' },
        h('div', { class: 'account-head' }, h('button', { type: 'button', class: 'ib', title: t('netBack'), 'aria-label': t('netBack'),
          onClick: () => { if (discard()) showFrame() } }, icon('M10 3L5 8l5 5', { size: 18 })), h('h2', { text: t(id) })))
      const view = h('div', { class: 'account-panel' }, status, form)
      root.replaceChildren(view)
      let forms = null // The form's code comes when it is first opened.
      async function run(task) {
        if (view.inert) return
        view.inert = true
        status.dataset.error = false
        status.textContent = t('loading') + '…'
        try {
          await task()
          status.textContent = ''
        } catch (e) {
          if (!live) return
          status.dataset.error = true
          status.textContent = forms ? forms.failText(e) : errorText(e)
        } finally { view.inert = false }
      }
      run(async () => {
        forms = await import('./account-form.js')
        const { account, examples } = declared, own = 'accHelp_' + id
        const fields = await forms.serviceForm({ id, account, examples, help: t(own in EN ? own : 'net_' + id) }, send, { run, done: showFrame,
          cancel(sure) {
            if (sure !== true && !discard()) return
            edited = false
            if (!fields.kept()) ctx.close()
            else showFrame()
          } })
        for (const kind of ['input', 'change']) fields.addEventListener(kind, () => { edited = true })
        form.append(fields)
      })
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
