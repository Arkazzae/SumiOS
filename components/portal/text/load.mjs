// The texts for the mock, and for the tests that import the modules of web/ in Node.
import { readFileSync } from 'node:fs'

const load = name => JSON.parse(readFileSync(new URL('./' + name + '.json', import.meta.url), 'utf8'))
export const LANGUAGES = load('languages')
export const TEXTS = Object.fromEntries(Object.keys(LANGUAGES).map(lang => [lang, load(lang)]))
export const EN = TEXTS.en
