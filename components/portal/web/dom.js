// A small helper to build elements, so that no text from the card ever goes through innerHTML.

export function h(tag, props = {}, ...children) {
  const el = document.createElement(tag)
  for (const [k, v] of Object.entries(props)) {
    if (v === undefined || v === null || v === false) continue
    if (k.startsWith('on')) el.addEventListener(k.slice(2).toLowerCase(), v)
    else if (k === 'class') el.className = v
    else if (k === 'text') el.textContent = v
    else if (k === 'style' && typeof v === 'object') Object.assign(el.style, v)
    else if (k in el && typeof v !== 'string') el[k] = v
    else el.setAttribute(k, v === true ? '' : v)
  }
  for (const c of children.flat()) if (c !== null && c !== undefined && c !== false) el.append(c)
  return el
}

// Icons drawn in the page itself, in currentColor, on a 16 x 16 grid unless `box` says otherwise.
export function icon(d, { size = 16, box = 16, stroke = 1.6, fill = false } = {}) {
  const ns = 'http://www.w3.org/2000/svg'
  const svg = document.createElementNS(ns, 'svg')
  svg.setAttribute('width', size)
  svg.setAttribute('height', size)
  svg.setAttribute('viewBox', `0 0 ${box} ${box}`)
  svg.setAttribute('aria-hidden', 'true')
  const path = document.createElementNS(ns, 'path')
  path.setAttribute('d', d)
  if (fill) path.setAttribute('fill', 'currentColor')
  else {
    path.setAttribute('fill', 'none')
    path.setAttribute('stroke', 'currentColor')
    path.setAttribute('stroke-width', stroke)
    path.setAttribute('stroke-linecap', 'round')
    path.setAttribute('stroke-linejoin', 'round')
  }
  svg.append(path)
  return svg
}

export const PATHS = {
  minimize: 'M2.5 7h9',
  maximize: 'M2.5 2.5h9v9h-9z',
  restore: 'M5 2.5h6.5V9M2.5 5h6.5v6.5H2.5z',
  close: 'M2.5 2.5l9 9M11.5 2.5l-9 9',
  fullOn: 'M2.5 6V2.5H6M10 2.5h3.5V6M13.5 10v3.5H10M6 13.5H2.5V10',
  fullOff: 'M6 2.5V6H2.5M13.5 6H10V2.5M10 13.5V10h3.5M2.5 10H6v3.5',
  logout: 'M6.5 2.5h-3a1 1 0 0 0-1 1v9a1 1 0 0 0 1 1h3M10 5l3 3-3 3M13 8H6',
  download: 'M8 2.5v8M4.5 7L8 10.5 11.5 7M3 13.5h10',
  rename: 'M10.5 2.5l3 3-8 8H2.5v-3z',
  trash: 'M2.5 4.5h11M6 4.5V3h4v1.5M4 4.5l.7 9h6.6l.7-9',
  wifi: 'M128 214L94 180Q108 166 128 166Q148 166 162 180ZM57 143Q86 114 128 114Q170 114 199 143L179 163Q158 142 128 142Q98 142 77 163ZM18 105Q64 59 128 59Q192 59 238 105L217 125Q180 88 128 88Q76 88 39 125Z',
  folder: 'M38 88Q24 88 24 74L24 54Q24 40 38 40L86 40Q101 40 111 50L115 54Q125 64 139 64L218 64Q232 64 232 76L232 76Q232 88 218 88ZM24 147Q24 128 32 120Q40 112 59 112L197 112Q216 112 224 120Q232 128 232 147L232 184Q232 203 224 211Q216 219 197 219L59 219Q40 219 32 211Q24 203 24 184Z',
  file: 'M43 38Q43 21 61 21L107 21Q125 21 125 38L125 86Q125 104 142 104L195 104Q213 104 213 122L213 218Q213 235 195 235L61 235Q43 235 43 218ZM149 27Q149 21 153 25L208 76Q213 80 206 80L155 80Q149 80 149 74Z',
}

// The Wi-Fi mark with as many arcs lit as the signal has bars, of 3.
export function wifiIcon(bars) {
  const ns = 'http://www.w3.org/2000/svg'
  const svg = document.createElementNS(ns, 'svg')
  svg.setAttribute('width', 14)
  svg.setAttribute('height', 14)
  svg.setAttribute('viewBox', '0 0 256 256')
  svg.setAttribute('aria-hidden', 'true')
  const parts = PATHS.wifi.split('Z').filter(Boolean)
  parts.forEach((d, i) => {
    const p = document.createElementNS(ns, 'path')
    p.setAttribute('d', d + 'Z')
    p.setAttribute('fill', 'currentColor')
    if (i > bars) p.setAttribute('opacity', '.3')
    svg.append(p)
  })
  return svg
}

// The battery, its inside as full as the charge.
export function batteryIcon(percent) {
  const ns = 'http://www.w3.org/2000/svg'
  const svg = document.createElementNS(ns, 'svg')
  svg.setAttribute('width', 20)
  svg.setAttribute('height', 12)
  svg.setAttribute('viewBox', '0 0 20 12')
  svg.setAttribute('aria-hidden', 'true')
  svg.innerHTML = '<rect x=".75" y=".75" width="16" height="10.5" rx="2.5" fill="none" stroke="currentColor" stroke-width="1.5"/>' +
    '<rect x="18" y="4" width="1.5" height="4" rx=".75" fill="currentColor"/>' +
    `<rect x="2.5" y="2.5" width="${(12.5 * Math.max(0, Math.min(100, percent)) / 100).toFixed(2)}" height="7" rx="1" fill="currentColor"/>`
  return svg
}

export function download(blob, name) {
  const url = URL.createObjectURL(blob)
  const a = h('a', { href: url, download: name })
  document.body.append(a)
  a.click()
  a.remove()
  setTimeout(() => URL.revokeObjectURL(url), 1000)
}
