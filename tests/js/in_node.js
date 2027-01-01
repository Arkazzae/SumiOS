// node in_node.js FILE...: runs cases of tests/js/run as a page would, with the print() of the engine.
// Only those, as they run with all your rights. A case that throws gets no answer, since an answer
// like that would fit an engine that runs nothing of it.
process.env.TZ = 'Etc/GMT+3'; // the zone of machine.c
const vm = require('vm'), fs = require('fs'), path = require('path');
const text = v => typeof v === 'symbol' ? (() => { throw new TypeError('Cannot convert a Symbol value to a string') })() : `${v}`;
let out = '';
globalThis.print = (...a) => { out += a.map(text).join(' ') + '\n' };
const stop = why => { console.error(why); process.exit(1) };
for (const f of process.argv.slice(2)) {
    if (path.dirname(path.resolve(f)) !== path.join(__dirname, 'run')) stop(`${f} is not in tests/js/run`);
    try { vm.runInThisContext(fs.readFileSync(f, 'utf8'), {filename: f}) }
    catch (e) { stop(`${f} throws in Node: ${e && e.name ? e.name + ': ' + e.message : e}`) }
}
process.on('unhandledRejection', () => {});
setImmediate(() => fs.writeSync(1, out)); // behind what promises left to do
