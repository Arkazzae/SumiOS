// The page's own check of a real image: node test_image.mjs <folder of the page>. Run by
// tests/test_s3_release.py, which has one. Nothing is sent anywhere.
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { join } from 'node:path'
import { isPublished } from './page.js'
import { isLayout } from './rom.js'

const folder = process.argv[2]
const release = JSON.parse(readFileSync(join(folder, 'release.json')))
const image = new Uint8Array(readFileSync(join(folder, release.file)))
assert.ok(isLayout(image, release.places))
assert.ok(await isPublished(image, release))
