export const storeRoot = 'https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/'

// Rebuild the path from two strict components. Neither endpoint chooses a URL.
export function packageURL(a) {
  if (typeof a.id !== 'string' || !/^[a-z0-9-]{1,15}$/.test(a.id) ||
      typeof a.version !== 'string' || a.version.length > 15 || !/^\d+\.\d+\.\d+(-[0-9A-Za-z.]+)?$/.test(a.version) ||
      !Number.isInteger(a.size) || a.size < 100 || a.size > 262144 ||
      typeof a.sha256 !== 'string' || !/^[a-f0-9]{64}$/.test(a.sha256)) return null
  const path = 'store/' + a.id + '/' + a.version + '.app'
  return a.file === path ? storeRoot + path : null
}

export async function download(a, signal) {
  const url = packageURL(a)
  if (!url) throw Error('unknown')
  // Fetch checks the digest even on plain HTTP, where crypto.subtle may be absent.
  // Cardputer also verifies against its own trusted index before publishing.
  const hash = Uint8Array.from(a.sha256.match(/../g), byte => parseInt(byte, 16))
  const integrity = 'sha256-' + btoa(String.fromCharCode(...hash))
  const response = await fetch(url, { signal, integrity, redirect: 'error', referrerPolicy: 'no-referrer',
    credentials: 'omit', cache: 'no-store' })
  if (!response.ok || !response.body) throw Error('network')
  const reader = response.body.getReader(), data = new Uint8Array(a.size)
  let n = 0
  for (;;) {
    const { done, value } = await reader.read()
    if (done) break
    if (value.length > a.size - n) {
      await reader.cancel()
      throw Error('damaged')
    }
    data.set(value, n)
    n += value.length
  }
  if (n !== data.length) throw Error('damaged')
  if (!('integrity' in Request.prototype) && crypto.subtle) {
    const digest = new Uint8Array(await crypto.subtle.digest('SHA-256', data))
    if (digest.some((b, i) => b !== hash[i])) throw Error('damaged')
  }
  return data
}
