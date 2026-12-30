/* What Sushi does with data: against vectors of the standards, against Python's zlib and OpenSSL with
 * tests/sushi_vectors.py, and with inputs that are cut, wrong or too long. */
#include "../apps/sushi/ops.h"

#include <math.h>
#include <string.h>

#include "test.h"

static uint8_t work[DATA_MAX];

/* Runs a step with an input and an output of exactly their sizes, so that the sanitizer sees a byte
 * read or written too far. The caller frees `*out`. */
static int run(const step_t *step, const void *in, size_t n, size_t cap, uint8_t **out, int *bad)
{
    uint8_t *data = malloc(n + !n);
    *out = malloc(cap + !cap);
    memcpy(data, in, n);
    *bad = 12345;
    int r = op_run(step, data, n, *out, cap, bad);
    if (r != OP_REFUSED ? *bad != -1 : *bad < -1 || *bad >= (int)n + !n) {
        printf("%s gives %d and the place %d of %zu bytes\n", op_info[step->op].word, r, *bad, n);
        test_failures++;
    }
    CHECK(r >= OP_TOO_LONG && r <= (int)cap);
    free(data);
    return r;
}

/* The result, also with exactly enough room and with one byte too few. */
static void same(const step_t *step, const void *in, size_t n, const void *want, int length)
{
    uint8_t *out;
    int bad, r = run(step, in, n, DATA_MAX, &out, &bad);
    if (r != length || (r > 0 && memcmp(out, want, (size_t)r))) {
        printf("%s of %zu bytes, \"%.*s\": %d, want %d\n  got  \"%.*s\"\n  want \"%.*s\"\n",
               op_info[step->op].word, n, n < 200 ? (int)n : 200, (const char *)in, r, length,
               r > 0 ? r : 0, (const char *)out, length > 0 ? length : 0, (const char *)want);
        test_failures++;
    }
    free(out);
    if (length <= 0)
        return;
    r = run(step, in, n, (size_t)length, &out, &bad);
    CHECK(r == length && !memcmp(out, want, (size_t)r));
    free(out);
    CHECK_EQ(run(step, in, n, (size_t)length - 1, &out, &bad), OP_TOO_LONG);
    free(out);
}

static step_t step_of(int op, int shift, const char *key)
{
    step_t s = {.op = (uint8_t)op, .shift = (int8_t)shift};
    strcpy(s.key, key);
    return s;
}

static void gives(int op, const char *in, const char *want)
{
    step_t s = step_of(op, 0, "");
    same(&s, in, strlen(in), want, (int)strlen(want));
}

static void with_key(int op, const char *key, const char *in, const char *want)
{
    step_t s = step_of(op, 0, key);
    same(&s, in, strlen(in), want, (int)strlen(want));
}

/* Refused, and at which byte. */
static void breaks(int op, const char *in, int place)
{
    step_t s = step_of(op, 0, "");
    uint8_t *out;
    int bad, r = run(&s, in, strlen(in), DATA_MAX, &out, &bad);
    if (r != OP_REFUSED || bad != place) {
        printf("%s of \"%s\" gives %d and the place %d, want a refusal at %d\n", op_info[op].word, in, r, bad,
               place);
        test_failures++;
    }
    free(out);
}

/* --- The standards --- */

static void hash_of(int op, const char *in, size_t n, int times, const char *want)
{
    sum_t s;
    char hex[129];
    CHECK(sum_start(&s, op));
    for (int i = 0; i < times; i++)
        sum_add(&s, (const uint8_t *)in, n);
    CHECK_EQ(sum_end(&s, hex), strlen(want));
    CHECK(!strcmp(hex, want));
    if (times == 1)
        gives(op, in, want);
}

