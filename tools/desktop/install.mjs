// Bundle into the exported, offline desktop without changing the firmware portal.
import { readFileSync, writeFileSync } from 'node:fs'
const [, , source, target] = process.argv
if (!target || source === target) throw Error('node install.mjs original.html Desktop.html')
const read = file => readFileSync(new URL(file, import.meta.url), 'utf8')
let html = source === '--standalone' ? read('desktop.html') : readFileSync(source, 'utf8')
function patch(before, after) {
  if (html.split(before).length !== 2) throw Error('Unexpected desktop near ' + before)
  html = html.replace(before, () => after)
}
function icon(color) {
  const svg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64">
    ${color ? '<rect width="64" height="64" rx="15" fill="#118778"/>' : ''}
    <g transform="${color ? 'translate(8 8) scale(.75)' : ''}">
    <path fill="${color ? 'white' : '#17171c'}" d="M32 4C14 4 2 15 2 30q0 12 11 20L9 61l18-6C48 58 62 45 62 30S49 4 32 4Z"/>
    <path stroke="${color ? '#118778' : 'white'}" stroke-linecap="round" stroke-width="5" d="M18 29v3m9-12v21m10-17v13m9-10v7"/></g></svg>`
  return JSON.stringify('data:image/svg+xml;base64,' + Buffer.from(svg).toString('base64'))
}
const bundle = read('chat.mjs').replace(/^import .*$/m, () => read('transport.mjs').replace(/^export /gm, ''))
if (source === '--standalone') {
  const wallpaper = readFileSync(new URL('../../components/portal/web/wallpaper.jpg', import.meta.url))
  html = html.replaceAll('"chat.svg"', icon(true))
  patch('wallpaper.jpg', 'data:image/jpeg;base64,' + wallpaper.toString('base64'))
  patch('<script>', '<script>\n' + bundle + '\n')
} else {
  patch('const glyphs={', 'const glyphs={chat:' + icon(false) + ',')
  patch('const apps={', 'const apps={chat:["Chat AI",' + icon(true) + '],')
  patch('files weather notes radio', 'files weather notes radio chat')
  patch('files calendar clock calculator paint', 'files calendar chat clock calculator paint')
  patch("if(panel.open&&e.target===query&&e.key==='Enter')grid.querySelector('button')?.click()",
    "if(panel.open&&e.target===query&&e.key==='Enter'){e.preventDefault();grid.querySelector('button')?.click()}")
  patch('calculator:314,', 'chat:960,calculator:314,')
  patch("else if(i==='notes'){", "else if(i==='chat')m.append(document.createElement('sumi-chat'))\n else if(i==='notes'){")
  patch('front(w);w.focus();onresize()', "front(w);w.focus();w.querySelector('sumi-chat')?.resume();onresize()")
  patch('front(w);w.focus()\n clamp', "front(w);w.focus();m.querySelector('sumi-chat')?.resume()\n clamp")
  patch('\nonhashchange=', `
  ;(() => {
  ${bundle}
  })()
  onhashchange=`)
  patch('</style>\n<div id=wall>', `
  sumi-chat{height:min(640px,calc(100dvh - var(--bar) - var(--foot) - 52px))}
  .max sumi-chat{height:calc(100dvh - var(--bar) - var(--foot) - 46px)}
  @media(max-height:620px){#desk .tile{width:min(18vw,76px)}}
  </style>\n<div id=wall>`)
}
writeFileSync(target, html)
