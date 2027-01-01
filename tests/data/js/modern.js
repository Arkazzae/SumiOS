'use strict'
const cache = new Map, { assign, entries: pairs = Object.keys } = Object
let count = 0, [first = 1, , ...others] = [, 2, 3, 4]

const sleep = ms => new Promise(done => setTimeout(done, ms)), sum = (...all) => all.reduce((a, b) => a + b, 0)

class Store extends EventTarget {
    static #made = 0
    static sizes = { small: 1_024, large: 0x1000, huge: 2n ** 40n }
    #items = []
    'last seen' = null;
    [Symbol.toStringTag] = `store ${Store.#made}`
    static { this.#made += 1; if (this.#made > 1) { throw Error('twice') } }

    constructor({ name = 'store', limit = Infinity } = {}, ...rest) {
        super()
        Object.assign(this, { name, limit, rest, get full() { return this.size >= limit } })
    }
    get size() { return this.#items.length }
    set size(n) { this.#items.length = n }
    static async *from(source, { signal } = {}) {
        for await (const item of source) {
            if (signal?.aborted ?? false) return
            yield* Array.isArray(item) ? item : [item]
        }
    }
    *[Symbol.iterator]() { let i = 0; while (i < this.#items.length) yield this.#items[i++] }
    has(item) { return #items in this && this.#items.includes(item) }
    async add(item) {
        const { id = ++count, tags: [tag, ...more] = ['none'], ...data } = await item
        this.#items.push({ id, tag, more, ...data, 'at'() { return id } })
        this['last seen'] ||= data?.seen?.[0]?.(id) ?? null
        return this.dispatchEvent(new CustomEvent(`add:${tag}`, { detail: { id, text: `<${`${tag}`.trim()}>` } }))
    }
}

async function load(url, { retry = 3, ...options } = {}) {
    if (cache.has(url)) return cache.get(url)
    for (let i = 0; i < retry; i++) {
        try {
            const reply = await fetch(url, options)
            if (!reply.ok) throw new Error(`${reply.status} ${{ 404: 'not found' }[reply.status] ?? "failed"}`)
            const data = await (reply.headers.get('type')?.includes('json') ? reply.json() : reply.text())
            cache.set(url, data)
            return data
        } catch {
            await sleep(2 ** i * 100)
        }
    }
    return null
}

const html = (parts, ...values) => String.raw({ raw: parts }, ...values.map(v => v == null ? '' : `${v}`))
const row = ({ id, name: title = '-' }, i) => html`<li class="${i % 2 ? 'odd' : 'even'}" data-id=${id}>${title}</li>`
const async = async async => { await async; return async => async }
document.querySelector('#list')?.addEventListener('click', async ({ target: { dataset } }) => {
    const store = new Store({ name: dataset.id }), { body } = document
    let text = (await load(`/items/${encodeURIComponent(dataset.id)}?${new URLSearchParams({ page: first })}`))
        ?.map(row).join('\n') || ''
    ;[first, count] = [count, first]
    body.innerHTML += text
    label: for (const [key, value] of pairs(dataset)) { switch (key) { case 'id': continue label; default: store[key] = value } }
}, { once: true, passive: !0 })
