// node compare.js ENGINE FILE... [-- args of the engine]: runs each case of tests/js/run in Node and
// in the engine, and shows the first line that is not the same.
const fs = require('fs'), path = require('path'), {spawnSync} = require('child_process');
let args = process.argv.slice(2), more = [];
if (args.includes('--')) { more = args.slice(args.indexOf('--') + 1); args = args.slice(0, args.indexOf('--')) }
const [engine, ...files] = args;
let bad = 0;
for (const f of files) {
    const a = spawnSync(process.execPath, [path.join(__dirname, 'in_node.js'), f], {encoding: 'utf8', timeout: 20000});
    if (a.status !== 0) { bad++; console.log(a.stderr || `${f}: Node did not end`); continue }
    const b = spawnSync(engine, [...more, f], {encoding: 'utf8', timeout: 60000, env: {...process.env, ASAN_OPTIONS: 'detect_leaks=0'}});
    const x = a.stdout.split('\n'), y = b.stdout.split('\n');
    let i = 0;
    while (i < x.length && x[i] === y[i]) i++;
    if (i < x.length || x.length != y.length || b.stderr || b.signal) {
        bad++;
        console.log(`${f}:${i + 1}: node   ${x[i]}\n${f}:${i + 1}: engine ${y[i]}${b.signal ? ' ' + b.signal : ''}\n${b.stderr.slice(0, 1500)}`);
    }
}
console.log(`${files.length - bad} of ${files.length} the same`);
process.exit(bad ? 1 : 0);
