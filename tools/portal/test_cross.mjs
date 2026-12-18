// The browser's decoder against the device's encoder: build/host/portal-cross.bin is written by
// tests/test_portal_cross.c, which `make test-portal` builds and runs first.
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { dirname, join } from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'
import { apply, W, H } from '../../components/portal/web/codec.js'

const root = join(dirname(fileURLToPath(import.meta.url)), '../..')

test('every group the device encodes decodes to the same pixels', () => {
  const data = readFileSync(join(root, 'build/host/portal-cross.bin'))
  let at = 0
  const u32 = () => { const v = data.readUInt32LE(at); at += 4; return v }
  const pictures = u32()
  assert.ok(pictures > 0)
  let raw = 0, runs = 0
  for (let p = 0; p < pictures; p++) {
    const pixels = new Uint16Array(W * H).fill(0xbeef)
    const messages = u32()
    for (let m = 0; m < messages; m++) {
      const size = u32()
      const message = data.subarray(at, at + size)
      at += size
      if (message[3] === 0) raw++
      else runs++
      assert.equal(apply(message, pixels), 0, `picture ${p}, message ${m}`)
    }
    const expected = new Uint16Array(W * H)
    for (let i = 0; i < W * H; i++) expected[i] = data.readUInt16LE(at + 2 * i)
    at += W * H * 2
    for (let i = 0; i < W * H; i++)
      if (pixels[i] !== expected[i])
        assert.fail(`picture ${p}: pixel ${i % W},${(i / W) | 0} is ${pixels[i]}, not ${expected[i]}`)
  }
  assert.equal(at, data.length)
  assert.ok(raw > 0 && runs > 0, 'both formats are crossed')
})