static void standard_hashes(void)
{
    static const char *const md5[][2] = { /* RFC 1321, A.5 */
        {"", "d41d8cd98f00b204e9800998ecf8427e"},
        {"a", "0cc175b9c0f1b6a831c399e269772661"},
        {"abc", "900150983cd24fb0d6963f7d28e17f72"},
        {"message digest", "f96b697d7cb7938d525a2f31aaf161d0"},
        {"abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"},
        {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f"},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890",
         "57edf4a22be3c955ac49da2e2107b67a"},
    };
    for (size_t i = 0; i < sizeof md5 / sizeof *md5; i++)
        hash_of(MD5, md5[i][0], strlen(md5[i][0]), 1, md5[i][1]);

    /* RFC 3174, 7.3 and RFC 6234, 8.5 */
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const char *four = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrs"
                       "mnopqrstnopqrstu";
    const char *eight = "0123456701234567012345670123456701234567012345670123456701234567";
    hash_of(SHA1, "abc", 3, 1, "a9993e364706816aba3e25717850c26c9cd0d89d");
    hash_of(SHA1, two, 56, 1, "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    hash_of(SHA1, "a", 1, 1000000, "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
    hash_of(SHA1, eight, 64, 10, "dea356a2cddd90c7a7ecedc5ebb563934f460452");
    hash_of(SHA256, "abc", 3, 1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    hash_of(SHA256, two, 56, 1, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    hash_of(SHA256, "a", 1, 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    hash_of(SHA256, eight, 64, 10, "594847328451bdfa85056225462cc1d867d877fb388df0ce35f25ab5562bfbb5");
    hash_of(SHA512, "abc", 3, 1,
            "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
            "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    hash_of(SHA512, four, 112, 1,
            "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
            "501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909");
    hash_of(SHA512, "a", 1, 1000000,
            "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973eb"
            "de0ff244877ea60a4cb0432ce577c31beb009c5c2c49aa2e4eadb217ad8cc09b");
    hash_of(SHA512, eight, 64, 10,
            "89d05ba632c699c31231ded4ffc127d5a894dad412c0e024db872d1abd2ba814"
            "1a0f85072a9be1e2aa04cf33c765cb510813a39cd5a84c4acaa64d3f3fb7bae9");
    gives(CRC32, "123456789", "cbf43926"); /* The check value every description of it has. */
    sum_t s;
    CHECK(!sum_start(&s, HMAC_SHA256) && !sum_start(&s, JSON) && !sum_start(&s, OPS));

    /* RFC 4231, the cases whose key fits. */
    char key[KEY_MAX + 1] = {0}, data[51] = {0};
    memset(key, 0x0b, 20);
    with_key(HMAC_SHA256, key, "Hi There", "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    with_key(HMAC_SHA256, "Jefe", "what do ya want for nothing?",
             "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    memset(key, 0xaa, 20);
    memset(data, 0xdd, 50);
    with_key(HMAC_SHA256, key, data, "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
    for (int i = 0; i < 25; i++)
        key[i] = (char)(i + 1);
    memset(data, 0xcd, 50);
    with_key(HMAC_SHA256, key, data, "82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b");
}

/* A file is read in pieces of any size, and the sum is the same. */
static void sums_in_pieces(void)
{
    for (int i = 0; i < DATA_MAX; i++)
        work[i] = (uint8_t)(i * 7 + i / 256);
    for (int op = CRC32; op <= SHA512; op++) {
        for (size_t piece = 1; piece < 300; piece += piece < 140 ? 1 : 37) {
            sum_t whole, parts;
            char a[129], b[129];
            sum_start(&whole, op);
            sum_add(&whole, work, 1500);
            sum_start(&parts, op);
            for (size_t at = 0; at < 1500; at += piece)
                sum_add(&parts, work + at, 1500 - at < piece ? 1500 - at : piece);
            CHECK_EQ(sum_end(&whole, a), sum_end(&parts, b));
            CHECK(!strcmp(a, b));
        }
    }
}

static void standard_codes(void)
{
    static const char *const rows[][4] = { /* RFC 4648, 10 */
        {"f", "Zg==", "MY======", "66"},
        {"fo", "Zm8=", "MZXQ====", "666f"},
        {"foo", "Zm9v", "MZXW6===", "666f6f"},
        {"foob", "Zm9vYg==", "MZXW6YQ=", "666f6f62"},
        {"fooba", "Zm9vYmE=", "MZXW6YTB", "666f6f6261"},
        {"foobar", "Zm9vYmFy", "MZXW6YTBOI======", "666f6f626172"},
    };
    for (int i = 0; i < 6; i++) {
        for (int k = 0; k < 3; k++) {
            gives(TO_BASE64 + 2 * k, rows[i][0], rows[i][k + 1]);
            gives(FROM_BASE64 + 2 * k, rows[i][k + 1], rows[i][0]);
        }
    }
    /* RFC 7519, 3.1. Its JSON has line ends inside, which one line has not. */
    gives(JWT,
          "eyJ0eXAiOiJKV1QiLA0KICJhbGciOiJIUzI1NiJ9."
          "eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ."
          "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk\n",
          "{\"header\":{\"typ\":\"JWT\",\"alg\":\"HS256\"},"
          "\"payload\":{\"iss\":\"joe\",\"exp\":1300819380,\"http://example.com/is_root\":true}}");
    /* 6.1, a token without a signature. */
    gives(JWT, "eyJhbGciOiJub25lIn0.eyJpc3MiOiJqb2UifQ.", "{\"header\":{\"alg\":\"none\"},\"payload\":{\"iss\":\"joe\"}}");
}

/* --- Each operation on its own --- */

static void coded_texts(void)
{
    gives(FROM_BASE64, " Zm9v\r\n YmE = \n", "fooba");
    gives(FROM_BASE64, "_-8", "\xff\xef");
    breaks(FROM_BASE64, "Zm9v!mFy", 4);
    breaks(FROM_BASE64, "Zg==Zg==", 4);
    breaks(FROM_BASE64, "Zm9v=", 4);
    breaks(FROM_BASE64, "Zg===", 4);
    breaks(FROM_BASE64, "Zm9vY", 4);
    breaks(FROM_BASE64, "Zm9vYh==", 5); /* The bits behind the last byte are not zeros. */
    breaks(FROM_BASE64, "=", 0);
    breaks(FROM_BASE64, "  ", 0);
    gives(FROM_BASE32, "mzxw 6ytb\noi", "foobar");
    breaks(FROM_BASE32, "MZXW1YTB", 4);
    breaks(FROM_BASE32, "MZXW6Y", 5);
    breaks(FROM_BASE32, "MZ", 1);
    breaks(FROM_BASE32, "MY=======", 8);
    gives(FROM_HEX, "0x48 0x69\n\\x21,2C:20 0X6f6b", "Hi!, ok");
    breaks(FROM_HEX, "48 6", 3);
    breaks(FROM_HEX, "4 86", 0);
    breaks(FROM_HEX, "48zz", 2);
    breaks(FROM_HEX, "4z", 1);
    breaks(FROM_HEX, "48 0x", 4);
    breaks(FROM_HEX, " : ", 0);
    gives(TO_HEX, "\xc4\x85!", "c48521");
    gives(FROM_BINARY, "0100100001101001 00100001", "Hi!");
    gives(TO_BINARY, "Hi", "01001000 01101001");
    breaks(FROM_BINARY, "01001000 0110", 9);
    breaks(FROM_BINARY, "0100 1000", 0);
    breaks(FROM_BINARY, "01002000", 4);
    gives(FROM_URL, "a+b%20c%2B%c4%85", "a b c+ą");
    breaks(FROM_URL, "ab%2", 2);
    breaks(FROM_URL, "ab%zz", 2);
    breaks(FROM_URL, "%", 0);
    gives(TO_URL, "Zażółć-_.~/?", "Za%C5%BC%C3%B3%C5%82%C4%87-_.~%2F%3F");
    gives(FROM_HTML, "&lt;b&gt; &amp;amp; &quot;&apos;&nbsp;&#261;&#x105;&#X1F600;", "<b> &amp; \"'\xc2\xa0ąą😀");
    gives(FROM_HTML, "&copy; &lt &; &#; &#x; &#xd800; &#1114112; &#99999999999999; &#0; & &#12a;",
          "&copy; &lt &; &#; &#x; &#xd800; &#1114112; &#99999999999999; &#0; & &#12a;");
    gives(TO_HTML, "<a href=\"x\">'&'</a>", "&lt;a href=&quot;x&quot;&gt;&#39;&amp;&#39;&lt;/a&gt;");
    gives(FROM_ESCAPES, "za\\u017c\\u00F3\\u0142\\u0107 \\ud83d\\ude00\\n\\t\\r\\\"\\\\\\/ \\xc4\\x85", "zażółć 😀\n\t\r\"\\/ ą");
    breaks(FROM_ESCAPES, "ab\\q", 2);
    breaks(FROM_ESCAPES, "ab\\", 2);
    breaks(FROM_ESCAPES, "a\\u12g4", 1);
    breaks(FROM_ESCAPES, "a\\u123", 1);
    breaks(FROM_ESCAPES, "a\\x1", 1);
    breaks(FROM_ESCAPES, "\\ud83d", 0);
    breaks(FROM_ESCAPES, "\\ude00", 0);
    breaks(FROM_ESCAPES, "\\ud83d\\u0041", 0);
}

static void morse(void)
{
    gives(TO_MORSE, "SOS, Ala ma\nkota?", "... --- ... --..-- / .- .-.. .- / -- .- / -.- --- - .- ..--..");
    gives(FROM_MORSE, "... --- ...  / .-/.-..", "SOS A L");
    gives(TO_MORSE, "żółć ĄĘŃŚŹ", "--..- ---. .-..- -.-.. / .-.- ..-.. --.-- ...-... --..-.");
    gives(FROM_MORSE, "--..- ---. .-..- -.-..\n.-.- ..-.. --.-- ...-... --..-.", "ŻÓŁĆ ĄĘŃŚŹ");
    /* ITU-R M.1677-1, 1.1. */
    static const char *const codes[] = {
        "A.-", "B-...", "C-.-.", "D-..", "E.", "F..-.", "G--.", "H....", "I..", "J.---", "K-.-", "L.-..",
        "M--", "N-.", "O---", "P.--.", "Q--.-", "R.-.", "S...", "T-", "U..-", "V...-", "W.--", "X-..-",
        "Y-.--", "Z--..", "1.----", "2..---", "3...--", "4....-", "5.....", "6-....", "7--...", "8---..",
        "9----.", "0-----", "..-.-.-", ",--..--", ":---...", "?..--..", "'.----.", "--....-", "/-..-.",
        "(-.--.", ")-.--.-", "\".-..-.", "=-...-", "+.-.-.", "@.--.-.",
    };
    for (size_t i = 0; i < sizeof codes / sizeof *codes; i++) {
        char sign[2] = {codes[i][0], 0};
        gives(TO_MORSE, sign, codes[i] + 1);
        gives(FROM_MORSE, codes[i] + 1, sign);
    }
    breaks(TO_MORSE, "ab ж", 3);
    breaks(TO_MORSE, "a\xff", 1);
    breaks(TO_MORSE, " \n", 0);
    breaks(FROM_MORSE, ".- ........ .-", 3);
    breaks(FROM_MORSE, ".- ..--", 3);
    breaks(FROM_MORSE, ".- .x", 4);
    breaks(FROM_MORSE, "/ /", 0);
}

static void ciphers(void)
{
    step_t s = step_of(CAESAR, 13, "");
    same(&s, "Hello, Żuk 7z", 14, "Uryyb, Żhx 7m", 14);
    s.shift = 3;
    same(&s, "xyz XYZ", 7, "abc ABC", 7);
    s.shift = -3; /* The interface says 1 to 25, but nothing may break with another. */
    same(&s, "abc ABC", 7, "xyz XYZ", 7);
    with_key(TO_VIGENERE, "LEMON", "attackatdawn", "lxfopvefrnhr");
    with_key(FROM_VIGENERE, "l e-m o n", "LXFOPV ef rnhr!", "ATTACK at dawn!");
    with_key(XOR, "K", "abc", "*)(");
    step_t x = step_of(XOR, 0, "ab");
    same(&x, "ab\0", 3, "\0\0a", 3);
    gives(ATBASH, "Abc xyZ 1ą", "Zyx cbA 1ą");
    uint8_t *out;
    int bad;
    static const struct {
        int op;
        const char *key;
    } none[] = {{XOR, ""}, {HMAC_SHA256, ""}, {TO_VIGENERE, ""}, {TO_VIGENERE, "12 żó"}, {FROM_VIGENERE, "7"}};
    for (int i = 0; i < 5; i++) {
        s = step_of(none[i].op, 0, none[i].key);
        CHECK_EQ(run(&s, "text", 4, 100, &out, &bad), OP_REFUSED);
        CHECK_EQ(bad, -1);
        free(out);
    }
}

static void json(void)
{
    gives(JSON, "{\"a\":[1,-2.50e+3,{}],\"b\":[],\"\\u0105\":\"x\\\"y  z\",\"c\":null}",
          "{\n  \"a\": [\n    1,\n    -2.50e+3,\n    {}\n  ],\n  \"b\": [],\n  \"\\u0105\": \"x\\\"y  z\",\n"
          "  \"c\": null\n}");
    gives(JSON_SMALL, " [ 1 , [ ] , { } , \" a \" , true ] \n", "[1,[],{},\" a \",true]");
    gives(JSON, "0", "0");
    static const struct {
        const char *in;
        int place;
    } wrong[] = {
        {"[1,]", 3}, {"[,1]", 1}, {"{\"a\" 1}", 5}, {"{\"a\":1,}", 7}, {"{a:1}", 1}, {"[1 2]", 3},
        {"[1}", 2}, {"{\"a\":1]", 6}, {"[1]]", 3}, {"01", 1}, {"[-]", 2}, {"[1.]", 3}, {"[.5]", 1},
        {"[1e]", 3}, {"[+1]", 1}, {"[tru]", 4}, {"[nul", -1}, {"[1", -1}, {"[", -1}, {"\"abc", -1},
        {"\"a\\x\"", 3}, {"\"\\u12g4\"", 5}, {"\"a\tb\"", 2}, {"\"\xc4\"", 1}, {"\"\xed\xa0\x80\"", 1},
        {"{\"a\":1 \"b\":2}", 7}, {"NaN", 0}, {"['a']", 1}, {"[1] x", 4}, {" ", -1}, {"-", -1}, {"{\"a\"}", 4},
    };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        breaks(JSON, wrong[i].in, wrong[i].place);
        breaks(JSON_SMALL, wrong[i].in, wrong[i].place);
    }
    char deep[70] = {0};
    memset(deep, '[', 32);
    memset(deep + 32, ']', 32);
    gives(JSON_SMALL, deep, deep);
    memset(deep, '[', 33);
    memset(deep + 33, ']', 33);
    breaks(JSON_SMALL, deep, 32);

    breaks(JWT, "eyJhbGciOiJub25lIn0.eyJpc3MiOiJqb2UifQ", -1);
    breaks(JWT, "eyJhbGciOiJub25lIn0.eyJpc3MiOiJqb2UifQ..", 39);
    breaks(JWT, "eyJhbGciOiJub25lIn0.eyJpc3MiOiJqb2UifQ==.", 38);
    breaks(JWT, "eyJhbGciOiJub25lIn0.WzFd.", 20);  /* [1] is no object. */
    breaks(JWT, "eyJhbGciOiJub25lIn0..", 20);
    breaks(JWT, "e30.eyJhIjoxLH0.", 13);           /* {"a":1,} */
}

static void lines(void)
{
    gives(SORT, "pear\napple\nfig\napple", "apple\napple\nfig\npear");
    gives(SORT, "b\r\na\r\n", "a\nb\n");
    gives(SORT, "b\n\na", "\na\nb");
    gives(SORT, "\n\n\n", "\n\n\n");
    gives(SORT, "ab\na\nB\n", "B\na\nab\n");
    gives(UNIQUE, "b\na\nb\n\nc\n\na", "b\na\n\nc");
    gives(UNIQUE, "x\r\ny\nx\n", "x\ny\n");
    gives(REVERSE, "kot ąż€😀", "😀€żą tok");
    gives(REVERSE, "a\xff\xc4", "\xc4\xff" "a");
    gives(UPPER, "zażółć gęślą, ёжик ÿ ß", "ZAŻÓŁĆ GĘŚLĄ, ЁЖИК Ÿ ß");
    gives(LOWER, "ZAŻÓŁĆ GĘŚLĄ, ЁЖИК Ÿ", "zażółć gęślą, ёжик ÿ");
    gives(COUNT, "Ala ma\nkota ż", "characters 13\nwords 4\nlines 2\nbytes 14\nentropy 3.32");
    gives(COUNT, "aaaa\n", "characters 5\nwords 1\nlines 1\nbytes 5\nentropy 0.72");
    gives(COUNT, "\xff\xff", "characters 2\nwords 1\nlines 1\nbytes 2\nentropy 0.00");
}

static void links(void)
{
    gives(LINKS,
          "See https://example.com/a?b=1&c=(2), (http://pl.wikipedia.org/wiki/Kot_(zwierzę)). Mail: "
          "jan.kowalski+x@poczta.example.pl, <anna@example.com>; WWW.Example.org! 10.0.0.1, 192.168.1.77/26 "
          "and https://example.com/a?b=1&c=(2) again. „ola@example.com”",
          "https://example.com/a?b=1&c=(2)\nhttp://pl.wikipedia.org/wiki/Kot_(zwierzę)\n"
          "jan.kowalski+x@poczta.example.pl\nanna@example.com\nWWW.Example.org\n10.0.0.1\n192.168.1.77\n"
          "ola@example.com");
    gives(LINKS, "8.8.8.8-8.8.4.4 1.2.3.4.", "8.8.8.8\n8.8.4.4\n1.2.3.4");
    static const char *const none[] = {
        "nothing here", "a@b", "@example.com", "a@", "żabka@", "1.2.3", "1.2.3.4.5", "256.1.1.1", "01.2.3.4",
        "v1.2.3.4", "http://", "www.", "https:// x", "a.@b.pl", "a@.pl", "a@b.c", "a@b.12",
    };
    for (size_t i = 0; i < sizeof none / sizeof *none; i++)
        breaks(LINKS, none[i], -1);
}

static void numbers(void)
{
    gives(DATE, "1767225600", "2026-01-01 00:00:00 UTC");
    gives(DATE, " 1767225600123\n", "2026-01-01 00:00:00 UTC");
    gives(DATE, "0", "1970-01-01 00:00:00 UTC");
    gives(DATE, "-1", "1969-12-31 23:59:59 UTC");
    gives(DATE, "-14182940000", "1520-07-24 14:26:40 UTC");
    gives(DATE, "-62135596800", "0001-01-01 00:00:00 UTC");
    gives(DATE, "253402300799999", "9999-12-31 23:59:59 UTC");
    breaks(DATE, "253402300800000", 14);
    breaks(DATE, "-62135596801", 0);
    breaks(DATE, "99999999999999999999", 14);
    breaks(DATE, "12a", 2);
    breaks(DATE, "-", 0);
    gives(SECONDS, "2026-01-01 00:00:00 UTC", "1767225600");
    gives(SECONDS, "2026-01-01T02:00:00+02:00", "1767225600");
    gives(SECONDS, "2025-12-31T19:30-0430", "1767225600");
    gives(SECONDS, "2026-01-01T00:00:00.999Z", "1767225600");
    gives(SECONDS, "2024-02-29", "1709164800");
    gives(SECONDS, "1969-12-31 23:59:59", "-1");
    breaks(SECONDS, "2025-02-29", 8);
    breaks(SECONDS, "1900-02-29", 8);
    breaks(SECONDS, "2026-13-01", 5);
    breaks(SECONDS, "2026-04-31", 8);
    breaks(SECONDS, "2026-04-00", 8);
    breaks(SECONDS, "0000-01-01", 0);
    breaks(SECONDS, "2026-01-01 24:00", 11);
    breaks(SECONDS, "2026-01-01 23:60", 14);
    breaks(SECONDS, "2026-01-01 23:59:60", 17);
    breaks(SECONDS, "2026-01-01 23:59 CET", 17);
    breaks(SECONDS, "2026-1-01", 6);
    breaks(SECONDS, "2026-01", -1);
    breaks(SECONDS, "2026-01-01 23", -1);
    gives(BASES, "255", "dec 255\nhex ff\noct 377\nbin 11111111");
    gives(BASES, " 0XfF ", "dec 255\nhex ff\noct 377\nbin 11111111");
    gives(BASES, "0b101", "dec 5\nhex 5\noct 5\nbin 101");
    gives(BASES, "0o17", "dec 15\nhex f\noct 17\nbin 1111");
    gives(BASES, "-10", "dec -10\nhex -a\noct -12\nbin -1010");
    gives(BASES, "18446744073709551615",
          "dec 18446744073709551615\nhex ffffffffffffffff\noct 1777777777777777777777\n"
          "bin 1111111111111111111111111111111111111111111111111111111111111111");
    breaks(BASES, "18446744073709551616", 19);
    breaks(BASES, "0x", 1);
    breaks(BASES, "0b12", 3);
    breaks(BASES, "0z1", 1);
    breaks(BASES, "1.5", 1);
    breaks(BASES, "12 13", 2);
}

static void sums(void)
{
    gives(SUM, "bread 4.50, milk 3.20 and 12,99 for cheese", "count 3\nsum 20.69\nmean 6.896667\nmin 3.2\nmax 12.99");
    gives(SUM, "0.1 0.2", "count 2\nsum 0.3\nmean 0.15\nmin 0.1\nmax 0.2");
    gives(SUM, "-5 5 -0", "count 3\nsum 0\nmean 0\nmin -5\nmax 5");
    gives(SUM, "1,2,3", "count 3\nsum 6\nmean 2\nmin 1\nmax 3");
    gives(SUM, "1.5,2.5", "count 2\nsum 4\nmean 2\nmin 1.5\nmax 2.5");
    gives(SUM, "1,234,567.89", "count 1\nsum 1234567.89\nmean 1234567.89\nmin 1234567.89\nmax 1234567.89");
    gives(SUM, "-1.234,50", "count 1\nsum -1234.5\nmean -1234.5\nmin -1234.5\nmax -1234.5");
    gives(SUM, "192.168.1.1", "count 4\nsum 362\nmean 90.5\nmin 1\nmax 192");
    gives(SUM, "2026-12-29 a-5 x7", "count 5\nsum 2079\nmean 415.8\nmin 5\nmax 2026");
    gives(SUM, "1000000000000000000000 0.000000000000000001 -1000000000000000000000",
          "count 3\nsum 0.000000000000000001\nmean 0\nmin -1000000000000000000000\nmax 1000000000000000000000");
    gives(SUM, "-1 -1 -3", "count 3\nsum -5\nmean -1.666667\nmin -3\nmax -1");
    breaks(SUM, "no numbers", -1);
    breaks(SUM, "a 1234567890123456789012345678901234567", 2);
    char many[257 * 2 + 1];
    for (int i = 0; i < 257; i++)
        memcpy(many + 2 * i, "1 ", 3);
    breaks(SUM, many, 512);
    many[512] = '\0';
    gives(SUM, many, "count 256\nsum 256\nmean 1\nmin 1\nmax 1");
}

/* Spaces between groups of three digits, as Polish and Russian write large numbers. */
#define NB "\xc2\xa0"
#define NARROW "\xe2\x80\xaf"
static void spaced_sums(void)
{
    static const struct {
        const char *in, *count, *sum;
    } rows[] = {
        {"1 234,50", "1", "1234.5"},
        {"12 345 678.90", "1", "12345678.9"},
        {"1 250,00 zł 2 300,50 zł", "2", "3550.5"},
        {"-1 234,50", "1", "-1234.5"},
        {"100,00 -1 234,50.", "2", "-1134.5"},
        {"5 1 234,50", "2", "1239.5"},
        {"1 234,50 200", "2", "1434.5"},
        /* Lists. */
        {"5 250", "2", "255"},
        {"1 234", "2", "235"},
        {"3 125,5", "2", "128.5"},
        {"3 125,500", "2", "128.5"},
        {"1 234,", "2", "235"},
        {"1 234,5", "2", "235.5"},
        {"1 23,50", "2", "24.5"},
        {"1 2345,50", "2", "2346.5"},
        {"1234 567,50", "2", "1801.5"},
        {"1  234,50", "2", "235.5"},
        {"1\n234,50", "2", "235.5"},
        {"1 234,50,60", "4", "345"},
        /* A no-break space needs no decimals. */
        {"1" NB "234", "1", "1234"},
        {"1" NARROW "234" NB "567", "1", "1234567"},
        {"-12" NB "345", "1", "-12345"},
        {"1" NB "234,5 6", "2", "1240.5"},
        {"1" NARROW "234.567", "1", "1234.567"},
        {"100 123" NB "456", "2", "123556"},
        {"1" NB "234 567", "2", "1801"},
        {"1" NB "234,1" NB "235", "2", "2469"},
        {"1" NB "23", "2", "24"},
        {"1" NB "2345", "2", "2346"},
        {"1234" NB "567", "2", "1801"},
        {"1" NB, "1", "1"},
        {"1" NB "234" NB, "1", "1234"},
        {"zł" NB "-5" NARROW "-6", "2", "-11"},
        /* The end of a word, a date, a time or a range is no group. */
        {"A4 210,00", "2", "214"},
        {"zł4 210,00", "2", "214"},
        {"ж4 210,00", "2", "214"},
        {"2026-12-29 125,50", "4", "2192.5"},
        {"12:30 125,50", "3", "167.5"},
        {"29/12 125,50", "3", "166.5"},
        {"10-12 500,00", "3", "522"},
        {"29.12 125,50", "2", "154.62"},
        {"12:30" NB "125", "3", "167"},
        {"A4" NARROW "210,00", "2", "214"},
        {"12:30 1 125,50", "3", "1167.5"},
        {"kwota:1 234,50", "1", "1234.5"},
        {"(1 234,50)", "1", "1234.5"},
        {"€1 234,50 $2 000,00", "2", "3234.5"},
        {"5 -1 234,50", "2", "-1229.5"},
        {":1 234,50 -1" NB "234", "2", "0.5"},
    };
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        step_t s = step_of(SUM, 0, "");
        char want[80];
        uint8_t *out;
        size_t n = strlen(rows[i].in);
        int bad, r = run(&s, rows[i].in, n, DATA_MAX, &out, &bad);
        int length = snprintf(want, sizeof want, "count %s\nsum %s\n", rows[i].count, rows[i].sum);
        if (r < length || memcmp(out, want, (size_t)length)) {
            printf("sum of \"%s\": \"%.*s\", want \"%s\"\n", rows[i].in, r > 0 ? r : 0, (char *)out, want);
            test_failures++;
        }
        free(out);
        for (size_t cut = 0; cut < n; cut++) { /* Every edge of the data, for the sanitizer. */
            run(&s, rows[i].in, cut, DATA_MAX, &out, &bad);
            free(out);
        }
    }
    /* A bank statement: the parts of the dates and times on their own, and five amounts. */
    gives(SUM, "2026-12-29 1 234,50\n"
               "2026-12-28 125,50\n"
               "2026-12-27 -89,99\n"
               "2026-12-24 12:30 -2 300,00\n"
               "2026-12-01 12 345,67\n",
          "count 22\nsum 21656.68\nmean 984.394545\nmin -2300\nmax 12345.67");
    /* 36 digits fit, 39 do not. */
    gives(SUM, "123" NB "456" NB "789" NB "123" NB "456" NB "789" NB "123" NB "456" NB "789" NB "123" NB "456" NB "789",
          "count 1\nsum 123456789123456789123456789123456789\nmean 123456789123456789123456789123456789\n"
          "min 123456789123456789123456789123456789\nmax 123456789123456789123456789123456789");
    breaks(SUM, "x 123" NB "456" NB "789" NB "123" NB "456" NB "789" NB "123" NB "456" NB "789" NB "123" NB "456" NB
                "789" NB "123", 2);
}

static void systems(void)
{
    gives(SUBNET, "192.168.1.77/26",
          "network 192.168.1.64\nbroadcast 192.168.1.127\nfirst 192.168.1.65\nlast 192.168.1.126\n"
          "mask 255.255.255.192\nhosts 62");
    gives(SUBNET, "10.0.0.1/31",
          "network 10.0.0.0\nbroadcast -\nfirst 10.0.0.0\nlast 10.0.0.1\nmask 255.255.255.254\nhosts 2");
    gives(SUBNET, "10.0.0.1/32",
          "network 10.0.0.1\nbroadcast -\nfirst 10.0.0.1\nlast 10.0.0.1\nmask 255.255.255.255\nhosts 1");
    gives(SUBNET, "1.2.3.4/0",
          "network 0.0.0.0\nbroadcast 255.255.255.255\nfirst 0.0.0.1\nlast 255.255.255.254\nmask 0.0.0.0\n"
          "hosts 4294967294");
    breaks(SUBNET, "192.168.1.300/24", 10);
    breaks(SUBNET, "192.168.1.1/33", 12);
    breaks(SUBNET, "192.168.1.1", -1);
    breaks(SUBNET, "192.168.1", -1);
    breaks(SUBNET, "192.168.1.1/24x", 14);
    gives(CHMOD, "755", "rwxr-xr-x");
    gives(CHMOD, "4755", "rwsr-xr-x");
    gives(CHMOD, "7000", "--S--S--T");
    gives(CHMOD, "drwxr-xr-x", "755");
    gives(CHMOD, "rwsr-xr-x", "4755");
    gives(CHMOD, "-rw-r--r-T\n", "1644");
    breaks(CHMOD, "758", 2);
    breaks(CHMOD, "75", -1);
    breaks(CHMOD, "07755", 4);
    breaks(CHMOD, "rwxr-xr-", -1);
    breaks(CHMOD, "rwxrwxrws", 8);
    breaks(CHMOD, "xrwxrwxrwx", 0);
    gives(LUHN, "4539 1488 0343 6467", "valid");
    gives(LUHN, "7992-7398-710", "invalid, last digit should be 3");
    gives(LUHN, "79927398713", "valid");
    breaks(LUHN, "7", -1);
    breaks(LUHN, "79927398a13", 8);
    breaks(LUHN, "000000000000000000000000000000000", 32);
}

/* --- Against Python --- */

static void vectors(void)
{
    FILE *f = fopen(SUSHI_VECTORS, "rb");
    CHECK(f);
    if (!f)
        return;
    static uint8_t in[1 << 17], want[DATA_MAX];
    int seen[OPS] = {0}, refused[OPS] = {0};
    uint8_t head[12];
    while (fread(head, 1, sizeof head, f) == sizeof head) {
        uint32_t n;
        int32_t length;
        memcpy(&n, head + 4, 4);
        memcpy(&length, head + 8, 4);
        step_t s = {.op = head[0], .shift = (int8_t)head[1]};
        if (head[0] >= OPS || head[2] > KEY_MAX || n > sizeof in || length > DATA_MAX) {
            CHECK(!"a broken file of vectors");
            break;
        }
        size_t body = fread(s.key, 1, head[2], f) + fread(in, 1, n, f);
        if (length > 0)
            body += fread(want, 1, (size_t)length, f);
        CHECK_EQ(body, head[2] + n + (length > 0 ? (size_t)length : 0));
        same(&s, in, n, want, length);
        seen[s.op]++;
        refused[s.op] += length == OP_REFUSED;
        if (test_failures > 20)
            break;
    }
    fclose(f);
    CHECK(seen[GUNZIP] > 10000 && refused[GUNZIP] > 3000);
    CHECK(refused[JSON] > 500 && refused[FROM_BASE64] > 500 && seen[SORT] > 100 && seen[SUM] > 1000);
    for (int op = CRC32; op <= HMAC_SHA256; op++)
        CHECK(seen[op] > 300);
}

/* --- Whatever comes in --- */

static uint32_t state = 2463534242;

static uint32_t next(void)
{
    state ^= state << 13;
    state ^= state >> 17;
    return state ^= state << 5;
}

/* An input that each operation takes, for the ones that take only some. */
static const char *const good[OPS] = {
    [FROM_BASE64] = "Wmljaw+/", [FROM_BASE32] = "MZXW6YTB", [FROM_HEX] = "0x41:42", [FROM_BINARY] = "01000001 01000010",
    [FROM_URL] = "a%20b", [FROM_HTML] = "a&lt;b&#x105;", [FROM_MORSE] = ".- / -...", [TO_MORSE] = "Ala ł",
    [FROM_ESCAPES] = "a\\ud83d\\ude00\\x41\\n", [JSON] = "{\"a\":[1.5e3,true,\"\\u0105ą\"]}",
    [JSON_SMALL] = "{\"a\":[1.5e3,true,\"\\u0105ą\"]}", [JWT] = "eyJhbGciOiJub25lIn0.eyJpc3MiOiJqb2UifQ.AAAA",
    [LINKS] = "x https://a.pl/(b) c@d.pl 1.2.3.4", [DATE] = "-1767225600", [SECONDS] = "2026-01-01T00:00:00.5+02:00",
    [BASES] = "0xff", [SUM] = "1,234.5 -7,5 1.2.3", [SUBNET] = "10.1.2.3/20", [CHMOD] = "drwxr-sr-t",
    [LUHN] = "4539 1488-03",
};

/* Runs the step alone and with one byte too few, and checks what op_run promises. */
static void survives(const step_t *s, const uint8_t *in, size_t n)
{
    uint8_t *out, *again;
    int bad, r = run(s, in, n, DATA_MAX, &out, &bad);
    if (!n && op_info[s->op].kind != HASH)
        CHECK_EQ(r, OP_REFUSED);
    if (r > 0) {
        CHECK_EQ(run(s, in, n, (size_t)r, &again, &bad), r);
        CHECK(!memcmp(out, again, (size_t)r));
        free(again);
        CHECK_EQ(run(s, in, n, (size_t)r - 1, &again, &bad), OP_TOO_LONG);
        free(again);
    }
    free(out);
}

static void anything(void)
{
    uint8_t in[600];
    for (int op = 0; op < OPS; op++) {
        step_t s = step_of(op, 5, op_info[op].parameter == KEY ? "kluczą" : "");
        for (int c = 0; c < 256; c++) {
            uint8_t one = (uint8_t)c;
            survives(&s, &one, 1);
            for (int k = 0; k < 40; k++)
                in[k] = (uint8_t)c;
            survives(&s, in, 40);
        }
        const char *text = good[op] ? good[op] : "Zażółć\r\ngęślą 12\n\n\xff\xc4";
        size_t n = strlen(text);
        uint8_t *out;
        int bad;
        CHECK(run(&s, text, n, DATA_MAX, &out, &bad) > 0 || op == GUNZIP);
        free(out);
        for (size_t cut = 0; cut <= n; cut++) {
            survives(&s, (const uint8_t *)text, cut);
            survives(&s, (const uint8_t *)text + cut, n - cut);
        }
        for (size_t at = 0; at < n; at++) { /* Every byte value at every place. */
            memcpy(in, text, n);
            for (int c = 0; c < 256; c++) {
                in[at] = (uint8_t)c;
                survives(&s, in, n);
            }
        }
        for (int i = 0; i < 400; i++) { /* Pieces of good inputs, and noise. */
            size_t length = 0;
            while (length < 500 && next() % 12) {
                const char *part = good[next() % OPS];
                part = part ? part : "a\n";
                size_t from = next() % strlen(part), size = next() % (strlen(part) - from + 1);
                memcpy(in + length, part + from, size);
                length += size;
                if (next() % 4 == 0)
                    in[length++] = (uint8_t)next();
            }
            survives(&s, in, length);
        }
    }
    /* The largest input there is. */
    static uint8_t large[DATA_MAX];
    for (int kind = 0; kind < 6; kind++) {
        for (size_t i = 0; i < sizeof large; i++)
            large[i] = kind == 0 ? (uint8_t)next() : (uint8_t)"\n(1a["[kind - 1];
        for (int op = 0; op < OPS; op++) {
            step_t s = step_of(op, 5, op_info[op].parameter == KEY ? "k" : "");
            survives(&s, large, sizeof large);
        }
    }
    step_t s = {.op = OPS};
    int bad;
    CHECK_EQ(op_run(&s, in, 1, work, 10, &bad), OP_REFUSED);
}

/* gzip data cut at every place is refused, and says that there is no wrong byte. */
static void cut_gzip(void)
{
    static const uint8_t whole[] = {
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0xcb, 0x48, 0xcd, 0xc9,
        0xc9, 0x57, 0xc8, 0x40, 0x27, 0x01, 0xe3, 0x51, 0x3d, 0x8d, 0x17, 0x00, 0x00, 0x00,
    };
    step_t s = {.op = GUNZIP};
    uint8_t *out;
    int bad;
    same(&s, whole, sizeof whole, "hello hello hello hello", 23);
    for (size_t n = 1; n < sizeof whole; n++) {
        CHECK_EQ(run(&s, whole, n, 100, &out, &bad), OP_REFUSED);
        CHECK_EQ(bad, -1);
        free(out);
    }
    uint8_t twice[2 * sizeof whole];
    memcpy(twice, whole, sizeof whole);
    memcpy(twice + sizeof whole, whole, sizeof whole);
    same(&s, twice, sizeof twice, "hello hello hello hellohello hello hello hello", 46);
}

static void texts(void)
{
    CHECK(op_text((const uint8_t *)"Zażółć\n\t\r😀", 17));
    static const char *const wrong[] = {"", "\x01", "a\x7f", "\xc0\x80", "\xc1\xbf", "\xe0\x80\x80", "\xed\xa0\x80",
                                        "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xc4", "\xe2\x82",
                                        "\x85", "\xc2\x85", "\xc4z"};
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++)
        CHECK(!op_text((const uint8_t *)wrong[i], strlen(wrong[i])));
    CHECK(op_text((const uint8_t *)"\xef\xbf\xbf\xf4\x8f\xbf\xbf\xc2\xa0\xe0\xa0\x80", 12));
    CHECK(!op_text((const uint8_t *)"a\0b", 3));
}

/* --- Recipes --- */

static void recipes(void)
{
    char line[400];
    step_t s[STEPS_MAX];
    const char *text = "from-base64 gunzip -upper caesar=13 xor=a%20b";
    CHECK_EQ(recipe_read(text, strlen(text), s), 5);
    CHECK(s[0].op == FROM_BASE64 && s[1].op == GUNZIP && s[2].op == UPPER && s[3].op == CAESAR && s[4].op == XOR);
    CHECK(!s[0].off && s[2].off && !s[3].off);
    CHECK_EQ(s[3].shift, 13);
    CHECK(!strcmp(s[4].key, "a b"));
    CHECK_EQ(recipe_write(s, 5, line, sizeof line), strlen(text));
    CHECK(!strcmp(line, text));
    CHECK_EQ(recipe_write(s, 5, line, strlen(text) + 1), strlen(text));
    CHECK_EQ(recipe_write(s, 5, line, strlen(text)), 0);
    CHECK_EQ(line[0], 0);
    CHECK_EQ(recipe_write(s, 0, line, sizeof line), 0);

    for (int op = 0; op < OPS; op++) { /* Every step there is, off and on, with every shift and byte. */
        const op_info_t *info = &op_info[op];
        CHECK(info->word && info->word[0] && strlen(info->glyph) >= 1 && strlen(info->glyph) <= 2);
        CHECK(info->kind < KINDS && info->parameter <= KEY);
        for (const char *c = info->alias; *c; c++)
            CHECK((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == ' ' || *c == '-');
        for (int other = 0; other < op; other++)
            CHECK(strcmp(info->word, op_info[other].word));
        int most = info->parameter == SHIFT ? 25 : info->parameter == KEY ? 254 : 1;
        for (int i = 1; i <= most; i++) {
            step_t one = {.op = (uint8_t)op, .off = i & 1}, back;
            if (info->parameter == SHIFT)
                one.shift = (int8_t)i;
            if (info->parameter == KEY) {
                one.key[0] = 'k';
                one.key[1] = (char)(i < 0x80 ? i : 0xc4);
                one.key[2] = (char)(i < 0x80 ? 0 : 0x80 | (i & 63));
                if ((i < 32 && i != '\n' && i != '\t' && i != '\r') || i == 127) {
                    CHECK_EQ(recipe_write(&one, 1, line, sizeof line), 0);
                    continue;
                }
            }
            size_t n = recipe_write(&one, 1, line, sizeof line);
            CHECK(n && n == strlen(line) && !strchr(line, '\n'));
            CHECK_EQ(recipe_read(line, n, &back), 1);
            CHECK(back.op == one.op && back.off == one.off && back.shift == one.shift && !strcmp(back.key, one.key));
        }
    }
    step_t full = step_of(HMAC_SHA256, 0, "12345678901234567890123456789012"), back;
    CHECK(recipe_write(&full, 1, line, sizeof line));
    CHECK_EQ(recipe_read(line, strlen(line), &back), 1);
    CHECK(!strcmp(back.key, full.key));

    CHECK_EQ(recipe_read("", 0, s), 0);
    CHECK_EQ(recipe_read("  md5   sha1 \r", 14, s), 2);
    CHECK_EQ(recipe_read("md5 md5 md5 md5 md5 md5 md5", 27, s), 7);
    static const char *const wrong[] = {
        "md5 md5 md5 md5 md5 md5 md5 md5", "md6", "MD5", "md", "-", "--md5", "md5=1", "md5=", "caesar", "caesar=",
        "caesar=0", "caesar=26", "caesar=-3", "caesar=3x", "caesar=03", "xor", "xor=", "xor=%", "xor=%00", "xor=a%00b",
        "xor=%ff", "xor=%01", "xor=123456789012345678901234567890123", "=", "md5,sha1", "xor=%C4",
    };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        if (recipe_read(wrong[i], strlen(wrong[i]), s) != -1) {
            printf("the recipe \"%s\" is taken\n", wrong[i]);
            test_failures++;
        }
    }
    step_t bad = {.op = CAESAR};
    CHECK_EQ(recipe_write(&bad, 1, line, sizeof line), 0);
    bad.op = OPS;
    CHECK_EQ(recipe_write(&bad, 1, line, sizeof line), 0);
}

/* --- Guesses --- */

enum { NOTHING = -1 };

static void guess_table(void)
{
    static const struct {
        const char *in;
        int op, shift;
    } rows[] = {
        {"eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJzdWIiOiIxMjMifQ.AAAA", JWT, 0},
        {"{\"a\":1,\"b\":[true,null]}", JSON, 0},
        {"[1,2,3]", JSON, 0},
        {"{\"imię\":\"Ola\"}\n", JSON, 0},
        {"48656c6c6f", FROM_HEX, 0},
        {"48 65 6C 6C 6F", FROM_HEX, 0},
        {"0x48 0x69 0x21", FROM_HEX, 0},
        {"5a61c5bcc3b3c582c4872067c499c59b6cc485", FROM_HEX, 0},
        {"1f8b08000000000002ffcb48cdc9c9070086a6103605000000", FROM_HEX, 0},
        {"01001000 01101001", FROM_BINARY, 0},
        {"0100100001101001", FROM_BINARY, 0},
        {"Za%C5%BC%C3%B3%C5%82%C4%87", FROM_URL, 0},
        {"q=ala+ma%20kota", FROM_URL, 0},
        {"https%3A%2F%2Fexample.com", FROM_URL, 0},
        {"&lt;b&gt;AT&amp;T&lt;/b&gt;", FROM_HTML, 0},
        {"Zie&#324; dobry", FROM_HTML, 0},
        {"za\\u017c\\u00f3\\u0142\\u0107", FROM_ESCAPES, 0},
        {"say \\\"hi\\\"", FROM_ESCAPES, 0},
        {"first line\\nsecond line", FROM_ESCAPES, 0},
        {"\\xc4\\x85", FROM_ESCAPES, 0},
        {"SGVsbG8=", FROM_BASE64, 0},
        {"QWxhIG1hIGtvdGEsIGEga290IG1hIEFsxJku", FROM_BASE64, 0},
        {"0J/RgNC40LLQtdGCLCDQvNC40YA=", FROM_BASE64, 0},
        {"H4sIAAAAAAAC/8tIzcnJBwCGphA2BQAAAA==", FROM_BASE64, 0},
        {"eyJhIjoxfQ==", FROM_BASE64, 0},
        {"QSBsb25nZXIgdGV4dCB0aGF0IGEgbWFpbCBwcm9n\ncmFtIGhhcyBjdXQgaW50byBsaW5lcy4=\n", FROM_BASE64, 0},
        {"SGVsbG8gd29ybGQ", FROM_BASE64, 0},
        {"JBSWY3DPEB3W64TMMQ======", FROM_BASE32, 0},
        {"IFWGCIDNMEQGW33UME======", FROM_BASE32, 0},
        {"... --- ...", FROM_MORSE, 0},
        {".- .-.. .- / -- .- / -.- --- - .-", FROM_MORSE, 0},
        {"1767225600", DATE, 0},
        {"1000000000", DATE, 0},
        {"4102444799\n", DATE, 0},
        {"Gur dhvpx oebja sbk whzcf bire gur ynml qbt", CAESAR, 13},
        {"Jbbq jb xq qeb pqxqflk", CAESAR, 3},
        {"Nyn zn xbgn, n xbg zn cfn", CAESAR, 13},
        {"Lihmdtcfr lbx cnmkh pbxvshkxf gt wphkvn", CAESAR, 7},
        {"Uvżółć bęśgą evźń, ivkdnvł yj ivn rxujmve", CAESAR, 5},
        {"buubdl uif dbtumf bu ebxo", CAESAR, 25},
        {"Mhd lóv mhjnlt n sxl ronsjzmht", CAESAR, 1},
        {"", NOTHING, 0},
        {"a", NOTHING, 0},
        {"Hello", NOTHING, 0},
        {"password", NOTHING, 0},
        {"Password1", NOTHING, 0},
        {"deadbeef", NOTHING, 0},
        {"facade", NOTHING, 0},
        {"cafebabe", NOTHING, 0},
        {"Constantinople", NOTHING, 0},
        {"annotate", NOTHING, 0}, /* This and the next two are readable as Base64, by chance. */
        {"antiacid", NOTHING, 0},
        {"INCONVENIENT", NOTHING, 0},
        {"src\\new\\table", NOTHING, 0},
        {"hasło do sieci", NOTHING, 0},
        {"The quick brown fox jumps over the lazy dog", NOTHING, 0},
        {"Meet me at the station at noon.", NOTHING, 0},
        {"Ala ma kota, a kot ma psa.", NOTHING, 0},
        {"Zażółć gęślą jaźń", NOTHING, 0},
        {"Nie zapomnij kupić chleba i mleka po drodze do domu.", NOTHING, 0},
        {"Don't forget the milk; we're out of it!", NOTHING, 0},
        {"Привет, как дела?", NOTHING, 0},
        {"Не забудь купить хлеб и молоко по дороге домой.", NOTHING, 0},
        {"Встреча в 15:30, комната 12", NOTHING, 0},
        {"Jan Kowalski", NOTHING, 0},
        {"Krzysztof Wojciechowski", NOTHING, 0},
        {"Anna-Maria Nowak", NOTHING, 0},
        {"Siobhan O'Shaughnessy", NOTHING, 0},
        {"Grzegorz Brzeczyszczykiewicz", NOTHING, 0},
        {"Wolfgang Amadeus Mozart", NOTHING, 0},
        {"600123456", NOTHING, 0},
        {"+48 600 123 456", NOTHING, 0},
        {"0048600123456", NOTHING, 0},
        {"(212) 555-0142", NOTHING, 0},
        {"22 620 30 40", NOTHING, 0},
        {"48 60 57 66", NOTHING, 0},
        {"61 1090 1014 0000 0712 1981 2874", NOTHING, 0},
        {"/usr/local/bin/python3", NOTHING, 0},
        {"C:\\new\\table.txt", NOTHING, 0},
        {"C:\\Users\\nowak\\text files\\readme.txt", NOTHING, 0},
        {"\\\\server\\new folder\\notes", NOTHING, 0},
        {"my files\\new\\table.txt", NOTHING, 0},
        {"~/Documents/raport_2026.pdf", NOTHING, 0},
        {"src/components/Button.tsx", NOTHING, 0},
        {"https://example.com/path?a=1&b=2", NOTHING, 0},
        {"2026-12-29", NOTHING, 0},
        {"12:30", NOTHING, 0},
        {"192.168.1.77", NOTHING, 0},
        {"jan@example.com", NOTHING, 0},
        {"00:1a:2b:3c:4d:5e", NOTHING, 0},
        {"5d41402abc4b2a76b9719d911017c592", NOTHING, 0},
        {"550e8400-e29b-41d4-a716-446655440000", NOTHING, 0},
        {"100%", NOTHING, 0},
        {"50% taniej, 20% dla nowych", NOTHING, 0},
        {"Tom & Jerry; the film", NOTHING, 0},
        {"...", NOTHING, 0},
        {"---", NOTHING, 0},
        {"- - -", NOTHING, 0},
        {"[1]", NOTHING, 0},
        {"[x]", NOTHING, 0},
        {"{}", NOTHING, 0},
        {"{name}", NOTHING, 0},
        {"12345678", NOTHING, 0},
        {"0123456789", NOTHING, 0},
        {"3.14159265", NOTHING, 0},
        {"PASSWORD", NOTHING, 0},
        {"NATIONALGEOGRAPHIC", NOTHING, 0},
        {"JavaScript", NOTHING, 0},
        {"getElementById", NOTHING, 0},
        {"sumios-0.1.0-alpha.9", NOTHING, 0},
        {"4102444800", NOTHING, 0},
        {"978307200", NOTHING, 0},
        {"CONTRIBUTING.md", NOTHING, 0},
        {"\\d+\\s*", NOTHING, 0},
        {"x = y == z", NOTHING, 0},
        {"#ff8800", NOTHING, 0},
    };
    size_t n = sizeof rows / sizeof *rows;
    CHECK(n >= 60);
    for (size_t i = 0; i < n; i++) {
        step_t s;
        size_t length = strlen(rows[i].in);
        uint8_t *in = malloc(length + 1);
        memcpy(in, rows[i].in, length);
        bool found = op_guess(in, length, &s, work);
        free(in);
        if (found != (rows[i].op != NOTHING) || (found && (s.op != rows[i].op || s.shift != rows[i].shift))) {
            printf("\"%s\" is guessed as %s %d, want %s %d\n", rows[i].in, found ? op_info[s.op].word : "nothing",
                   found ? s.shift : 0, rows[i].op == NOTHING ? "nothing" : op_info[rows[i].op].word, rows[i].shift);
            test_failures++;
        }
    }
    /* Bytes that are no text. */
    static const uint8_t zlib[] = {
        0x78, 0x9c, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40, 0x27, 0x75, 0x14, 0x12,
        0x15, 0x4a, 0x52, 0x2b, 0x4a, 0x00, 0xb7, 0x14, 0x0b, 0x43,
    };
    step_t s;
    bool found = op_guess(zlib, sizeof zlib, &s, work);
    CHECK(found && s.op == GUNZIP);
    CHECK(!op_guess(zlib, sizeof zlib - 1, &s, work)); /* Cut, so that it does not open. */
    CHECK(!op_guess(zlib, 0, &s, work));
}

/* Whatever is guessed works and gives a text or something packed. */
static void guesses_work(void)
{
    uint8_t in[300];
    for (int i = 0; i < 40000; i++) {
        size_t n = 0;
        const char *part = good[next() % OPS];
        if (part && i % 2) {
            n = strlen(part);
            memcpy(in, part, n);
            in[next() % n] = (uint8_t)next();
        } else {
            for (n = next() % 60; n && i % 3; n--)
                in[n - 1] = (uint8_t)(32 + next() % 95);
            n = i % 3 ? next() % 60 : 0;
        }
        step_t s;
        int bad;
        if (!op_guess(in, n, &s, work))
            continue;
        int r = op_run(&s, in, n, work, sizeof work, &bad);
        CHECK(r > 0 && (op_text(work, (size_t)r) || (work[0] == 0x1f && work[1] == 0x8b) || work[0] == 0x78));
    }
}

/* --- Data out of nothing --- */

static int calls, refuse_at;

static bool source(uint8_t *p, size_t n)
{
    CHECK(n <= 64);
    if (++calls == refuse_at)
        return false;
    while (n--)
        *p++ = (uint8_t)(next() >> 11);
    return true;
}

/* The bytes that a source gives in the order make.c uses them: one that is tried, then zeros. */
static int tried;

static bool one_then_zeros(uint8_t *p, size_t n)
{
    memset(p, 0, n);
    p[n - 1] = (uint8_t)tried;
    return true;
}

static bool stuck(uint8_t *p, size_t n)
{
    memset(p, 255, n);
    return true;
}

/* How far counts are from what is expected, for `n` - 1 degrees of freedom, in standard deviations. */
static double far(const int *seen, const double *want, int n)
{
    double x = 0;
    for (int i = 0; i < n; i++)
        x += (seen[i] - want[i]) * (seen[i] - want[i]) / want[i];
    return (x - (n - 1)) / sqrt(2.0 * (n - 1));
}

static void passwords(void)
{
    static const char *const classes[] = {"ABCDEFGHJKLMNPQRSTUVWXYZ", "abcdefghijkmnopqrstuvwxyz", "23456789",
                                          "!#%+-.:=?@_"};
    enum { TIMES = 20000 };
    for (int k = 0; make_info[PASSWORD].sizes[k]; k++) {
        int size = make_info[PASSWORD].sizes[k], seen[4][25] = {{0}}, total[4] = {0}, first[4] = {0}, last[4] = {0};
        char out[65];
        for (int i = 0; i < TIMES; i++) {
            bool has[4] = {false};
            CHECK_EQ(make_run(PASSWORD, size, source, 0, out, sizeof out), size);
            for (int at = 0; at < size; at++) {
                int c = 0;
                while (c < 4 && !strchr(classes[c], out[at]))
                    c++;
                if (c == 4 || !out[at]) {
                    CHECK(!"a character that is in no class");
                    return;
                }
                has[c] = true;
                total[c]++;
                first[c] += at == 0;
                last[c] += at == size - 1;
                seen[c][strchr(classes[c], out[at]) - classes[c]]++;
            }
            CHECK(has[0] && has[1] && has[2] && has[3]);
        }
        /* How often each class is expected when all passwords with four classes are alike: with the sets
         * of classes that are missing, by inclusion and exclusion. */
        double all = 0, with[4] = {0}, want[4], ends[4];
        for (int missing = 0; missing < 16; missing++) {
            double rest = 68, sign = 1;
            for (int c = 0; c < 4; c++)
                if (missing >> c & 1)
                    rest -= (double)strlen(classes[c]), sign = -sign;
            all += sign * pow(rest / 68, size);
            for (int c = 0; c < 4; c++)
                if (!(missing >> c & 1))
                    with[c] += sign * (double)strlen(classes[c]) / 68 * pow(rest / 68, size - 1);
        }
        for (int c = 0; c < 4; c++) {
            want[c] = TIMES * size * with[c] / all;
            ends[c] = TIMES * with[c] / all;
            double even[25];
            int n = (int)strlen(classes[c]);
            for (int i = 0; i < n; i++)
                even[i] = (double)total[c] / n;
            CHECK(far(seen[c], even, n) < 5);
        }
        CHECK(far(total, want, 4) < 5 && far(first, ends, 4) < 5 && far(last, ends, 4) < 5);
    }
}

static void digits_and_numbers(void)
{
    char out[130];
    for (int k = 0; make_info[PIN].sizes[k]; k++) {
        int size = make_info[PIN].sizes[k], seen[12][10] = {{0}};
        double even[10];
        for (int i = 0; i < 20000; i++) {
            CHECK_EQ(make_run(PIN, size, source, 0, out, sizeof out), size);
            for (int at = 0; at < size; at++) {
                CHECK(out[at] >= '0' && out[at] <= '9');
                seen[at][(out[at] - '0') % 10]++;
            }
        }
        for (int d = 0; d < 10; d++)
            even[d] = 2000;
        for (int at = 0; at < size; at++)
            CHECK(far(seen[at], even, 10) < 5);
    }
    for (int k = 0; make_info[NUMBER].sizes[k]; k++) {
        int size = make_info[NUMBER].sizes[k], seen[101] = {0};
        /* Every byte once: the ones above the last whole round are thrown away, and the zero after
         * them gives 1. All others give each number as often. */
        for (tried = 0; tried < 256; tried++) {
            int n = make_run(NUMBER, size, one_then_zeros, 0, out, sizeof out), v = atoi(out);
            CHECK(n > 0 && n == (int)strlen(out) && v >= 1 && v <= size);
            if (v >= 1 && v <= size)
                seen[v]++;
        }
        for (int v = 1; v <= size; v++)
            CHECK_EQ(seen[v], 256 / size + (v == 1) * (256 % size));
    }
}

static void makes(void)
{
    char out[4000], first[130];
    int ones[128] = {0};
    for (int i = 0; i < 4000; i++) {
        CHECK_EQ(make_run(UUID, 0, source, 0, out, sizeof out), 36);
        CHECK(out[8] == '-' && out[13] == '-' && out[18] == '-' && out[23] == '-' && out[14] == '4');
        CHECK(strchr("89ab", out[19]) && out[19]);
        for (int at = 0, bit = 0; at < 36; at++) {
            if (at == 8 || at == 13 || at == 18 || at == 23)
                continue;
            const char *digit = strchr("0123456789abcdef", out[at]);
            CHECK(digit && *digit);
            int v = digit ? (int)(digit - "0123456789abcdef") : 0;
            for (int k = 3; k >= 0; k--)
                ones[bit++] += v >> k & 1;
        }
    }
    for (int bit = 0; bit < 128; bit++) {
        int fixed = bit == 49 || bit == 64 ? 4000 : bit == 48 || bit == 50 || bit == 51 || bit == 65 ? 0 : -1;
        CHECK(fixed >= 0 ? ones[bit] == fixed : abs(ones[bit] - 2000) < 190); /* 6 deviations */
    }
    for (int k = 0; k < 4; k++) {
        int size = make_info[KEY_HEX].sizes[k];
        CHECK_EQ(size, make_info[KEY_BASE64].sizes[k]);
        for (int make = KEY_HEX; make <= KEY_BASE64; make++) {
            uint32_t keep = state;
            int bad, n = make_run(make, size, source, 0, out, sizeof out);
            step_t s = {.op = make == KEY_HEX ? FROM_HEX : FROM_BASE64};
            CHECK_EQ(n, make == KEY_HEX ? 2 * size : (size + 2) / 3 * 4);
            CHECK_EQ(op_run(&s, (uint8_t *)out, (size_t)n, work, sizeof work, &bad), size);
            state = keep;
            uint8_t again[64];
            source(again, (size_t)size);
            CHECK(!memcmp(work, again, (size_t)size)); /* The bytes of the source, all of them. */
        }
    }
    for (int i = 1; i <= 5; i++) {
        int n = make_run(LOREM, i, NULL, 0, out, sizeof out), gaps = 0;
        CHECK(n > 100 && op_text((uint8_t *)out, (size_t)n) && out[n] == '\0' && out[n - 1] == '.');
        for (const char *p = out; (p = strstr(p, "\n\n")); p++)
            gaps++;
        CHECK_EQ(gaps, i - 1);
        CHECK(!strncmp(out, "Lorem ipsum dolor sit amet", 26));
        CHECK_EQ(make_run(LOREM, i, NULL, 0, out, (size_t)n), n);
        CHECK_EQ(make_run(LOREM, i, NULL, 0, out, (size_t)n - 1), OP_TOO_LONG);
    }
    CHECK_EQ(make_run(NOW, 0, NULL, 1767225600, out, sizeof out), 10);
    CHECK(!strcmp(out, "1767225600"));
    CHECK_EQ(make_run(NOW, 0, NULL, 0, out, sizeof out), -1);
    CHECK_EQ(make_run(MAKES, 0, source, 0, out, sizeof out), -1);

    for (int make = 0; make < MAKES; make++) {
        const make_info_t *info = &make_info[make];
        int size = info->sizes[info->usual];
        CHECK(info->glyph && strlen(info->glyph) <= 2 && !info->sizes[7]);
        if (!info->random)
            continue;
        if (size)
            CHECK_EQ(make_run(make, size + 1, source, 0, out, sizeof out), -1);
        /* No randomness: nothing is given out, whichever call fails. */
        for (refuse_at = 1;; refuse_at++) {
            memset(out, 'x', sizeof out);
            calls = 0;
            int n = make_run(make, size, source, 0, out, sizeof out);
            if (calls < refuse_at)
                break;
            CHECK_EQ(n, -1);
            for (size_t i = 0; i < sizeof out; i++)
                CHECK(out[i] == 'x');
        }
        CHECK(refuse_at > 1);
        refuse_at = 0;
        int n = make_run(make, size, source, 0, first, sizeof first);
        memset(out, 'x', sizeof out);
        CHECK_EQ(make_run(make, size, source, 0, out, 0), OP_TOO_LONG);
        if (n > 3 && make != NUMBER)
            CHECK_EQ(make_run(make, size, source, 0, out, (size_t)n - 1), OP_TOO_LONG);
        CHECK(out[0] == 'x');
    }
    /* A source that is broken ends, and does not turn for ever. */
    CHECK_EQ(make_run(PASSWORD, 20, stuck, 0, out, sizeof out), -1);
    CHECK_EQ(make_run(PIN, 4, stuck, 0, out, sizeof out), -1);
    tried = 0;
    CHECK_EQ(make_run(PASSWORD, 20, one_then_zeros, 0, out, sizeof out), -1);
}

int main(void)
{
    standard_hashes();
    sums_in_pieces();
    standard_codes();
    coded_texts();
    morse();
    ciphers();
    json();
    lines();
    links();
    numbers();
    sums();
    spaced_sums();
    systems();
    texts();
    recipes();
    cut_gzip();
    vectors();
    anything();
    guess_table();
    guesses_work();
    passwords();
    digits_and_numbers();
    makes();
    TEST_END();
}
