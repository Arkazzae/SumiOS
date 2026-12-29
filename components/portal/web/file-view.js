// Files only fetches content for an explicit preview. Card files never become HTML.
import { fileUrl, request } from './api.js'
import { localNow, overWifi } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { errorText, locale, size, t, when } from './i18n.js'

const textFile = /\.(txt|md|log|csv|json|ini|cfg|xml|yaml|yml|css|js|html?|ics)$/i
const imageFile = /\.(bmp|png|jpe?g|webp)$/i
export const join = (folder, name) => (folder === '/' ? '' : folder) + '/' + name
// The vault of Passwords is a file too, which the device gives over the cable only.
export const needsCable = path => overWifi() && /^\/passwords(\/|$)/i.test(path)
export function editorFor(folder, name) {
  if (folder === '/notes' && /\.txt$/i.test(name)) return 'notes'
  if (folder === '/drawings' && /\.bmp$/i.test(name)) return 'paint'
}

export function ordered(entries, key, reverse) {
  const names = new Intl.Collator(locale(), { numeric: true, sensitivity: 'base' })
  return [...entries].sort((a, b) => {
    if (a.dir !== b.dir) return a.dir ? -1 : 1
    const order = key === 'name' ? names.compare(a.name, b.name) : a[key] - b[key]
    return (reverse ? -order : order) || names.compare(a.name, b.name)
  })
}

export function fileIcon(e) {
  if (e.dir) return icon(PATHS.folder, { size: 23, box: 256, fill: true })
  const kind = imageFile.test(e.name) ? 'image' : textFile.test(e.name) ? 'text' : 'other'
  const drawing = kind === 'image' ? 'M1.5 2.5h13v11h-13ZM2 12l4-4 3 3 2-2 3 3M11 5.5h.1'
    : kind === 'text' ? 'M3 1.5h7l3 3v10H3zM6 7h4M6 10h4' : 'M3 1.5h6.5l3.5 3.5v9.5H3zM9 2v4h4'
  return h('span', { class: 'file-symbol ' + kind }, icon(drawing, { size: 20, stroke: 1.3 }))
}

