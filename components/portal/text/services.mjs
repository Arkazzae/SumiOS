// The table of web/services.js, for the mock and direct imports in Node.
import { readFileSync } from 'node:fs'

const load = path => JSON.parse(readFileSync(new URL(path, import.meta.url), 'utf8'))
export const SERVICES = Object.fromEntries(load('../extensions.json').map(id => {
  const { account = '', examples = {}, help = {} } = load(`../../../apps/${id}/app.json`).portal
  return [id, { account, examples, help }]
}))
