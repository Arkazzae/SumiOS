export function endpoint(value) {
  const url = new URL(value)
  const local = ['localhost', '127.0.0.1', '[::1]'].includes(url.hostname)
  if (url.protocol !== 'https:' && !(local && url.protocol === 'http:') ||
      url.username || url.password || /[?#]/.test(url.href)) throw Error('address')
  return url.href
}

// Keep server diagnostics and credentials out of the conversation and UI.
export async function complete({ address, key, model }, messages, signal, append) {
  const response = await fetch(endpoint(address), {
    method: 'POST', signal, credentials: 'omit', cache: 'no-store',
    redirect: 'error', referrerPolicy: 'no-referrer',
    headers: {
      'Content-Type': 'application/json',
      ...(new URL(address).origin === 'https://api.anthropic.com' && { 'anthropic-dangerous-direct-browser-access': 'true' }),
      ...(key && { Authorization: 'Bearer ' + key })
    },
    body: JSON.stringify({ model, messages, stream: true })
  })
  if (!response.ok) {
    await response.body?.cancel()
    throw Error(String(response.status))
  }
  if (!response.body) throw Error('empty')
  let length = 0
  function content(value) {
    if (typeof value !== 'string' || !value) return
    length += value.length
    if (length > 128000) throw Error('size')
    append(value)
  }
  const reader = response.body.pipeThrough(new TextDecoderStream()).getReader()
  const json = response.headers.get('content-type')?.includes('application/json')
  let buffer = '', data = [], finished = false
  function line(text) {
    if (text.startsWith('data:')) data.push(text.slice(5).trimStart())
    if (text || !data.length) return false
    const event = data.join('\n')
    data = []
    if (event.trim() === '[DONE]') return true
    const chunk = JSON.parse(event)
    if (chunk.error) throw Error('stream')
    const choice = chunk.choices?.[0]
    content(choice?.delta?.content)
    if (choice?.finish_reason) finished = true
    return false
  }
  try {
    let bytes = 0
    read: while (true) {
      const { done, value = '' } = await reader.read()
      bytes += value.length
      if (bytes > 4000000) throw Error('size')
      buffer += value
      if (json) {
        if (!done) continue
        content(JSON.parse(buffer).choices?.[0]?.message?.content)
        break
      }
      // Preserve a trailing CR until the next chunk in case it starts with LF.
      const lines = buffer.split(/\r\n|\n|\r(?!$)/)
      buffer = lines.pop()
      for (const text of lines) if (line(text)) break read
      if (done) {
        if (!line(buffer.trimEnd()) && !line('') && !finished) throw Error('stream')
        break
      }
    }
    if (!length) throw Error('empty')
  } finally {
    await reader.cancel().catch(() => {})
  }
}
