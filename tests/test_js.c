/* The browser's JavaScript parser: what its nodes say about small pieces and about the samples in
 * tests/data/js, what it refuses, and that hostile or cut sources and too few nodes stay harmless.
 * Each source lies in an allocation of its own, so the sanitizer sees a read behind it. */
#include "js/print.h"
#include "test.h"

enum { ROOM = 1 << 17 };
static js_node_t nodes[ROOM];

static char *padded(const char *text, size_t size)
{
    size_t whole = (size + JS_PAD + 15) & ~(size_t)15;
    char *src = aligned_alloc(16, whole);
    memcpy(src, text, size);
    memset(src + size, 0, whole - size);
    return src;
}

/* The source that the nodes of `text` stand for, or the error and its place. For the caller. */
static char *printed(const char *text, size_t size, bool module)
{
    char *src = padded(text, size), *made;
    size_t length;
    FILE *out = open_memstream(&made, &length);
    js_t j;
    if (js_parse(&j, src, size, nodes, ROOM, module)) {
        js_print_t w = {.out = out,
                        .src = src,
                        .size = size,
                        .room = nodes + j.count,
                        .left = ROOM - j.count,
                        .module = module};
        js_print(&w, &nodes[j.count - 1]);
        j.error = w.error;
        j.error_at = w.error_at;
    }
    fclose(out);
    if (j.error)
        sprintf(made = realloc(made, 100), "%s at %u", j.error, j.error_at);
    free(src);
    return made;
}

static void expect(const char *text, const char *want, bool module)
{
    char *made = printed(text, strlen(text), module);
    if (strcmp(made, want))
        printf("%s\n  gives %s\n  want  %s\n", text, made, want);
    CHECK(!strcmp(made, want));
    free(made);
}

static void test_values(void)
{
    static const char *const pairs[][2] = {
        {"a+b*c-d", "((a + (b * c)) - d);"},
        {"a**b**c*-d", "((a ** (b ** c)) * (- d));"},
        {"a<b==c>>1&d", "(((a < b) == (c >> 1)) & d);"},
        {"a||b&&c|d^e&f", "(a || (b && (c | (d ^ (e & f)))));"},
        {"a??b??c", "(a ?? b ?? c);"},
        {"a=b+=c?d:e=f", "(a=(b+=(c?d:(e=f))));"},
        {"!a instanceof b in c", "(((! a) instanceof b) in c);"},
        {"typeof a.b+ +c- -d", "(((typeof a.b) + (+ c)) - (- d));"},
        {"a++ +b\nc\n++d", "((a++) + b);\nc;\n(++d);"},
        {"(a,b),c", "((a,b),c);"},
        {"a?.b.c[d]?.(e).f", "a?.b.c[d]?.(e).f;"},
        {"(a?.b).c=1", "((a?.b).c=1);"},
        {"a?.5:b", "(a?.5:b);"},
        {"new a.b(c).d", "new a.b(c).d;"},
        {"new a().b+new c", "(new a().b + new c());"},
        {"new new a(b)(c)", "new new a(b)(c);"},
        {"a`b${c+d}e${`f`}`.g", "a`b${(c + d)}e${`f`}`.g;"},
        {"[,a,,...b,]", "[,a,,...b];"},
        {"[a,,]", "[a,,];"},
        {"({a,b:c,'d':1,[e+f]:2,...g,h(){},get i(){},set i(j){},async*k(){}})",
         "({a,b:c,'d':1,[(e + f)]:2,...g,h(){},get i(){},set i(j){},async *k(){}});"},
        {"({get,set:1,async(){},static:2,get get(){}})",
         "({get,set:1,async(){},static:2,get get(){}});"},
        {"[a,b.c,{d:e[0]=1}]=f", "([a,b.c,{d:e[0]=1}]=f);"},
        {"({a=1,b:{c=2}={},...d}=e)", "({a=1,b:{c=2}={},...d}=e);"},
        {"a=>b=>a+b", "((a)=>((b)=>(a + b)));"},
        {"(a,{b}=c,...d)=>({})", "((a,{b}=c,...d)=>({}));"},
        {"async a=>await a", "(async (a)=>(await a));"},
        {"async(a,b)=>{await a}", "(async (a,b)=>{(await a);});"},
        {"async(a,b)", "async(a,b);"},
        {"async\n(a)", "async(a);"},
        {"a=function*b(c=1){yield;yield c,yield*d}",
         "(a=function* b(c=1){(yield );\n((yield c),(yield* d));});"},
        {"a=class extends b.c{static d=1;#e;static{f}get[g](){}'h'=#e in i}",
         "(a=class  extends b.c{static d=1;#e;static {f;}get [g](){}'h'=(#e in i);});"},
        {"/[/]\\//g.test(a)/b/c", "(/[/]\\//g.test(a) / b / c);"},
        {"a=b\n/c/g", "(a=(b / c / g));"},
        {"1..a+.5.b+0x1f.c+1e3.d+2n", "(1. .a + .5 .b + 0x1f .c + 1e3 .d + 2n);"},
        {"\\u0061b.\\u{62}+\xc4\x87", "(\\u0061b.\\u{62} + \xc4\x87);"},
        {"a\xc2\xa0=\xe2\x80\xa8"
         "b\xef\xbb\xbf",
         "(a=b);"},
        {"new.target", "new.target;"},
        {"import(a).b", "import(a).b;"},
        {"let=let+of+get", "(let=(let + of + get));"},
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++)
        expect(pairs[i][0], pairs[i][1], false);
}

