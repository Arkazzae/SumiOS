// Draw directly in palette indices. The view and its grid never change the card pixels.
import { W, H } from './bmp.js'

const set = (pixels, x, y, colour) => {
  if (x >= 0 && x < W && y >= 0 && y < H) pixels[y * W + x] = colour
}

function dab(pixels, x, y, { tool, colour, size }) {
  if (tool === 'spray') {
    for (let k = 0; k < size * 3; k++) {
      const a = Math.random() * 2 * Math.PI, r = Math.random() * size * 3
      set(pixels, Math.round(x + Math.cos(a) * r), Math.round(y + Math.sin(a) * r), colour)
    }
    return
  }
  const offset = Math.floor(size / 2)
  for (let dy = 0; dy < size; dy++) for (let dx = 0; dx < size; dx++) {
    // Brush diameter is measured through the centres of the pixels in its footprint.
    if (tool === 'brush' && (2 * dx + 1 - size) ** 2 + (2 * dy + 1 - size) ** 2 > size ** 2) continue
    set(pixels, x + dx - offset, y + dy - offset, colour)
  }
}

export function stroke(pixels, a, b, pen) {
  const dx = b.x - a.x, dy = b.y - a.y
  const steps = Math.max(Math.abs(dx), Math.abs(dy))
  if (!steps) return dab(pixels, a.x, a.y, pen)
  for (let i = 0; i <= steps; i++) dab(pixels, a.x + Math.round(dx * i / steps), a.y + Math.round(dy * i / steps), pen)
}

export function constrain(a, b, line) {
  const dx = b.x - a.x, dy = b.y - a.y
  if (line && Math.abs(dx) < Math.abs(dy) * Math.tan(Math.PI / 8)) return { x: a.x, y: b.y }
  if (line && Math.abs(dy) < Math.abs(dx) * Math.tan(Math.PI / 8)) return { x: b.x, y: a.y }
  const extent = Math.min(Math.max(Math.abs(dx), Math.abs(dy)),
    dx < 0 ? a.x : W - 1 - a.x, dy < 0 ? a.y : H - 1 - a.y)
  return { x: a.x + (dx < 0 ? -extent : extent), y: a.y + (dy < 0 ? -extent : extent) }
}

// Both endpoints are inside the canvas. Outlines stay inside the dragged bounds.
export function shape(pixels, a, b, pen) {
  if (pen.tool === 'paintLine') return stroke(pixels, a, b, pen)
  const left = Math.min(a.x, b.x), top = Math.min(a.y, b.y)
  const width = Math.abs(b.x - a.x) + 1, height = Math.abs(b.y - a.y) + 1
  const innerW = width - 2 * pen.size, innerH = height - 2 * pen.size
  const outline = !pen.solid && innerW > 0 && innerH > 0
  for (let y = 0; y < height; y++) {
    const dy = 2 * y + 1 - height
    for (let x = 0; x < width; x++) {
      const dx = 2 * x + 1 - width
      if (pen.tool === 'paintEllipse') {
        if ((dx / width) ** 2 + (dy / height) ** 2 > 1) continue
        if (outline && (dx / innerW) ** 2 + (dy / innerH) ** 2 <= 1) continue
      } else if (outline && Math.abs(dx) < innerW && Math.abs(dy) < innerH) continue
      pixels[(top + y) * W + left + x] = pen.colour
    }
  }
}

export function fill(pixels, { x, y }, colour) {
  const start = y * W + x, from = pixels[start]
  if (from === colour) return
  const stack = []
  function add(i) {
    if (pixels[i] !== from) return
    pixels[i] = colour
    stack.push(i)
  }
  add(start)
  while (stack.length) {
    const i = stack.pop()
    if (i % W) add(i - 1)
    if (i % W !== W - 1) add(i + 1)
    if (i >= W) add(i - W)
    if (i < W * (H - 1)) add(i + W)
  }
}
