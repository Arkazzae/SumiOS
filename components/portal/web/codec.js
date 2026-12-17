// The live screen as the device sends it: groups of columns, raw or in runs, then a frame end.
// No DOM here, so that the tests can run it in Node.

export const W = 240, H = 135

// Applies one binary message to `pixels` (RGB565, row after row, 240 x 135). A message may hold
// several records one after another. Returns how many frame ends it held, or -1 when it is broken,
// in which case the pixels it reached stay changed and the next whole picture puts them right.
export function apply(bytes, pixels) {
  let at = 0, ends = 0
  while (at < bytes.length) {
    const kind = bytes[at]
    if (kind === 2) {
      ends++
      at++
      continue
    }
    if (kind !== 1 || at + 4 > bytes.length) return -1
    const x = bytes[at + 1], n = bytes[at + 2], format = bytes[at + 3]
    if (n < 1 || n > 16 || x + n > W || format > 1) return -1
    at += 4
    const count = n * H
    let i = 0
    // Pixel i of the group is column x + i / 135, row i % 135.
    const put = v => {
      const col = (i / H) | 0, row = i - col * H
      pixels[row * W + x + col] = v
      i++
    }
    if (format === 0) {
      if (at + count * 2 > bytes.length) return -1
      for (; i < count; at += 2) put(bytes[at] | bytes[at + 1] << 8)
      continue
    }
    while (i < count) {
      if (at >= bytes.length) return -1
      const c = bytes[at++]
      if (c < 128) {
        const end = i + c + 1
        if (end > count || at + (c + 1) * 2 > bytes.length) return -1
        while (i < end) {
          put(bytes[at] | bytes[at + 1] << 8)
          at += 2
        }
      } else {
        const end = i + c - 126
        if (end > count || at + 2 > bytes.length) return -1
        const v = bytes[at] | bytes[at + 1] << 8
        at += 2
        while (i < end) put(v)
      }
    }
  }
  return ends
}

// RGB565 to the bytes of an RGBA pixel read as a little endian word, as ImageData holds them.
let table = null
export function rgba() {
  if (table) return table
  table = new Uint32Array(65536)
  for (let c = 0; c < 65536; c++) {
    const r = Math.round((c >> 11) * 255 / 31), g = Math.round((c >> 5 & 63) * 255 / 63)
    const b = Math.round((c & 31) * 255 / 31)
    table[c] = (0xff000000 | b << 16 | g << 8 | r) >>> 0
  }
  return table
}