static void test_statements(void)
{
    static const char *const pairs[][2] = {
        {"", ""},
        {"#!/bin/a\n'use strict';;{}", "'use strict';\n;\n{}"},
        {"var a,b=1,{c,d:[e]}=f", "var a,b=1,{c,d:[e]}=f;"},
        {"let a\nlet\nb", "let a;\nlet b;"},
        {"if(a)b;else if(c)d\nif(e)if(f)g;else h", "if(a)b;else if(c)d;\nif(e)if(f)g;else h;"},
        {"if(a){if(b)c}else d\nif(e);", "if(a){if(b)c;}else d;\nif(e);"},
        {"for(var a=0,b=(c in d);a<b;a++)e", "for(var a=0,b=(c in d);(a < b);(a++))e;"},
        {"for(;;)break\nfor(a in b,c);for(let[d]of e){continue}",
         "for(;;)break ;\nfor(a in (b,c));\nfor(let [d] of e){continue ;}"},
        {"a:for(const b of c)for(d.e in f)break a", "a:for(const b of c)for(d.e in f)break a;"},
        {"do a\nwhile(b)c", "do a;while(b);\nc;"},
        {"while(a)with(b)c", "while(a)with(b)c;"},
        {"switch(a){case b:case c:d;break;default:e}",
         "switch(a){case b:case c:d;break ;default:e;}"},
        {"try{a}catch{b}try{}catch({c}){}finally{d}",
         "try{a;}catch{b;}\ntry{}catch({c}){}finally{d;}"},
        {"function a(b,...[c]){return\nb}async function*d(){for await(e of f);}",
         "function a(b,...[c]){return ;\nb;}\nasync function* d(){for await(e of f);}"},
        {"class a{b(){return super.b/1}}/}/.c", "class a{b(){return (super.b / 1);}}\n/}/.c;"},
        {"throw a\n{}/b/", "throw a;\n{}\n/b/;"},
        {"a<!--b\n/*\n*/-->c\nd", "a;\nd;"},
        {"async\nfunction a(){}", "async;\nfunction a(){}"},
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++)
        expect(pairs[i][0], pairs[i][1], false);
    expect("import a,{b as c}from'd';export default class{}export{a};await a",
           "import a,{b as c}from'd';\nexport default class {}\nexport{a};\n(await a);", true);
}

