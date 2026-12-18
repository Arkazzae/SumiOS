// The page's own logic, without a browser or a device. Run: make test-site
import assert from 'node:assert/strict'
import { createHash } from 'node:crypto'
import { test } from 'node:test'
import texts from './texts.js'
import { md5 } from './md5.js'
import {
  canFlash, format, isPublished, languages, megabytes, percent, pickLanguage, pieces, sha256, show,
  trouble,
} from './page.js'

const placeholders = text => [...text.matchAll(/\{(\w+)\}/g)].map(m => m[1]).sort()
const links = text => (text.match(/\[[^\]]+\]/g) || []).length

test('every language has every text, with the same names and links', () => {
  const keys = Object.keys(texts.en).sort()
  for (const lang of languages) {
    assert.deepEqual(Object.keys(texts[lang]).sort(), keys, lang)
    for (const key of keys) {
      assert.ok(texts[lang][key].trim(), `${lang}.${key} is empty`)
      assert.deepEqual(placeholders(texts[lang][key]), placeholders(texts.en[key]), `${lang}.${key}`)
      assert.equal(links(texts[lang][key]), links(texts.en[key]), `${lang}.${key}`)
    }
  }
})

test('the language comes from the address, then what was chosen, then the browser', () => {
  assert.equal(pickLanguage(null, ['pl-PL', 'en-US']), 'pl')
  assert.equal(pickLanguage(null, ['de-DE', 'pl']), 'pl')
  assert.equal(pickLanguage(null, ['en-GB', 'pl-PL']), 'en')
  assert.equal(pickLanguage(null, ['de-DE', 'fr']), 'en')
  assert.equal(pickLanguage(null, []), 'en')
  assert.equal(pickLanguage(null, undefined), 'en')
  assert.equal(pickLanguage('en', ['pl-PL']), 'en')
  assert.equal(pickLanguage('PL', ['en-US']), 'pl')
  assert.equal(pickLanguage('xx', ['pl-PL']), 'pl')
})

test('a browser without Web Serial cannot flash', () => {
  assert.equal(canFlash({ userAgent: 'Firefox' }), false)
  assert.equal(canFlash({}), false)
  assert.equal(canFlash(undefined), false)
  assert.equal(canFlash({ serial: {} }), true)
  // Node itself has no Web Serial either.
  assert.equal(canFlash(globalThis.navigator), false)
})

test('texts are filled in and links are found', () => {
  assert.equal(format('SumiOS {version}, {size}.', { version: '1.0.0', size: '8 MB' }), 'SumiOS 1.0.0, 8 MB.')
  assert.equal(format('{missing} stays', {}), '{missing} stays')
  assert.deepEqual(pieces('The [release page] has [it].', ['a', 'b']), [
    { text: 'The ' }, { text: 'release page', href: 'a' }, { text: ' has ' }, { text: 'it', href: 'b' }, { text: '.' },
  ])
  assert.equal(megabytes(0x800000), '8 MB')
  assert.equal(percent(1, 3), 33)
  assert.equal(percent(5, 0), 0)
  assert.equal(percent(9, 3), 100)
})

test('only the published image passes', async () => {
  const image = new Uint8Array(4096).fill(0xff)
  const digest = createHash('sha256').update(image).digest('hex')
  assert.equal(await sha256(image), digest)
  assert.equal(await isPublished(image, { size: 4096, sha256: digest }), true)
  const changed = image.slice()
  changed[100] = 0
  assert.equal(await isPublished(changed, { size: 4096, sha256: digest }), false)
  assert.equal(await isPublished(image.subarray(0, 4000), { size: 4096, sha256: digest }), false)
})

test('MD5 agrees with Node at every padding edge', () => {
  for (const n of [0, 1, 55, 56, 57, 63, 64, 65, 119, 120, 1000, 65537]) {
    const bytes = Uint8Array.from({ length: n }, (_, i) => (i * 31 + 7) & 255)
    assert.equal(md5(bytes), createHash('md5').update(bytes).digest('hex'), `${n} bytes`)
  }
})

test('errors become messages, and a closed port chooser is no error', () => {
  const named = name => Object.assign(new Error('x'), { name })
  assert.equal(trouble(named('NotFoundError'), 'port'), null)
  assert.equal(trouble(new TypeError('Failed to fetch'), 'download'), 'downloadFailed')
  assert.equal(trouble(named('InvalidStateError'), 'connect'), 'busy')
  assert.equal(trouble(new Error('Failed to connect with the device'), 'connect'), 'noAnswer')
  assert.equal(trouble(new Error('Timeout'), 'write'), 'writeFailed')
})

// Just enough of a document for show().
function page(keys) {
  const make = tag => ({
    tag, dataset: {}, children: [], href: '', textContent: '',
    replaceChildren(...nodes) { this.children = nodes },
  })
  const els = keys.map(key => Object.assign(make('p'), { dataset: { text: key } }))
  const img = Object.assign(make('img'), { dataset: { alt: 'screen' }, alt: '' })
  return {
    els, img, title: '', documentElement: { lang: '' },
    querySelectorAll: s => (s === '[data-text]' ? els : [img]),
    createTextNode: text => ({ text }),
    createElement: make,
  }
}

test('the page shows the chosen language, with links as links', () => {
  for (const lang of languages) {
    const doc = page(['title', 'version', 'other'])
    show(doc, lang, { version: '0.1.0-alpha.3', size: '8 MB' }, { other: ['https://example.org/r'] })
    assert.equal(doc.documentElement.lang, lang)
    assert.equal(doc.title, texts[lang].pageTitle)
    assert.equal(doc.els[0].children[0].text, texts[lang].title)
    assert.equal(doc.els[1].children[0].text, 'SumiOS 0.1.0-alpha.3, 8 MB.')
    const link = doc.els[2].children.find(c => c.tag === 'a')
    assert.equal(link.href, 'https://example.org/r')
    assert.equal(doc.img.alt, texts[lang].screen)
  }
})
