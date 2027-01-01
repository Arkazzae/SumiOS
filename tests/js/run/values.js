// Numbers, strings, truths and what they turn into.
print(0, -0, 1 / -0, 0.1 + 0.2, 1e21, 1e-7, 123456789012, 5e-324, 1.7976931348623157e308);
print(1 / 3, 100, 1e100, 0xff, 0b101, 0o17, 1_000, .5, 5., 1e3);
print(7 % 3, -7 % 3, 7 % -3, 5.5 % 2, -4 % 2, 1 % 0, 2 ** 10, 2 ** -1, (-2) ** 3, 1 / 0, -1 / 0);
print(1073741823 + 1, -1073741824 - 1, 1073741823 * 2, 46341 * 46341, 65536 * 65536, 2147483647 + 1);
print(5 / 2, 6 / 2, -6 / 2, 0 / 5, 0 / -5, 1e9 * 1e9, 3 * -0, 0 * -3);
print(1 | 2, 5 & 3, 5 ^ 3, ~5, ~~3.7, -1 >>> 0, -1 >> 1, 1 << 31, 1 << 32, 2147483648 | 0, 4294967295 | 0);
print(1e10 | 0, NaN | 0, 5 >> 1, -5 >>> 28, 1.9 << 1, '5' * '2', '5' + 2, 5 + '2', '5' - 2, +'', +' 12 ', +'0x1f', +'1e3', +'a', +'.5', +'5.', +'-Infinity');
print(null + 1, undefined + 1, true + 1, 'a' + null, 'a' + undefined, 'a' + true, [] + [], [] + {}, [1, 2] + 3, {} + 'x');
print(1 < 2, 'a' < 'b', 'a' < 'B', '10' < '9', 10 < '9', null >= 0, undefined >= 0, NaN < NaN, NaN >= NaN, 'a' < 1);
print(1 == '1', 0 == '', null == undefined, null == 0, NaN == NaN, '1' === 1, [] == '', [1] == 1, true == 1, true == '1', 'a' == 'a');
print(typeof 1, typeof 'a', typeof undefined, typeof null, typeof {}, typeof [], typeof print, typeof class {}, typeof Symbol(), typeof missing, typeof Math, typeof Object);
print(!0, !1, !'', !'a', !null, !NaN, !!{}, !![], void 0, !'0');
print('abc'.length, 'zażółć'.length, '😀'.length, '😀'[0].length, '😀'.charCodeAt(0), '😀'.charCodeAt(1), 'abc'[1], 'abc'[5], 'zażółć'[2], 'zażółć'.charCodeAt(3));
print('a\tb\x41\u0042\u{1F600}\101\0'.length, 'line\
next', "it's", 'q"q', `a
b`, `${1}${'x'}${[1, 2]}`, `\``, '\u{61}');
print('\ud83d' + '\ude00' === '😀', ('\ud83d' + '\ude00').length, 'a' + '\ud83d' + '\ude00' + 'b');
print([1, 2, 3], [1, [2, [3, 4]], null, undefined, 5], [,], [, ,].length, [1, , 3].length, {}, function () {}.length, ((a, b) => 1).length);
let i = 5;
print(i++, i, ++i, i--, --i, i += 3, i -= 1, i *= 2, i /= 4, i %= 3, i **= 3, i <<= 2, i >>= 1, i |= 9, i &= 12, i ^= 5, i >>>= 1);
let s = '5';
print(s++, s, typeof s, -s, +'3' + +'4', - -'7');
let u, n = null, z = 0;
print(u ?? 'd', n ?? 'e', z ?? 'f', z || 'g', z && 'h', 1 && 2, 1 || 2, u?.a, n?.a.b.c, u?.[1], u?.(), ({a: {b: 7}}).a?.b, ({a: 1}).b?.c.d.e());
u ??= 4; n ||= 5; z &&= 6;
print(u, n, z);
print(1, 2, (3, 4), (1, 2, 3));
print(0 || null || 'x', (0, 'y'), 1 ? 2 : 3, 0 ? 2 : '' ? 4 : 5);
print(String(Symbol('q')), String(null), String([null, undefined, 1]), String({}), Number('12px'), Number(null), Number(undefined), Number([5]), Number([1, 2]), Number(true), Boolean(''), Boolean('0'));
print((25).toString(2), (255).toString(16), (0.5).toString(2), (-255).toString(36), (0.1).toString(3), (123456).toString(36), (1 / 3).toString(2));
print(parseInt('12abc'), parseInt('0x1F'), parseInt('z', 36), parseInt(''), parseInt('-7.9'), parseInt('101', 2), parseFloat('3.14abc'), parseFloat('.5e1x'), parseFloat('x'), parseInt('9007199254740993'), parseInt(null), parseFloat('-Infinityx'));
print(0.1, 0.7 + 0.1, 1.005 * 1000, 4.35 * 100, 1.1 + 2.2, 123e-20, 1e300 * 10, 0.000001, 0.0000001, 123456789.123456789, 4.9e-324, 2.2250738585072014e-308);
print(Math.round(2.5), Math.round(-2.5), Math.round(-0.2), Math.max(), Math.min(1, 2, -3), Math.max(1, NaN, 3), Math.floor(-1.5), Math.trunc(-1.5), Math.sign(-3), Math.abs(-5.5), Math.sqrt(2), Math.pow(2, 0.5), Math.PI, Math.E);
print([-0,0,-0.2,-0.5,-0.50001,0.49999999999999994,0.5,-1.5,2.5,1e300,NaN,4503599627370497,-4503599627370495.5].map(x => 1/Math.round(x)), [-0,-0.7,0.2].map(x => 1/Math.trunc(x)), [-0.2,-0].map(x=>1/Math.ceil(x)), 1/Math.sign(-0), 1/Math.max(-0,0), 1/Math.min(0,-0), 1/Math.abs(-0), 1/Math.floor(-0));
print([2, 1].map(function (x) {return.5 * x}).join(), (() => {return-.5})(), typeof.5, (function () {return.5.toFixed(0)})());