static void test_refused(void)
{
    static const char *const pairs[][2] = {
        {"a b", "no ; here at 2"},
        {"a=", "no value here at 2"},
        {"(a", "no ) here at 2"},
        {"(a,)", "nothing between ( and ) at 4"},
        {"{a=1}=b", "no value here at 5"},
        {"({a=1})", "{a = 1} is not a value at 7"},
        {"f({a=1})", "{a = 1} is not a value at 7"},
        {"a+b=c", "this cannot be set at 3"},
        {"a?.b=c", "this cannot be set at 4"},
        {"++a++", "this cannot be counted at 5"},
        {"-a**b", "-a ** b needs brackets at 2"},
        {"a??b||c", "?? with || or && needs brackets at 4"},
        {"(a.b)=>c", "this cannot be a parameter at 5"},
        {"a\n=>b", "a line ends before => at 2"},
        {"var a.b", "no ; here at 5"},
        {"const a", "no value to declare at 7"},
        {"return", "return outside a function at 0"},
        {"import a from'b'", "import and export are for the top of a module at 0"},
        {"'a", "a string without an end at 0"},
        {"'a\n'", "a string without an end at 0"},
        {"`a${b}", "a template without an end at 5"},
        {"/a", "a regular expression without an end at 0"},
        {"a/*", "a comment without an end at 1"},
        {"function a(){", "a function without an end at 12"},
        {"function a(){\"}", "a function without an end at 12"},
        {"function a(){)}", "a function without an end at 12"},
        {"function a(){b c}", "no ; here at 15"},
        {"3a", "a name right after a number at 0"},
        {"0x", "a number without digits at 0"},
        {"a\\b", "a stray backslash at 0"},
        {"#", "a stray # at 0"},
        {"a}", "a } without its { at 1"},
        {"try{}", "try without catch or finally at 5"},
        {"if(a)let b", "a declaration needs { around it here at 5"},
        {"if(a);else class b{}", "a declaration needs { around it here at 11"},
        {"while(a)function b(){}", "a declaration needs { around it here at 8"},
        {"a:const b=1", "a declaration needs { around it here at 2"},
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++)
        expect(pairs[i][0], pairs[i][1], false);
    expect("{export{a}}", "import and export are for the top of a module at 1", true);
    expect("function a(){export{b}}", "import and export are for the top of a module at 13", true);
    char *made = printed("a\0b", 3, false);
    CHECK(!strcmp(made, "a zero byte at 1"));
    free(made);
}

/* The body is skipped first, and then the slashes in it have to come out as in the whole grammar.
 */
static void test_slashes(void)
{
    static const char *const bodies[] = {"a/b/c",
                                         "a++/b/c",
                                         "a\n/b/c",
                                         "(a)/b/c",
                                         "if(a)/}/.b",
                                         "while(a)/}/.b",
                                         "a.if(b)/c/d",
                                         "[a]/b/c",
                                         "'a'/b/c",
                                         "`a`/b/c",
                                         "1/b/c",
                                         "1./b/c",
                                         "/a/g/b/c",
                                         "return/}/",
                                         "a.return/b/c",
                                         "return{}/b/c",
                                         "return\n{}/}/",
                                         "typeof{}/b/c",
                                         "a={}/b/c",
                                         "(a,{}/b/c)",
                                         "{}/}/",
                                         ";{}/}/",
                                         "a\n{}/}/",
                                         "if(a){}/}/",
                                         "if(a){}else{}/}/",
                                         "do{}while(a)/}/",
                                         "for(;;){}/}/",
                                         "try{}catch{}/}/",
                                         "x:{}/}/.y",
                                         "case_:{}/}/",
                                         "if(a)b:{}/}/",
                                         "switch(a){case 1:{}/}/}",
                                         "switch(a){case b:{}/{/.y}",
                                         "switch(a){default:{}/{/.y}",
                                         "switch(a){case b?c:d:{}/}/}",
                                         "a=b?{c:1}:{}/b/c",
                                         "a=b?c?d:e:{}/b/c",
                                         "a=b?{}:{}/b/c",
                                         "a=b?c:{}/b/c",
                                         "a={b:{}/b/c}",
                                         "a={b,'c':{}/b/c}",
                                         "a={b:{c:{}/b/c}/d/e}",
                                         "a=function(){}/b/c",
                                         "(function(){})/b/c",
                                         "!function(){}/b/c",
                                         "function a(){}/}/",
                                         "async function a(){}/}/",
                                         "a=async function b(){}/b/c",
                                         "a=b=>{}\n/}/",
                                         "class a{}/}/",
                                         "a=class{}/b/c",
                                         "a=class b extends c{}/b/c",
                                         "a=`${{}/b/c}`",
                                         "a=[{}/b/c]",
                                         "/*}*//}/",
                                         "//}\n/}/",
                                         "a/*}*//b/c",
                                         "if(a)/*{*//}/",
                                         "\xc4\x87/b/c",
                                         "\xc4\x87return/b/c",
                                         "\xc2\xa0return/}/",
                                         "a\xe3\x80\x80/b/c",
                                         "class \xc4\x87{}/}/",
                                         "a=function()\xc2\xa0{}/b/c",
                                         "a=\xc2\xa0{}/b/c",
                                         "if\xc2\xa0(a)/}/",
                                         "if(a)\xc2\xa0{}/}/",
                                         "a\xe2\x80\xa8/b/c"};
    for (size_t i = 0; i < sizeof bodies / sizeof *bodies; i++)
        for (int turn = 0; turn < 3; turn++) {
            char text[100];
            sprintf(text,
                    turn == 0   ? "function f(){%s}"
                    : turn == 1 ? "({f(){ %s\n}})"
                                : "function*f(){async()=>{g();%s}}",
                    bodies[i]);
            char *made = printed(text, strlen(text), false);
            if (strstr(made, " at "))
                printf("%s\n  gives %s\n", text, made);
            CHECK(!strstr(made, " at "));
            free(made);
        }
}

