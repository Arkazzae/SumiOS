// Runs scripts as a page would, with the print() of the engine.
process.env.TZ = 'Etc/GMT+3'; // the zone of machine.c
const vm = require('vm'), fs = require('fs');
const text = v => typeof v === 'symbol' ? (() => { throw new TypeError('Cannot convert a Symbol value to a string') })() : `${v}`;
let out = '';
globalThis.print = (...a) => { out += a.map(text).join(' ') + '\n' };
for (const f of process.argv.slice(2))
    try { vm.runInThisContext(fs.readFileSync(f, 'utf8'), {filename: f}) }
    catch (e) { out += '! ' + (e && e.name ? e.name + ': ' + e.message : e) + '\n' }
process.on('unhandledRejection', () => {});
setImmediate(() => fs.writeSync(1, out)); // behind what promises left to do
