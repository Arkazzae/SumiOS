// Regular expressions and what strings do with them.
const show = m => m && [m.index, ...m.map(x => x === undefined ? '-' : `<${x}>`)].join(' ');
const t = (re, ...s) => print(String(re), ...s.map(s => show(re.exec(s))));
t(/a/, 'a', 'bab', 'xyz'); t(/abc/i, 'xABc', 'ab'); t(/^a|b$/, 'ab', 'cb', 'bc'); t(/a*/, 'aaa', 'b'); t(/a+?/, 'aaa');
t(/a{2}/, 'aaa'); t(/a{2,}/, 'aaaa'); t(/a{1,2}b/, 'aaab'); t(/a{1,2}?/, 'aaab'); t(/a{,2}/, 'a{,2}'); t(/x{a/, 'x{a'); t(/a{0}b/, 'ab');
t(/(a)(b)?/, 'ab', 'ac'); t(/(?:(a)|b)*/, 'ab', 'aba'); t(/(a*)*/, 'b', 'aab'); t(/(a*)+/, 'b'); t(/(?:a?)*?b/, 'aab'); t(/(z)((a+)?(b+)?(c))*/, 'zaacbbbcac');
t(/(a|ab)(c|bcd)(d*)/, 'abcd'); t(/(\w+)\s(\w+)/, 'hello big world'); t(/^(?:\+|-)?\d+$/, '-42', '4x'); t(/((a{1,2}){2})+/, 'aaaaaaa'); t(/(?:ab|cd){2,3}x/, 'ababcdx', 'abx');
t(/[a-c]+/, 'xxabcd'); t(/[^a-c]+/, 'abxyzc'); t(/[\d.,-]+/, 'a1.5-2,x'); t(/[\w-]+/, '%a-b_c%'); t(/[]/, 'a'); t(/[^]/, '\n'); t(/[a-]/, '-'); t(/[\]\\]/, '\\', ']'); t(/[\b]/, '\b');
t(/./, '\n', '\u2028x'); t(/./s, '\n'); t(/^b/m, 'a\nb'); t(/a$/m, 'a\nb'); t(/^b$/m, 'a\rb\r\n'); t(/^(.*?):[ \t]*([^\r\n]*)$/mg, 'a: 1\r\nb: 2\r\n'); t(/a$/, 'a\nb'); t(/\bfoo\b/, 'a foo b', 'afoo'); t(/\Boo/, 'foo'); t(/\s\S/, 'a \u00a0b');
t(/(?=a)a/, 'ba'); t(/a(?!b)/, 'abac'); t(/(?=(a+))a*b\1/, 'baaabac'); t(/(?!foo)...$/, 'barfoo', 'foobar'); t(/(?=(a))?b/, 'ab'); t(/(.)\1/, 'abccd'); t(/\1(a)/, 'aa'); t(/(a\1)/, 'a');
t(/\u0041\x42\t\n\//, 'AB\t\n/'); t(/\0/, 'a\0'); t(/[\u0100-\u017f]+/, 'zażółć'); t(/ż/i, 'Ż'); t(/[a-ż]/i, 'Ż'); t(/Ж+/i, 'жЖ'); t(/\u{61}/u, 'a'); t(/^.$/u, '😀'); t(/😀+/u, 'x😀😀'); t(/\ud83d\ude00/, 'a😀');
t(/"(?:[^"\\]|\\.)*"/, 'x "a\\"b" y'); t(/<(\w+)[^>]*>(.*?)<\/\1>/, '<p class="a">hi<b>x</b></p>'); t(/^(?:https?:)?\/\/([^/:?#]+)(:\d+)?([^?#]*)(\?[^#]*)?(#.*)?$/, 'https://a.b.c:80/d/e?f=g#h'); t(/(?<year>\d{4})-(?<m>\d\d)/, 'on 2026-12-31');
t(/(a+)+$/, 'aaaaaaaaaaaaaaa'); t(/^(a+)+$/, 'aaaaaaaaaab'); t(/(?:a|a)*b/, 'aaab'); t(/(x+x+)+y/, 'xxxxxy'); t(/a|ab|abc/, 'abc'); t(/(?:)/, 'a'); t(/|a/, 'a'); t(/()|a/, 'a'); t(/(|a)+/, 'aa'); t(/(?:a*?)*?c/, 'aac');
const g = /a(.)/g; print(g.lastIndex, show(g.exec('abacad')), g.lastIndex, show(g.exec('abacad')), g.lastIndex, g.test('ab'), g.lastIndex, g.test('ab'), g.lastIndex, g.test('ab'));
const y = /b/y; print(y.test('ab'), y.lastIndex); y.lastIndex = 1; print(y.test('ab'), y.lastIndex);
print('abcabc'.match(/b/).index, 'abcabc'.match(/b/g), 'abc'.match(/x/), 'abc'.match(/x/g), 'a.b'.match('.')[0], 'aXbX'.match(/x/gi).length, 'ab'.match(/(?:)/g).length, 'żółw'.match(/./g).join('|'));
print('a-b-c'.replace('-', '+'), 'a-b-c'.replace(/-/g, '+'), 'a-b-c'.replaceAll('-', '+'), 'abc'.replace(/(b)(c)/, '[$2$1$$$&$3$0]'), 'abc'.replace(/b/, () => '$&'), 'x'.replace('x', '$&$&'), 'aa'.replace(/a/g, (m, i, s) => m + i + s));
print('abc'.replace(/(?:)/g, '-'), 'żaż'.replace(/a/, '[$&]'), 'John Smith'.replace(/(\w+)\s(\w+)/, '$2, $1'), 'abcdefghijkl'.replace(/(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)(k)/, '$1-$9'), 'a'.replace(/(a)/, '$10$x'), 'aaa'.replace(/a/g, ''), 'a'.replace('b', 'c'), 'a'.replace(/a/, undefined));
print('  x y '.replace(/^\s+|\s+$/g, ''), 'some-css-name'.replace(/-([a-z])/g, (x, c) => c.charCodeAt(0)), 'x<y&z'.replace(/[<&]/g, c => ({'<': '&lt;', '&': '&amp;'})[c]), 'abc'.replace(/./g, (c, i) => i ? c : ''));
print('a1b22c'.split(/\d+/), 'a1b2c'.split(/(\d)/), 'abc'.split(/(?:)/), ''.split(/x/).length, ''.split(/(?:)/).length, 'a, b,c'.split(/\s*,\s*/, 2), 'ab'.split(/(x)?/).length, ',a,'.split(/,/).length, 'a1b'.split(/(1)(2)?/).length);
print('abc'.search(/c/), 'abc'.search(/x/), 'abc'.search('b'), [...'a1b2'.matchAll(/([a-z])(\d)/g)].map(m => m[1] + m[2] + m.index), [...'aba'.matchAll('a')].length);
const r = new RegExp('a.b', 'gi'); print(r.source.length, r.flags, r.global, r.ignoreCase, r.multiline, r instanceof RegExp, typeof r, Object.prototype.toString.call(r), String(new RegExp('')), new RegExp(/x/g).flags, new RegExp(/x/g, 'i').flags, RegExp('\\d').test('5'));
for (const [p, f] of [['('], [')'], ['a**'], ['*'], ['[a'], ['a', 'gg'], ['a', 'q'], ['a{2,1}'], ['\\'], ['(?'], ['(?<a'], ['+a'], ['^*']]) try { new RegExp(p, f); print('no error', p) } catch (e) { print(e.name, p) }
const loops = []; for (let i = 0; i < 3; i++) loops.push(/q/g); loops[0].lastIndex = 5; print(loops[0] === loops[1], loops.map(x => x.lastIndex));
let long = 'x'; for (let i = 0; i < 10; i++) long += long; print(/x*y/.test(long + 'y'), /.*z/.test(long.slice(0, 500)), long.replace(/x/g, 'yy').length, long.match(/x{10}/g).length, /(?:x|y)*$/.exec(long.slice(0, 1000))[0].length);
print(/[\s\S]*end/.exec('a\nb end c')[0].length, /^[\w.+-]+@[\w-]+\.[\w.]+$/.test('some.one+x@mail.example.org'), /^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec('#FFaa09').slice(1), '2026-12-31T10:20'.match(/^(\d{4})-(\d\d)-(\d\d)T(\d\d):(\d\d)(?::(\d\d))?/).slice(1));
const piece = 'ab'.repeat(60) + 'c'; print('xby'.replace('b', piece + '-' + piece), 'x' .concat(piece, piece, 'y').replace(piece + piece, '<$&>'), (piece + piece).replace(/c/g, piece).length, 'b'.replace(/b/, '$&' + piece + '$&'), piece.concat(piece).split(piece).length, (piece + 'x').match(new RegExp(piece + 'x'))[0].length, (piece + piece).replaceAll(piece, '').length);
