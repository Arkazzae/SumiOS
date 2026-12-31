// The wallpapers. Each one is drawn by code, by day and by night, so that all of them together
// weigh a seventh of one photograph.
const TAU = Math.PI * 2

function random(seed) {
  return () => (seed = seed * 16807 % 2147483647) / 2147483647
}
function linear(g, x0, y0, x1, y1, colours) {
  const fill = g.createLinearGradient(x0, y0, x1, y1)
  colours.forEach((colour, i) => fill.addColorStop(i / (colours.length - 1), colour))
  return fill
}
function radial(g, x, y, r, stops) {
  const fill = g.createRadialGradient(x, y, 0, x, y, r)
  for (const [at, colour] of stops) fill.addColorStop(at, colour)
  return fill
}
function disc(g, x, y, r, fill) {
  g.fillStyle = fill
  g.beginPath()
  g.arc(x, y, r, 0, TAU)
  g.fill()
}

// Smooth ridges, one behind another, lit from the right.
function dunes(g, w, h, dark) {
  g.fillStyle = linear(g, 0, 0, 0, h * .7, dark ? ['#0B1230', '#27275A', '#7A3B63', '#D9705A'] : ['#8FD0F5', '#C5E9F6', '#FCEBD2'])
  g.fillRect(0, 0, w, h)
  const x = w * .7, y = h * (dark ? .43 : .3)
  g.fillStyle = radial(g, x, y, h * .55, dark
    ? [[0, 'rgba(255,190,130,.55)'], [.12, 'rgba(255,170,120,.3)'], [1, 'rgba(255,255,255,0)']]
    : [[0, 'rgba(255,255,255,.95)'], [.12, 'rgba(255,250,235,.6)'], [1, 'rgba(255,255,255,0)']])
  g.fillRect(0, 0, w, h)
  disc(g, x, y, h * .052, dark ? '#FFD9A8' : '#FFFFFF')
  const ridges = dark
    ? [['#B9566A', '#6B3562'], ['#8E3F63', '#472A58'], ['#5E2F5B', '#2B2148'], ['#3A2650', '#1A1838'], ['#231D42', '#0F1129'], ['#15152F', '#090B1B']]
    : [['#A9DDE6', '#6CBCD3'], ['#7CCBD8', '#3B9CC0'], ['#4DB0C6', '#1D7DAB'], ['#2A93B5', '#125F92'], ['#187299', '#0C4676'], ['#0F557F', '#082F56']]
  ridges.forEach((colours, i) => {
    const base = h * (.5 + i * .088), height = h * (.045 + i * .012)
    g.beginPath()
    g.moveTo(0, h)
    for (let at = 0; at <= w + 8; at += 8)
      g.lineTo(at, base + height * Math.sin(at / w * (3.1 + i * .37) + i * 2.13) +
        height * .55 * Math.sin(at / w * (6.3 - i * .5) + i * 1.3 + .8))
    g.lineTo(w, h)
    g.fillStyle = linear(g, 0, base - height, w * .55, h * (.86 + i * .03), colours)
    g.fill()
  })
}

// Large slanted walls, each with a light of its own.
function planes(g, w, h, dark) {
  const c = dark ? ['#0E2236', '#143A5A', '#1A5C7E', '#1F8A9A', '#C2683B', '#5A2F4A', '#0A1826']
    : ['#D9EEF7', '#9FD5EE', '#55B4E0', '#2A86C4', '#F7B476', '#F4E3CF', '#1B6AA8']
  // Corners as shares of the screen, two colours, and whether the light comes from the top right.
  const walls = [
    [[0, 0, 1, 0, 1, 1, 0, 1], 0, 1], [[0, 0, .46, 0, .22, .62, 0, .38], 5, 0],
    [[.46, 0, .78, 0, .52, .5, .22, .62], 1, 2], [[.78, 0, 1, 0, 1, .34, .52, .5], 4, 5, true],
    [[1, .34, 1, .8, .68, 1, .52, .5], 2, 3], [[0, .38, .22, .62, .1, 1, 0, 1], 2, 6],
    [[.22, .62, .52, .5, .68, 1, .1, 1], 3, 6, true], [[1, .8, 1, 1, .68, 1], 6, 6],
    [[.36, .565, .52, .5, .68, 1, .47, 1], 2, 3], [[.62, .275, .78, 0, .86, 0, .71, .435, .52, .5], 5, 4],
  ]
  for (const [corners, from, to, right] of walls) {
    const xs = corners.filter((_, i) => i % 2 === 0).map(v => v * w), ys = corners.filter((_, i) => i % 2).map(v => v * h)
    g.beginPath()
    xs.forEach((x, i) => g.lineTo(x, ys[i]))
    const [left, end] = [Math.min(...xs), Math.max(...xs)]
    g.fillStyle = linear(g, right ? end : left, Math.min(...ys), right ? left : end, Math.max(...ys), [c[from], c[to]])
    g.fill()
  }
}