/* --- Limits --- */

static char *repeated(const char *head, const char *part, size_t n, const char *tail)
{
    size_t size = strlen(head) + n * strlen(part) + strlen(tail) + 1;
    char *text = malloc(size), *p = stpcpy(text, head);
    while (n--)
        p = stpcpy(p, part);
    strcpy(p, tail);
    return text;
}

static js_t parsed(const char *head, const char *part, size_t n, const char *tail)
{
    char *text = repeated(head, part, n, tail), *src = padded(text, strlen(text));
    js_t j;
    js_parse(&j, src, strlen(text), nodes, ROOM, false);
    free(src);
    free(text);
    j.src = j.end = j.p = j.tok = j.seen = NULL;
    return j;
}

static void test_limits(void)
{
    /* Values take no stack, statements inside each other up to a limit. */
    CHECK(!parsed("", "(", 20000, "a").full);
    CHECK(!parsed("x=", "a?b:", 20000, "c").error);
    CHECK(!parsed("x=", "a=>", 20000, "c").error);
    CHECK(!parsed("x=", "-!", 20000, "c").error);
    CHECK(!parsed("", "if(a);else ", 20000, ";").error);
    CHECK(!parsed("", "a.", 20000, "b").error);
    CHECK(!parsed("x", "[{a:`${b", 1, "}`}]").error);
    js_t j = parsed("", "{", 79, "");
    CHECK(!strcmp(j.error, "no } here") && j.deepest == 79);
    CHECK(!parsed("", "while(a)", 79, ";").error);
    CHECK(!strcmp(parsed("", "while(a)", 80, ";").error, "too deep"));
    CHECK(!strcmp(parsed("", "try{", 80, "").error, "too deep"));
    CHECK(!strcmp(parsed("", "if(a){", 90000 / 6, "").error, "too deep"));
    /* A node has at most 65534 kids. The nodes would last. */
    CHECK(!parsed("[", "0,", 65534, "]").error);
    j = parsed("[", "0,", 65535, "]");
    CHECK(!strcmp(j.error, "the script is too large") && !j.full);
    j = parsed("", "a;", ROOM, "");
    CHECK(!strcmp(j.error, "no room for more nodes") && j.full);
}

/* With any number of nodes the result is the same, or that there are too few. */
static void few_nodes(const char *src, size_t size, bool module)
{
    js_t whole, j;
    bool ok = js_parse(&whole, src, size, nodes, ROOM, module);
    for (uint32_t room = 0; room < whole.count + 64; room += 1 + room / 8) {
        js_node_t *few = malloc((room + !room) * sizeof *few);
        bool same = js_parse(&j, src, size, few, room, module);
        CHECK(same ? ok && j.count == whole.count && !memcmp(few, nodes, j.count * sizeof *few)
                   : j.full ||
                         (!ok && !strcmp(j.error, whole.error) && j.error_at == whole.error_at));
        free(few);
    }
}

