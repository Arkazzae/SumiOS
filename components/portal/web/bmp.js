// Drawings as the device's Paint keeps them: 4-bit BMP files of 240 x 135 in /drawings, with its
// 16 colours (apps/paint/file.c). No DOM here, so that Node can run it too.

export const W = 240, H = 135, ROW = W / 2, PIXELS = ROW * H, HEADER = 118, SIZE = HEADER + PIXELS
export const WHITE = 1

export const PALETTE = [
  0x111111, 0xFFFFFF, 0xE5342B, 0xFF8A1F, 0xFFD21F, 0x37B34A, 0x1E88E5, 0x7B3FE4,
  0xFF6FAE, 0x8A5A34, 0xBFE6FF, 0x2E8A3C, 0x0B4F94, 0xFFC9A0, 0x9A9AA2, 0x4A4A52,
]

export function nearest(r, g, b) {
  let best = 0, bestDistance = Infinity
  for (let i = 0; i < 16; i++) {
    const p = PALETTE[i]
    const d = (r - (p >> 16 & 255)) ** 2 + (g - (p >> 8 & 255)) ** 2 + (b - (p & 255)) ** 2
    if (d < bestDistance) {
      bestDistance = d
      best = i
    }
  }
  return best
}

// `indices` holds one colour index per pixel, row after row from the top. The file goes from the
// bottom row up, two pixels a byte, the left one in the high half, as Paint writes it.
export function encode(indices) {
  const out = new Uint8Array(SIZE), view = new DataView(out.buffer)
  out[0] = 0x42
  out[1] = 0x4d
  view.setUint32(2, SIZE, true)
  view.setUint32(10, HEADER, true)
  view.setUint32(14, 40, true)
  view.setUint32(18, W, true)
  view.setUint32(22, H, true)
  view.setUint16(26, 1, true)
  view.setUint16(28, 4, true)
  view.setUint32(34, PIXELS, true)
  view.setUint32(38, 2835, true) // 72 dots per inch.
  view.setUint32(42, 2835, true)
  view.setUint32(46, 16, true)
  PALETTE.forEach((c, i) => {
    out[54 + i * 4] = c & 255
    out[55 + i * 4] = c >> 8 & 255
    out[56 + i * 4] = c >> 16
  })
  for (let y = 0; y < H; y++) {
    const to = HEADER + (H - 1 - y) * ROW
    for (let x = 0; x < W; x += 2)
      out[to + x / 2] = (indices[y * W + x] & 15) << 4 | indices[y * W + x + 1] & 15
  }
  return out
}

// Any 4-bit BMP of 240 x 135 without compression, from any program, with its colours turned into
// the nearest of ours, as Paint opens it. Returns the indices, or null for a file it would refuse.
export function decode(bytes) {
  if (bytes.length < 54 || bytes[0] !== 0x42 || bytes[1] !== 0x4d) return null
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  const offset = view.getUint32(10, true), info = view.getUint32(14, true)
  const height = view.getInt32(22, true)
  let used = view.getUint32(46, true)
  if (info < 40 || info > 124 || view.getUint32(18, true) !== W || (height !== H && height !== -H)) return null
  if (view.getUint16(26, true) !== 1 || view.getUint16(28, true) !== 4 || view.getUint32(30, true) !== 0 || used > 16)
    return null
  used = used || 16
  const colours = 14 + info
  if (colours + used * 4 > bytes.length || offset < colours || bytes.length < PIXELS || offset > bytes.length - PIXELS)
    return null
  const map = new Uint8Array(16)
  for (let i = 0; i < used; i++) {
    const at = colours + i * 4
    map[i] = nearest(bytes[at + 2], bytes[at + 1], bytes[at])
  }
  const out = new Uint8Array(W * H)
  for (let y = 0; y < H; y++) {
    const from = offset + (height < 0 ? y : H - 1 - y) * ROW
    for (let x = 0; x < W; x += 2) {
      const b = bytes[from + x / 2]
      out[y * W + x] = map[b >> 4]
      out[y * W + x + 1] = map[b & 15]
    }
  }
  return out
}
