import start, { stop as halt, default as other } from './engine.js'
import * as tools from "./tools.js"
import './side.js'
export * from './more.js'
export * as rest from './rest.js'
export { start, halt as stop }
export { one, two as default } from './numbers.js'
export const { base = import.meta.url } = tools, size = 3
export function* walk(tree) { for (const branch of tree) yield* walk(branch) }
export class Tree { static empty = new Tree }
const page = await import(`./pages/${base}.js`)
export async function run() { await page.default?.(other); return import('./late.js') }
start({ base, size })