export function makeInspector(openApp, close, select) {
  const panel = h('aside', { class: 'file-info', 'aria-label': t('fileInfo') })
  const dismiss = h('button', { type: 'button', class: 'ib', 'aria-label': t('close'), title: t('close'),
    onClick: close }, icon(PATHS.close, { box: 14, size: 13 }))
  const expand = h('button', { type: 'button', class: 'ib file-expand',
    onClick: () => resize(!panel.classList.contains('expanded')) })
  function resize(on) {
    panel.classList.toggle('expanded', on)
    expand.title = t(on ? 'fileShrink' : 'fileExpand')
    expand.setAttribute('aria-label', expand.title)
    expand.replaceChildren(icon(on ? PATHS.fullOff : PATHS.fullOn))
  }
  const arrow = (id, d) => h('button', { type: 'button', class: 'ib', title: t(id), 'aria-label': t(id) }, icon(d))
  const prev = arrow('filePrev', 'M10 3L5 8l5 5'), next = arrow('fileNext', 'M6 3l5 5-5 5')
  function navigation(files, entry) {
    const at = files.indexOf(entry)
    prev.hidden = next.hidden = files.length < 2
    for (const [button, target] of [[prev, files[at - 1]], [next, files[at + 1]]]) {
      button.disabled = !target
      button.onclick = () => {
        select(target)
        const other = button === prev ? next : prev
        ;(button.disabled ? other : button).focus({ preventScroll: true })
      }
    }
  }
  panel.addEventListener('keydown', e => {
    if (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey || prev.hidden || !panel.contains(prev)) return
    if (e.key !== 'ArrowLeft' && e.key !== 'ArrowRight') return
    e.preventDefault()
    if (e.key === 'ArrowLeft') prev.click()
    else next.click()
  })
  let pending
  function reset() {
    pending?.abort()
    pending = null
    panel.scrollTop = 0
    panel.replaceChildren()
  }

  function folder(path, total, free) {
    reset()
    resize(false)
    const used = Math.max(0, total - free)
    const meter = h('progress', { max: total || 1, value: used, 'aria-label': t('fileUsed'), hidden: !total })
    const summary = h('div', { class: 'file-capacity' },
      h('h3', { text: t('fileCard') }),
      total ? h('p', {}, h('strong', { text: size(used) }), ' / ' + size(total)) : null, meter,
      h('span', { text: total ? t('fileFree', { free: size(free) }) : t('fileNoSize') }))
    const tools = h('div', { class: 'file-tools' }, h('h3', { text: t('launcherWeb') }))
    for (const id of ['notes', 'paint', 'terminal']) {
      const label = id === 'terminal' ? t('menuTerminal') : t(id)
      tools.append(h('button', { type: 'button', onClick: () => openApp(id, id === 'terminal' ? path : undefined) },
        h('img', { src: '/icons/' + id + '.svg', alt: '', width: 26, height: 26 }), label, icon('M6 4l4 4-4 4', { size: 14 })))
    }
    panel.append(summary, tools)
  }

  async function file(path, entry) {
    const kept = needsCable(join(path, entry.name))
    reset()
    const { name, size: bytes, time } = entry
    const full = join(path, name)
    const editor = editorFor(path, name)
    const preview = h('div', { class: 'file-preview' })
    const actions = h('div', { class: 'file-options' })
    if (editor) actions.append(h('button', { class: 'btn primary', type: 'button', text: t(editor === 'paint' ? 'filePaint' : 'fileNotes'),
      onClick: () => openApp(editor, full) }))
    if (!kept) actions.append(h('a', { class: 'btn', href: fileUrl(full, true), download: name }, icon(PATHS.download), t('menuDownload')))
    panel.append(h('div', { class: 'file-info-head' }, h('h3', { class: 'grow', text: name, title: full }), expand, dismiss),
      h('div', { class: 'file-meta' }, h('span', { class: 'grow', text: [size(bytes), when(time, localNow())].filter(Boolean).join(' · ') }), prev, next),
      preview, actions)
    if (getComputedStyle(panel).position === 'absolute') dismiss.focus({ preventScroll: true })
    if (kept) return preview.append(fileIcon(entry), h('span', { text: t('e_cable') }))
    const image = imageFile.test(name)
    if ((!image && !textFile.test(name)) || bytes > (image ? 4 * 1024 * 1024 : 256 * 1024)) {
      preview.append(fileIcon(entry), h('span', { text: t('fileNoPreview') }))
      return
    }
    const controller = pending = new AbortController()
    const { signal } = controller
    preview.textContent = t('loading')
    try {
      const res = await request('GET', fileUrl(full), { signal })
      if (image) {
        const bitmap = await createImageBitmap(await res.blob())
        if (!signal.aborted) {
          const scale = Math.min(1, 1200 / Math.max(bitmap.width, bitmap.height))
          const canvas = h('canvas', { width: Math.max(1, Math.round(bitmap.width * scale)),
            height: Math.max(1, Math.round(bitmap.height * scale)), role: 'img', 'aria-label': name })
          canvas.getContext('2d').drawImage(bitmap, 0, 0, canvas.width, canvas.height)
          preview.replaceChildren(canvas, h('span', { text: bitmap.width + ' × ' + bitmap.height + ' px' }))
        }
        bitmap.close()
      } else {
        const value = await res.text()
        if (!signal.aborted) preview.replaceChildren(h('pre', { text: value, tabindex: 0 }))
      }
    } catch (e) {
      if (!signal.aborted) preview.textContent = e.word ? errorText(e) : t('fileNoPreview')
    }
  }
  return { panel, folder, file, navigation, dispose: reset }
}