// The edge of a planet, with its air, a nebula and stars. By day it is dawn there.
function space(g, w, h, dark) {
  const large = Math.max(w, h), next = random(41)
  const cloud = (x, y, r, rgb, a) => {
    g.fillStyle = radial(g, x * w, y * h, r * large, [[0, `rgba(${rgb},${a})`], [1, `rgba(${rgb},0)`]])
    g.fillRect(0, 0, w, h)
  }
  g.fillStyle = dark ? '#05070D' : linear(g, 0, 0, w * .35, h, ['#BFD9E6', '#DCE9EC', '#F4E6DA'])
  g.fillRect(0, 0, w, h)
  const clouds = dark
    ? [[.22, .24, .42, '214,96,58', .34], [.36, .4, .3, '238,158,84', .24], [.1, .56, .32, '120,42,66', .38],
        [.56, .16, .36, '28,106,128', .42], [.42, .3, .2, '255,196,140', .11], [.86, .1, .3, '20,60,110', .4]]
    : [[.2, .3, .42, '255,206,170', .7], [.05, .62, .32, '244,184,176', .5], [.6, .1, .4, '150,204,220', .55], [.92, .3, .3, '178,206,230', .6]]
  for (const one of clouds) cloud(...one)
  for (let i = dark ? 520 : 150; i--;) {
    const size = next() ** 5 * 1.8 + .37
    g.globalAlpha = .3 + next() * .7
    disc(g, next() * w, next() * h, size * h / 900, dark ? ['#FFFFFF', '#FFE6C9', '#CDE6FF'][Math.floor(next() * 3)] : '#FFFFFF')
  }
  g.globalAlpha = 1
  const x = w * .74, r = large * .72, y = h * .66 + r
  const air = dark ? ['120,226,232,.62', '58,150,180,.2'] : ['255,255,255,.95', '226,244,246,.45']
  g.fillStyle = radial(g, x, y, r * 1.16, [[0, 'rgba(255,255,255,0)'], [.845, 'rgba(255,255,255,0)'],
    [.862, `rgba(${air[0]})`], [.9, `rgba(${air[1]})`], [1, 'rgba(120,180,200,0)']])
  g.fillRect(0, 0, w, h)
  disc(g, x, y, r, linear(g, x - r * .5, y - r, x + r * .2, y - r * .45,
    dark ? ['#1E6D80', '#0C2F42', '#050D16'] : ['#8CCBD3', '#4E9DAF', '#2F7489']))
  g.save()
  g.clip()
  for (let i = 0; i < 9; i++) {
    g.strokeStyle = dark ? `rgba(150,230,236,${.13 - i * .012})` : `rgba(255,255,255,${.26 - i * .024})`
    g.lineWidth = h * (.004 + i * .004)
    g.beginPath()
    g.arc(x + i * w * .006, y + h * (.012 + i * .034), r, Math.PI * 1.1, Math.PI * 1.9)
    g.stroke()
  }
  g.restore()
}