/* --- Samples --- */

static char *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("%s is missing\n", path);
        exit(EXIT_FAILURE);
    }
    static char text[1 << 16];
    *size = fread(text, 1, sizeof text, f);
    fclose(f);
    return padded(text, *size);
}

static uint32_t next_random(void)
{
    static uint32_t state = 2463534242u;
    state ^= state << 13;
    state ^= state >> 17;
    return state ^= state << 5;
}

/* js_skip has to find what a reader that knows all the grammar found. */
static uint32_t bodies(const char *src, size_t size, uint32_t from, uint32_t count, bool module)
{
    uint32_t all = 0;
    for (uint32_t i = from; i < from + count; i++) {
        if (nodes[i].kind != N_BODY)
            continue;
        js_t j;
        uint32_t behind = from + count;
        CHECK(src[nodes[i].at] == '{' && src[nodes[i].at + js_body_size(&nodes[i]) - 1] == '}');
        CHECK(js_body(&j, src, size, &nodes[i], nodes[i + 1].kind == N_FUNC ? nodes[i + 1].op : 0,
                      nodes + behind, ROOM - behind, module));
        all += 1 + bodies(src, size, behind, j.count, module);
    }
    return all;
}

static void test_sample(const char *name, bool module, uint32_t functions)
{
    char path[64];
    size_t size;
    snprintf(path, sizeof path, "tests/data/js/%s.js", name);
    char *src = read_file(path, &size);
    js_t j;
    CHECK(js_parse(&j, src, size, nodes, ROOM, module));
    if (j.error)
        printf("%s: %s at %u\n", path, j.error, j.error_at);
    CHECK_EQ(bodies(src, size, 0, j.count, module), functions);
    few_nodes(src, size, module);

    /* What was printed from the nodes means the same, so it prints as itself. */
    char *once = printed(src, size, module), *twice = printed(once, strlen(once), module);
    CHECK(!strcmp(once, twice));
    free(once);
    free(twice);

    /* Cut anywhere, and with bytes changed. Only the sanitizer looks at these. */
    static const char odd[] = "\"'`/\\{}()[]$#\n*<-=\xe2\x80\xa8\xc2\xff";
    for (int turn = 0; turn < 3000; turn++) {
        char *other = padded(src, turn & 1 ? next_random() % size : size);
        size_t length = strlen(other);
        for (uint32_t n = next_random() % 4; n-- && length;)
            other[next_random() % length] = odd[next_random() % (sizeof odd - 1)];
        if (js_parse(&j, other, length, nodes, ROOM, module))
            for (uint32_t i = 0, count = j.count; i < count; i++)
                if (nodes[i].kind == N_BODY)
                    js_body(&j, other, length, &nodes[i], 0, nodes + count, next_random() % 2000,
                            module);
        free(other);
    }
    free(src);
}

/* --- The loops that see every byte --- */

static void test_scan(void)
{
    static const js_set_t set = JS_SET('"', '\\', '\n');
    for (int turn = 0; turn < 2000; turn++) {
        size_t size = next_random() % 100;
        char *src = aligned_alloc(16, (size + 16) & ~(size_t)15);
        for (size_t i = 0; i < ((size + 16) & ~(size_t)15); i++)
            src[i] = next_random() % 20 ? 'a' : "\"\\\n"[next_random() % 3];
        for (size_t from = 0; from <= size + 1; from++) {
            size_t at = from;
            while (at < size && src[at] == 'a')
                at++;
            CHECK(js_find(src + from, src + size, &set) == src + (at < size ? at : size));
        }
        uint16_t masks[8];
        js_index(src, masks, (unsigned)(size / 16));
        for (size_t i = 0; i < (size & ~(size_t)15); i++)
            CHECK_EQ(masks[i / 16] >> (i & 15) & 1, src[i] == '"' || src[i] == '\\');
        free(src);
    }
}

int main(void)
{
    test_scan();
    test_values();
    test_statements();
    test_refused();
    test_slashes();
    test_limits();
    test_sample("page", false, 9);
    test_sample("modern", false, 13);
    test_sample("slashes", false, 12);
    test_sample("module", true, 2);
    TEST_END();
}
