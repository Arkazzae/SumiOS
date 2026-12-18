import test from 'node:test'
import assert from 'node:assert/strict'
import { complete, endpoint } from './transport.mjs'

const profile = { address: 'https://test.invalid/chat', key: 'dummy-key', model: 'test-model' }

test('Only HTTPS and loopback HTTP, no embedded credentials or query tokens', () => {
  for (const address of ['http://192.168.1.1/', 'https://a:b@host/', 'https://api/?key=x',
    'https://api/#x', 'javascript:void(0)', 'http://localhost.example.com']) {
    assert.throws(() => endpoint(address))
  }
  assert.equal(endpoint('http://127.0.0.1:11434'), 'http://127.0.0.1:11434/')
})

test('SSE with CRLF split at each byte and UTF-8 across chunks', async t => {
  const stream = ': ping\r\n\r\ndata: {"choices":[{"delta":{"content":"Zażółć"}}]}\r\n\r\n' +
    'data: {"choices":[{"delta":{"content":" gęślą"}}]}\n\ndata: [DONE]\n\n'
  t.mock.method(globalThis, 'fetch', async (url, opts) => {
    assert.equal(url, profile.address)
    assert.equal(opts.redirect, 'error')
    assert.equal(opts.credentials, 'omit')
    assert.equal(opts.headers.Authorization, 'Bearer dummy-key')
    assert.doesNotMatch(opts.body, /dummy-key/)
    return new Response(new ReadableStream({
      start(controller) {
        for (const byte of Buffer.from(stream)) controller.enqueue(Uint8Array.of(byte))
        controller.close()
      }
    }))
  })
  const parts = []
  await complete(profile, [], undefined, value => parts.push(value))
  assert.deepEqual(parts, ['Zażółć', ' gęślą'])
})

test('Reject empty or truncated SSE and accept JSON fallback', async t => {
  let response
  t.mock.method(globalThis, 'fetch', async () => response)
  response = new Response('data: {"choices":[{"delta":{"content":"half"}}]}\n\n')
  await assert.rejects(complete(profile, [], undefined, () => {}), /stream/)
  response = new Response('data: [DONE]\n\n')
  await assert.rejects(complete(profile, [], undefined, () => {}), /empty/)
  response = Response.json({ choices: [{ message: { content: 'ok' } }] })
  let result
  await complete(profile, [], undefined, value => { result = value })
  assert.equal(result, 'ok')
})
