// The functions of strings, arrays, objects and numbers that pages use besides the first ones.
const q = (...a) => print(a.map(x => typeof x === 'string' ? `"${x}"` : Array.isArray(x) ? `[${x}]` : String(x)).join(' '));
q('Hello'.toLowerCase(), 'Hello'.toUpperCase(), 'ZAŻÓŁĆ Ęß'.toLowerCase(), 'zażółć ёжик αβγ'.toUpperCase(), 'ŽŻ'.toLowerCase(), 'Ŀ'.toLowerCase(), 'İx'.length, '😀A'.toLowerCase());
q('  a b\n'.trim(), ' \u00a0x '.trimStart(), ' x '.trimEnd(), '\ufeff \u2003'.trim(), 'x'.trim(), ''.trim());
q('abcabc'.includes('ca'), 'abc'.includes('d'), 'abc'.includes(''), 'abcabc'.includes('a', 4), 'abc'.startsWith('ab'), 'abc'.startsWith('bc', 1), 'abc'.startsWith('abcd'), 'abc'.endsWith('bc'), 'abc'.endsWith('ab', 2), 'abc'.endsWith('xabc'), 'żaż'.endsWith('aż'));
q('abcabc'.lastIndexOf('b'), 'abcabc'.lastIndexOf('b', 3), 'abc'.lastIndexOf('x'), 'abc'.lastIndexOf(''), 'żbżb'.lastIndexOf('b'), 'aaa'.lastIndexOf('aa'));
q('abcdef'.substr(2, 3), 'abcdef'.substr(-2), 'abcdef'.substr(1), 'abc'.substr(5), 'abc'.substr(0, -1), 'abc'.substr(1, 99), 'abc'.substr(-9, 2));
q('ab'.repeat(3), 'ab'.repeat(0), ''.repeat(5), 'ż'.repeat(2), 'a'.concat('b', 1, null), ''.concat(), 'a'.at(0), 'abc'.at(-1), 'abc'.at(5), [1, 2, 3].at(-2));
q('5'.padStart(3, '0'), 'abc'.padStart(2), 'a'.padStart(4), 'a'.padEnd(4, 'xy') + '|', 'a'.padStart(6, 'xyz'), '7'.padStart(3, ''), 'a'.localeCompare('b'), 'b'.localeCompare('a'), 'a'.localeCompare('a'), 'x'.normalize());
q(String.fromCodePoint(97, 0x1f600, 380), String.fromCodePoint(0x1f600).length, String.fromCharCode(0x10041));
q([3, 1, 2].sort(), [10, 9, 1].sort(), [10, 9, 1].sort((a, b) => a - b), ['b', undefined, 'a'].sort(), [5, 1, 4, 2, 3, 0, 9, 7].sort((a, b) => b - a), [].sort(), [1].sort());
const people = [['a', 3], ['b', 1], ['c', 3], ['d', 2], ['e', 1], ['f', 2], ['g', 3]]; q(people.sort((x, y) => x[1] - y[1]).map(p => p[0]), [1, 2, 3, 4, 5].sort(() => 0), ['B', 'a', 'C'].sort(), [true, false].sort());
const many = []; for (let i = 0, x = 7; i < 300; i++) many.push(x = x * 1103515245 % 1000); q(many.slice().sort((a, b) => a - b), many.slice().sort().join('').length);
q([1, 2, 3].find(x => x > 1), [1, 2].find(x => x > 5), [1, 2, 3].findIndex(x => x === 3), [1].findIndex(x => x > 5), [1, 2].some(x => x > 1), [].some(x => 1), [1, 2].every(x => x > 0), [1, 2].every(x => x > 1), [].every(x => 0));
q([1, 2, 1].lastIndexOf(1), [1].lastIndexOf(2), [1, 2, 3].fill(0), [1, 2, 3].fill(9, 1), [1, 2, 3].fill(9, 0, 1), new Array(3).fill('x'), [1, [2, [3, [4]]]].flat().length, [1, [2, [3, [4]]]].flat(Infinity), [1, 2].flatMap(x => [x, x * 2]), [1, 2].flatMap(x => x));
q(Array.from('abc'), Array.from([1, 2], x => x * 2), Array.from({length: 3}, (x, i) => i), Array.from({length: 2, 0: 'a', 1: 'b'}), Array.of(1, 2), Array.from(new Array(2)), Array.from([1, 2].entries()).length);
q(Object.fromEntries([['a', 1], ['b', 2]]).b, Object.keys(Object.fromEntries(Object.entries({x: 1, y: 2}))), Object.getOwnPropertySymbols({[Symbol.iterator]: 1, a: 2}).length, Object.isExtensible({}), Object.isExtensible(Object.freeze({})), Object.isSealed(Object.freeze({})), Object.seal({a: 1}).a, Object.preventExtensions([1]));
q((1.005).toFixed(2), (1.45).toFixed(1), (2.5).toFixed(0), (-2.5).toFixed(), (0.5).toFixed(0), (1.25).toFixed(1), (1e21).toFixed(2), (0).toFixed(2), (-0).toFixed(1), (1.5).toFixed(0), (123.456).toFixed(1), NaN.toFixed(1), (0.000001).toFixed(7), (-1e-7).toFixed(2), (10.235).toFixed(2), (8.345).toFixed(2));
q(Number.isSafeInteger(3), Number.isSafeInteger(2 ** 53), Number.isSafeInteger(1.5), Number.isSafeInteger('3'), Math.log(1), Math.exp(0), Math.log2(8), Math.log10(1000), Math.sin(0), Math.cos(0), Math.atan2(1, 1).toFixed(5), Math.hypot(3, 4), Math.imul(0xffffffff, 5), Math.imul(0x12345678, 0x9abcdef0), Math.atan(1).toFixed(5));
q(Symbol.for('a') === Symbol.for('a'), Symbol.for('a') === Symbol('a'), Symbol.for('a') === Symbol.for('b'), String(Symbol.for('iterator')), Symbol.for('a').description, {[Symbol.for('k')]: 5}[Symbol.for('k')]);
for (const x of [123.456, 0.000123, 1234567, 0, -1.5, NaN, Infinity, 1e-7, 99.99, 5e-324, 0.5, 2.5]) q(x.toPrecision(3), x.toPrecision(1), x.toPrecision(), x.toPrecision(21));
q(Math.tan(1).toFixed(9), Math.asin(1), Math.acos(-1), Math.asin(2), Math.acos(0.5).toFixed(9), Math.asin(-0.3).toFixed(9));
for (const f of [() => 'a'.repeat(-1), () => (1).toFixed(101), () => Array.from(null), () => 'a'.repeat(Infinity), () => ''.trim.call(null)]) try { q(f()) } catch (e) { q(e.name) }
print((0.1).toFixed(20), (1e20).toFixed(3), (9.995).toFixed(2), (-0.05).toFixed(1), (0).toFixed(3), (2 ** 69).toFixed(1), (999.5).toPrecision(3), (5e-324).toPrecision(30), (1.7976931348623157e308).toPrecision(100), (0).toPrecision(4), (-123456).toPrecision(2));
