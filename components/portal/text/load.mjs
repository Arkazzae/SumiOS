// For direct Node imports in tests. pack.py and the mock inline these in i18n.js.
import { readFileSync } from 'node:fs'

const load = lang => JSON.parse(readFileSync(new URL('./' + lang + '.json', import.meta.url), 'utf8'))
export const PL = load('pl')
export const EN = load('en')
export const RU = load('ru')
