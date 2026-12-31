// Files only fetches content for an explicit preview. Card files never become HTML.
import { fileUrl, request } from './api.js'
import { localNow } from './device.js'
import { h, icon, PATHS } from './dom.js'
import { errorText, locale, size, t, when } from './i18n.js'

const textFile = /\.(txt|md|log|csv|json|ini|cfg|xml|yaml|yml|css|js|html?|ics)$/i
const imageFile = /\.(bmp|png|jpe?g|webp)$/i
export const join = (folder, name) => (folder === '/' ? '' : folder) + '/' + name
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

// The folders of the apps, with the system's own sign of each on them.
const SIGNS = {
  books: 'M24 61Q24 48 37 48L86 48Q99 48 108 56L108 56Q116 64 116 77L116 206Q116 219 107 212L107 212Q98 205 85 205L37 205Q24 205 24 192ZM232 192Q232 205 219 205L171 205Q158 205 149 212L149 212Q140 219 140 206L140 77Q140 64 148 56L148 56Q157 48 170 48L219 48Q232 48 232 61ZM163 112L203 112L203 88L163 88ZM163 160L203 160L203 136L163 136Z',
  drawings: 'M128 21Q172 21 204 52Q235 84 235 128Q235 172 204 204Q172 235 128 235Q84 235 52 204Q21 172 21 128Q21 84 52 52Q84 21 128 21ZM75 150Q67 150 61 156Q56 161 56 169Q56 177 61 183Q67 189 75 189Q83 189 89 183Q94 177 94 169Q94 161 89 156Q83 150 75 150ZM63 93Q55 93 49 98Q44 104 44 112Q44 120 49 125Q55 131 63 131Q71 131 76 125Q82 120 82 112Q82 104 76 98Q71 93 63 93ZM101 47Q93 47 87 53Q81 59 81 67Q81 75 87 80Q93 86 101 86Q109 86 114 80Q120 75 120 67Q120 59 114 53Q109 47 101 47ZM160 49Q152 49 146 55Q140 61 140 69Q140 77 146 82Q152 88 160 88Q168 88 173 82Q179 77 179 69Q179 61 173 55Q168 49 160 49ZM194 97Q186 97 181 103Q175 108 175 116Q175 124 181 130Q186 136 194 136Q202 136 208 130Q213 124 213 116Q213 108 208 103Q202 97 194 97ZM155 149Q143 149 135 157Q126 166 126 178Q126 190 135 198Q143 206 155 206Q167 206 176 198Q184 190 184 178Q184 166 176 157Q167 149 155 149Z',
  flashcards: 'M36 67L165 28L170 46L57 80L57 176L36 182L15 86Q12 74 36 67Z M82 67L217 67Q236 67 236 86L236 199Q236 218 217 218L82 218Q63 218 63 199L63 86Q63 67 82 67Z M150 93L136 126L100 130L127 154L121 188L150 171L180 188L173 154L201 130L164 126Z',
  music: 'M80 66Q80 59 86 58L218 29Q224 27 224 34L224 72Q224 78 218 80L86 109Q80 110 80 104ZM80 72L109 72L109 195L80 195ZM195 48L224 48L224 168L195 168ZM70 155Q86 155 98 166Q109 178 109 194Q109 210 98 221Q86 232 70 232Q54 232 43 221Q32 210 32 194Q32 178 43 166Q54 155 70 155ZM186 128Q202 128 213 139Q224 150 224 166Q224 182 213 194Q202 205 186 205Q170 205 158 194Q147 182 147 166Q147 150 158 139Q170 128 186 128Z',
  notes: 'M196 17Q202 11 208 17L239 48Q245 54 239 60L232 67Q227 72 221 67L189 35Q184 29 189 24ZM168 45L211 88L127 172L84 129ZM69 149Q71 142 75 147L109 181Q114 185 107 187L62 198Q56 200 58 194ZM136 205L232 205L232 234L136 234Z',
  radio: 'M29 125Q29 105 37 96Q46 88 66 88L190 88Q210 88 219 96Q227 105 227 125L227 182Q227 202 219 211Q210 219 190 219L66 219Q46 219 37 211Q29 202 29 182ZM74 91Q64 91 72 87L177 30Q186 26 190 34L194 41Q198 50 190 54L125 87Q117 91 107 91ZM91 117Q76 117 65 128Q54 138 54 154Q54 169 65 180Q76 190 91 190Q106 190 117 180Q128 169 128 154Q128 138 117 128Q106 117 91 117ZM154 142L202 142L202 118L154 118ZM154 190L202 190L202 166L154 166Z',
  recordings: 'M90 58Q90 37 98 28Q107 19 128 19L128 19Q149 19 158 28Q166 37 166 58L166 109Q166 130 158 138Q149 147 128 147L128 147Q107 147 98 138Q90 130 90 109ZM214 109Q214 145 189 170Q164 195 128 195Q92 195 67 170Q42 145 42 109L67 109Q67 134 85 152Q103 170 128 170Q153 170 171 152Q189 134 189 109ZM114 184L142 184L142 237L114 237Z',
}
export const PLACES = Object.keys(SIGNS)
export function folderIcon(size, name) {
  const svg = icon('M3 9q0-6 6-6h14q3 0 5 2.5l3 3.5h24q6 0 6 6v26q0 6-6 6H9q-6 0-6-6z', { size, box: 64, fill: true })
  svg.setAttribute('viewBox', '0 0 64 52')
  svg.setAttribute('class', 'folder')
  const part = d => {
    const path = svg.firstChild.cloneNode()
    path.setAttribute('d', d)
    svg.append(path)
    return path
  }
  part('M3 18q0-4 4-4h50q4 0 4 4v25q0 6-6 6H9q-6 0-6-6z')
  if (Object.hasOwn(SIGNS, name)) part(SIGNS[name]).setAttribute('transform', 'translate(21 20) scale(.086)')
  return svg
}

export function fileIcon(e, folder) {
  if (e.dir) return folderIcon(26, folder === '/' ? e.name : '')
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

  async function file(path, entry) {
    reset()
    const { name, size: bytes, time } = entry
    const full = join(path, name)
    const editor = editorFor(path, name)
    const preview = h('div', { class: 'file-preview' })
    const actions = h('div', { class: 'file-options' })
    if (editor) actions.append(h('button', { class: 'btn primary', type: 'button', text: t(editor === 'paint' ? 'filePaint' : 'fileNotes'),
      onClick: () => openApp(editor, full) }))
    actions.append(h('a', { class: 'btn', href: fileUrl(full, true), download: name }, icon(PATHS.download), t('menuDownload')))
    panel.append(h('div', { class: 'file-info-head' }, h('h3', { class: 'grow', text: name, title: full }), expand, dismiss),
      h('div', { class: 'file-meta' }, h('span', { class: 'grow', text: [size(bytes), when(time, localNow())].filter(Boolean).join(' · ') }), prev, next),
      preview, actions)
    if (getComputedStyle(panel).position === 'absolute') dismiss.focus({ preventScroll: true })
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
  return { panel, file, navigation, clear() { reset(); resize(false) }, dispose: reset }
}