// Suminagashi, the marbling the system is named after. Each drop of ink pushes the earlier ones
// away, so the rings never cross. The shapes are the same by day and by night.
let rings
function float() {
  rings = []
  const next = random(20)
  const each = f => { for (const { p } of rings) for (let i = 0; i < p.length; i += 2) f(p, i) }
  function drops(count, x, y, spread, r, more, points) {
    for (let n = 0; n < count; n++) {
      const cx = x + next() * spread, cy = y + next() * spread, size = r + next() * more
      each((p, i) => {
        const dx = p[i] - cx, dy = p[i + 1] - cy, k = Math.sqrt(1 + size * size / (dx * dx + dy * dy || 1e-6))
        p[i] = cx + dx * k
        p[i + 1] = cy + dy * k
      })
      const p = new Float32Array(points * 2)
      for (let i = 0; i < points; i++) {
        p[i * 2] = cx + size * Math.cos(i / points * TAU)
        p[i * 2 + 1] = cy + size * Math.sin(i / points * TAU)
      }
      rings.push({ p, ink: n % 2 === 1 })
    }
  }
  const breath = (x, y, ax, ay, force, width) => each((p, i) => {
    const k = force * Math.exp(-((((p[i + 1] - y) * ax - (p[i] - x) * ay) / width) ** 2))
    p[i] += ax * k
    p[i + 1] += ay * k
  })
  const curl = (x, y, width, force) => each((p, i) => {
    const dx = p[i] - x, dy = p[i + 1] - y, turn = force * Math.exp(-Math.hypot(dx, dy) / width)
    p[i] = x + dx * Math.cos(turn) - dy * Math.sin(turn)
    p[i + 1] = y + dx * Math.sin(turn) + dy * Math.cos(turn)
  })
  drops(34, 600, 500, 22, 62, 34, 320)
  drops(16, 1190, 200, 16, 42, 22, 260)
  drops(12, 120, 860, 12, 40, 22, 240)
  curl(860, 420, 270, .9)
  breath(400, 600, .94, -.34, 120, 150)
  curl(420, 620, 210, -.8)
  breath(900, 200, .3, .95, 90, 120)
  curl(1080, 540, 180, .7)
}
function ink(g, w, h, dark) {
  if (!rings) float()
  const k = Math.max(w / 1440, h / 900), paper = dark ? '#0D1520' : '#E6EDF1'
  const inks = dark ? ['#13263B', '#183450', '#112031'] : ['#B9CFDD', '#93B4CB', '#CFDEE7']
  g.fillStyle = paper
  g.fillRect(0, 0, w, h)
  g.save()
  g.scale(k, k)
  g.lineWidth = 1.1
  g.lineJoin = 'round'
  g.strokeStyle = dark ? '#34587A' : '#5D86A3'
  rings.forEach((ring, n) => {
    g.beginPath()
    for (let i = 0; i < ring.p.length; i += 2) g.lineTo(ring.p[i], ring.p[i + 1])
    g.closePath()
    g.fillStyle = ring.ink ? inks[(n >> 1) % 3] : paper
    g.fill()
    g.globalAlpha = .55
    g.stroke()
    g.globalAlpha = 1
  })
  g.restore()
}

// A lake in the mountains in 320 x 200 points, as coarse as the Cardputer's own screen.
function lake(g, w, h, dark) {
  const canvas = document.createElement('canvas'), next = random(9)
  canvas.width = 320
  canvas.height = 200
  const p = canvas.getContext('2d')
  const box = (colour, x, y, width, height) => {
    p.fillStyle = colour
    p.fillRect(x | 0, y | 0, width | 0, height | 0)
  }
  const sky = dark ? ['#0B1033', '#141B4D', '#232A6B', '#3D3585', '#6A4190', '#A24F8C', '#DB6B78', '#F69A68']
    : ['#4FA7E8', '#68B8EE', '#86C9F2', '#A5D9F5', '#C3E7F6', '#DDF1F2', '#F2F3E3', '#FBEBC8']
  const bands = [0, 22, 42, 60, 76, 89, 100, 109, 130]
  sky.forEach((colour, i) => {
    box(colour, 0, bands[i], 320, bands[i + 1] - bands[i])
    if (i) for (let x = 0; x < 320; x += 2) { // Two colours meet in a chequered row, as on old screens.
      box(sky[i - 1], x, bands[i], 1, 1)
      box(sky[i - 1], x + 1, bands[i] + 1, 1, 1)
    }
  })
  const round = (x, y, r, colour) => {
    for (let i = -r; i <= r; i++) {
      const half = Math.round(Math.sqrt(r * r - i * i))
      box(colour, x - half, y + i, half * 2 + 1, 1)
    }
  }
  if (dark) {
    for (let i = 0; i < 90; i++) {
      p.globalAlpha = .45 + next() * .55
      box('#FFFFFF', next() * 320, next() ** 1.6 * 84, 1, 1)
    }
    p.globalAlpha = 1
    for (let y = -13; y <= 13; y++) for (let x = -13; x <= 13; x++)
      if (x * x + y * y <= 170 && (x + 6) ** 2 + (y + 3) ** 2 > 140) box('#FFF1CF', 222 + x, 40 + y, 1, 1)
  } else {
    round(222, 34, 13, '#FFFDF0')
    for (const [x, y, size] of [[40, 30, 44], [118, 18, 30], [262, 58, 40]]) {
      box('#FFFFFF', x, y, size, 5)
      box('#FFFFFF', x + 7, y - 4, size * .55, 5)
      box('#FFFFFF', x + 14, y - 7, size * .26, 4)
    }
  }
  function ridge(base, height, step, colour, seed, snow) {
    const own = random(seed), tops = []
    for (let x = 0; x <= 320 + step; x += step) tops.push(base - own() * height)
    for (let x = 0; x < 320; x++) {
      const i = Math.floor(x / step), y = Math.round(tops[i] + (tops[i + 1] - tops[i]) * (x % step / step))
      const line = base - height * .52
      box(colour, x, y, 1, 130 - y)
      if (snow && y < line) box(snow, x, y, 1, Math.max(1, Math.round((line - y) * .62 + x * 7 % 3)))
    }
  }
  ridge(112, 62, 30, dark ? '#4A3A7C' : '#7FA8CC', 77, dark ? '#B98BB4' : '#F4FAFF')
  ridge(122, 40, 22, dark ? '#2B2A60' : '#4E83A6', 31)
  ridge(128, 20, 13, dark ? '#191E45' : '#2C6B62', 5)
  const water = dark ? ['#141B4D', '#1A2158', '#262A6B', '#3A3380', '#5A3D88', '#8A4A86', '#BC5F7C', '#D87A72']
    : ['#1E6FA8', '#2A80B8', '#3A92C6', '#4FA5D2', '#68B7DB', '#86C8E1', '#A3D6E4', '#BFE2E2']
  for (let y = 126; y < 200; y++) box(water[7 - Math.floor((y - 126) / 74 * 8)], 0, y, 320, 1)
  p.globalAlpha = .55
  for (let i = 0; i < 120; i++) {
    const y = 129 + next() * 68, long = 4 + next() * (y - 118) * .5
    box(dark ? next() > .7 ? '#F69A68' : '#2B2A60' : next() > .5 ? '#DDF1F2' : '#2A80B8', next() * 320, y, long, 1)
  }
  p.globalAlpha = 1
  for (let y = 130; y < 186; y += 3) box(dark ? '#FFF1CF' : '#FFFFFF', 222 - 5 - y * 5 % 9 + y % 4, y, (5 + y * 5 % 9) * 2, 1)
  const near = dark ? '#0A0E24' : '#1D4B3C'
  for (let x = 0; x < 320; x++)
    box(near, x, Math.round(186 + 7 * Math.sin(x / 34) + 4 * Math.sin(x / 11 + 2) +
      (x < 130 ? (x - 130) * .13 : x > 268 ? (268 - x) * .22 : 6)), 1, 50)
  for (const [x, y, height] of [[12, 178, 46], [27, 176, 34], [44, 180, 52], [62, 180, 30], [104, 186, 26], [288, 184, 38], [302, 178, 54], [316, 176, 40]]) {
    for (let i = 0; i < height; i++) {
      const half = Math.floor(i % 7 * .55 + i * .2)
      box(near, x - half, y - height + i, half * 2 + 1, 1)
    }
    box(near, x - 1, y, 2, 4)
  }
  box(dark ? '#141833' : '#7A3E2A', 76, 166, 22, 15)
  for (let i = 0; i < 9; i++) box(dark ? '#0A0E24' : '#4B2418', 86 - i * 1.6, 158 + i, i * 3.2 + 2, 1)
  box('#FFC765', 80, 170, 5, 5)
  box('#FFC765', 90, 170, 4, 11)
  pixels(g, canvas, w, h)
}

// Covers the screen with a picture of whole points, such as a drawing from Paint.
export function pixels(g, picture, w, h) {
  const k = Math.max(w / picture.width, h / picture.height)
  g.imageSmoothingEnabled = false
  g.drawImage(picture, (w - picture.width * k) / 2, (h - picture.height * k) / 2, picture.width * k, picture.height * k)
}

export const WALLS = { space, dunes, planes, ink, lake }
