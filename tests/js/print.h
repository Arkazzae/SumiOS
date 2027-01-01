/* Nodes as source again, with brackets around each step. test_js.c compares that with what it
 * expects, and compare.js gives it to Node, which has to make the same code of it as of the
 * original. */
#pragma once
#include "js_scan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *out;
    const char *src;
    size_t size;
    js_node_t *room; /* For the bodies of functions. */
    uint32_t left;
    bool module;
    const char *error; /* Of the first body that did not parse. */
    uint32_t error_at;
} js_print_t;

static void js_print(js_print_t *w, const js_node_t *n);

static const char *const js_signs[] = {[JS_NULLISH] = "??",
                                       [JS_OR] = "||",
                                       [JS_AND] = "&&",
                                       [JS_BIT_OR] = "|",
                                       [JS_XOR] = "^",
                                       [JS_BIT_AND] = "&",
                                       [JS_SAME] = "===",
                                       [JS_DIFFERENT] = "!==",
                                       [JS_EQUAL] = "==",
                                       [JS_UNEQUAL] = "!=",
                                       [JS_LESS] = "<",
                                       [JS_MORE] = ">",
                                       [JS_LESS_EQUAL] = "<=",
                                       [JS_MORE_EQUAL] = ">=",
                                       [JS_IN] = "in",
                                       [JS_INSTANCEOF] = "instanceof",
                                       [JS_LEFT] = "<<",
                                       [JS_RIGHT] = ">>",
                                       [JS_RIGHT_ZERO] = ">>>",
                                       [JS_ADD] = "+",
                                       [JS_SUB] = "-",
                                       [JS_MUL] = "*",
                                       [JS_DIV] = "/",
                                       [JS_MOD] = "%",
                                       [JS_POWER] = "**",
                                       [JS_NOT] = "!",
                                       [JS_INVERT] = "~",
                                       [JS_TYPEOF] = "typeof",
                                       [JS_VOID] = "void",
                                       [JS_DELETE] = "delete",
                                       [JS_THIS] = "this",
                                       [JS_NULL] = "null",
                                       [JS_TRUE] = "true",
                                       [JS_FALSE] = "false",
                                       [JS_SUPER] = "super",
                                       [JS_NEW_TARGET] = "new.target",
                                       [JS_IMPORT_META] = "import.meta"};

/* The first node of everything that belongs to `n`. */
static const js_node_t *js_first(const js_node_t *n)
{
    for (uint32_t kids = n->kind == N_BODY ? 0 : n->kids; kids; kids--) {
        n--;
        kids += n->kind == N_BODY ? 0 : n->kids;
    }
    return n;
}

/* The kids of `n`, from the first. The caller frees them. */
static const js_node_t **js_kids(const js_node_t *n)
{
    const js_node_t **kids = malloc((n->kids + 1u) * sizeof *kids), *kid = n - 1;
    for (uint32_t i = n->kids; i--; kid = js_first(kid) - 1)
        kids[i] = kid;
    return kids;
}

/* Whether a byte that is not ASCII begins a space, which ends a name. */
static bool js_space(const char *p)
{
    static const char *const spaces[] = {"\xc2\xa0",     "\xef\xbb\xbf", "\xe1\x9a\x80",
                                         "\xe2\x80\xa8", "\xe2\x80\xa9", "\xe2\x80\xaf",
                                         "\xe2\x81\x9f", "\xe3\x80\x80"};
    for (size_t i = 0; i < sizeof spaces / sizeof *spaces; i++)
        if (!strncmp(p, spaces[i], strlen(spaces[i])))
            return true;
    return !strncmp(p, "\xe2\x80", 2) && (uint8_t)p[2] >= 0x80 && (uint8_t)p[2] <= 0x8a;
}

/* Behind the token of a leaf. */
static const char *js_leaf_end(const js_print_t *w, const js_node_t *n)
{
    const char *p = w->src + n->at, *end = w->src + w->size;
    char quote = *p;
    bool set = false;
    switch (n->kind) {
    case N_STRING:
        for (p++; *p != quote; p++)
            p += *p == '\\';
        return p + 1;
    case N_TEXT:
        for (; *p != '`' && !(*p == '$' && p[1] == '{'); p++)
            p += *p == '\\';
        return p;
    case N_REGEX:
        for (p++; set || *p != '/'; p++) {
            set = *p == '[' || (set && *p != ']');
            p += *p == '\\';
        }
        return js_name(p + 1);
    case N_NUMBER:
        if (*p == '0' && strchr("xXoObB", p[1] ? p[1] : ' '))
            return js_name(p);
        p += strspn(p, "0123456789_");
        if (*p == '.')
            p += 1 + strspn(p + 1, "0123456789_");
        if (*p == 'e' || *p == 'E')
            p += 2 + strspn(p + 2, "0123456789_");
        return p + (*p == 'n');
    default: /* A name: letters, \u0041, \u{41}, and what is not ASCII and no space. */
        for (p += *p == '#'; p < end; p++)
            if (*p == '\\')
                p = p[2] == '{' ? strchr(p, '}') : p + 1;
            else if (!(js_kinds[(uint8_t)*p] & KIND_NAME) && ((signed char)*p >= 0 || js_space(p)))
                break;
        return p;
    }
}

/* a = b without brackets, which a pattern cannot have around it. */
static void js_print_item(js_print_t *w, const js_node_t *n)
{
    if (n->kind != N_ASSIGN) {
        js_print(w, n);
        return;
    }
    js_print(w, js_first(n - 1) - 1);
    fprintf(w->out, "%s=", n->op ? js_signs[n->op] : "");
    js_print(w, n - 1);
}

static void js_print_all(js_print_t *w, const js_node_t *const *kids, uint32_t n, const char *comma)
{
    for (uint32_t i = 0; i < n; i++) {
        fputs(i ? comma : "", w->out);
        js_print_item(w, kids[i]);
    }
}

static void js_print_body(js_print_t *w, const js_node_t *body, int flags)
{
    js_t j;
    if (!js_body(&j, w->src, w->size, body, flags, w->room, w->left, w->module)) {
        if (!w->error) {
            w->error = j.error;
            w->error_at = j.error_at;
        }
        return;
    }
    js_node_t *room = w->room;
    w->room += j.count;
    w->left -= j.count;
    fputc('{', w->out);
    js_print(w, &room[j.count - 1]);
    fputc('}', w->out);
    w->room = room;
    w->left += j.count;
}

/* What follows the word or the name of a function. */
static void js_print_function(js_print_t *w, const js_node_t *n)
{
    const js_node_t **kids = js_kids(n);
    fputc('(', w->out);
    js_print_all(w, kids, n->kids - 1u, ",");
    fputc(')', w->out);
    js_print_body(w, kids[n->kids - 1], n->op);
    free(kids);
}

static void js_print_arrow(js_print_t *w, const js_node_t *n)
{
    const js_node_t *body = n - 1, *head = js_first(body) - 1, **kids = js_kids(head);
    fputs(n->op & F_ASYNC ? "(async (" : "((", w->out);
    if (head->kind == N_NAME)
        js_print(w, head);
    else {
        uint32_t from = head->kind == N_CALL; /* The first is `async`. */
        js_print_all(w, kids + from, head->kids - from, ",");
    }
    fputs(")=>", w->out);
    if (body->kind == N_BODY)
        js_print_body(w, body, n->op);
    else
        js_print(w, body);
    fputc(')', w->out);
    free(kids);
}

/* A property or field, with everything before its name. */
static void js_print_member(js_print_t *w, const js_node_t *n, const js_node_t *const *kids)
{
    const js_node_t *value = n->kids > 1 ? kids[1] : NULL;
    int op = n->op & ~JS_STATIC;
    bool method = n->kind == N_PROP && value && op != ':' && op != '=';
    if (n->op & JS_STATIC)
        fputs("static ", w->out);
    if (n->kind == N_FIELD && n->op == JS_BLOCK) {
        js_print_body(w, kids[0], 0);
        return;
    }
    if (method) {
        fputs(op == JS_GET ? "get " : op == JS_SET ? "set " : "", w->out);
        fputs(value->op & F_ASYNC ? "async " : "", w->out);
        fputs(value->op & F_GENERATOR ? "*" : "", w->out);
    }
    js_print(w, kids[0]);
    if (method)
        js_print_function(w, value);
    else if (value) {
        fputc(op == ':' ? ':' : '=', w->out);
        js_print_item(w, value);
    }
    fputs(n->kind == N_FIELD ? ";" : "", w->out);
}

/* Whether an else behind the statement would belong to an if inside it. */
static bool js_dangles(const js_node_t *n)
{
    return (n->kind == N_IF && n->kids == 2) ||
           ((n->kind == N_IF || n->kind == N_WHILE || n->kind == N_WITH || n->kind == N_FOR ||
             n->kind == N_FOR_IN || n->kind == N_FOR_OF || n->kind == N_LABEL) &&
            js_dangles(n - 1));
}

/* What import and export name is not in the nodes: copied up to a } or a string that ends it. */
static void js_print_outside(js_print_t *w, const js_node_t *n)
{
    const char *from = w->src + n->at, *p = from;
    for (; *p != ';' && *p != '"' && *p != '\''; p++)
        if (*p == '}' && n->kind == N_EXPORT && memcmp(p + 1 + strspn(p + 1, " \n"), "from", 4))
            break;
    if (*p == '"' || *p == '\'')
        p = js_leaf_end(w, &(js_node_t){.kind = N_STRING, .at = (uint32_t)(p - w->src)}) - 1;
    fwrite(from, 1, (size_t)(p - from) + (*p != ';'), w->out);
    fputc(';', w->out);
}

/* Whether js_print puts brackets around it. */
static bool js_bracketed(const js_node_t *n)
{
    return (n->kind >= N_UNARY && n->kind <= N_BINARY) || n->kind == N_COND || n->kind == N_YIELD ||
           (n->kind == N_FUNC && n->op & F_ARROW);
}

/* The left side of `n`. a + b + c stays without brackets: Node has shorter code for such a row. */
static void js_print_left(js_print_t *w, const js_node_t *n, const js_node_t *left)
{
    if (left->kind != N_BINARY || left->op != n->op || n->op == JS_POWER) {
        js_print(w, left);
        return;
    }
    js_print_left(w, left, js_first(left - 1) - 1);
    fprintf(w->out, " %s ", js_signs[n->op]);
    js_print(w, left - 1);
}

/* a ? b : c ? d : e, for the same reason. */
static void js_print_row(js_print_t *w, const js_node_t *n)
{
    const js_node_t *other = n - 1, *then = js_first(other) - 1;
    js_print(w, js_first(then) - 1);
    fputc('?', w->out);
    js_print(w, then);
    fputc(':', w->out);
    (other->kind == N_COND ? js_print_row : js_print)(w, other);
}

static void js_print_kids(js_print_t *w, const js_node_t *n, const js_node_t *const *kids)
{
    FILE *out = w->out;
    uint32_t i = 0, count = n->kids;
    const js_node_t *first = count ? kids[0] : NULL;
    switch (n->kind) {
    case N_WORD:
        fputs(js_signs[n->op], out);
        break;
    case N_TEMPLATE:
        fputc('`', out);
        for (; i < count; i++) {
            fputs(i & 1 ? "${" : "", out);
            js_print(w, kids[i]);
            fputs(i & 1 ? "}" : "", out);
        }
        fputc('`', out);
        break;
    case N_TAGGED:
        js_print_all(w, kids, 2, "");
        break;
    case N_ARRAY:
        fputc('[', out);
        js_print_all(w, kids, count, ",");
        fputs(count && kids[count - 1]->kind == N_HOLE ? ",]" : "]", out);
        break;
    case N_OBJECT:
        fputc('{', out);
        js_print_all(w, kids, count, ",");
        fputc('}', out);
        break;
    case N_HOLE:
        break;
    case N_SPREAD:
        fputs("...", out);
        js_print(w, first);
        break;
    case N_PROP:
    case N_FIELD:
        js_print_member(w, n, kids);
        break;
    case N_COMPUTED:
        fputc('[', out);
        js_print(w, first);
        fputc(']', out);
        break;
    case N_PAREN:
        if (count == 1 && js_bracketed(first)) {
            js_print(w, first);
            break;
        }
        /* fall through */
    case N_LIST:
        fputc('(', out);
        js_print_all(w, kids, count, ",");
        fputc(')', out);
        break;
    case N_UNARY:
    case N_AWAIT:
        fprintf(out, "(%s ", n->kind == N_AWAIT ? "await" : js_signs[n->op]);
        js_print(w, first);
        fputc(')', out);
        break;
    case N_UPDATE: {
        const char *sign = (n->op & ~JS_AFTER) == JS_ADD ? "++" : "--";
        fprintf(out, "(%s", n->op & JS_AFTER ? "" : sign);
        js_print(w, first);
        fprintf(out, "%s)", n->op & JS_AFTER ? sign : "");
        break;
    }
    case N_BINARY:
        fputc('(', out);
        js_print_left(w, n, first);
        fprintf(out, " %s ", js_signs[n->op]);
        js_print(w, kids[1]);
        fputc(')', out);
        break;
    case N_ASSIGN:
        fputc('(', out);
        js_print_item(w, n);
        fputc(')', out);
        break;
    case N_COND:
        fputc('(', out);
        js_print_row(w, n);
        fputc(')', out);
        break;
    case N_YIELD:
        fputs(n->op ? "(yield* " : "(yield ", out);
        js_print_all(w, kids, count, "");
        fputc(')', out);
        break;
    case N_CHAIN:
        js_print(w, first);
        fputs("?.", out);
        break;
    case N_MEMBER:
        js_print(w, first);
        fputs(first->kind == N_NUMBER ? " " : "", out);
        fputs(first->kind == N_CHAIN ? "" : ".", out);
        js_print(w, kids[1]);
        break;
    case N_INDEX:
        js_print(w, first);
        fputc('[', out);
        js_print(w, kids[1]);
        fputc(']', out);
        break;
    case N_NEW:
    case N_CALL:
        fputs(n->kind == N_NEW ? "new " : "", out);
        js_print(w, first);
        fputc('(', out);
        js_print_all(w, kids + 1, count - 1, ",");
        fputc(')', out);
        break;
    case N_IMPORT:
        if (n->op) {
            js_print_outside(w, n);
            break;
        }
        fputs("import(", out);
        js_print_all(w, kids, count, ",");
        fputc(')', out);
        break;
    case N_FUNC:
        if (n->op & F_ARROW) {
            js_print_arrow(w, n);
            break;
        }
        if (n->op & F_VALUE) {
            js_print_item(w, first);
            break;
        }
        fputs(n->op & F_ASYNC ? "async function" : "function", out);
        fputs(n->op & F_GENERATOR ? "*" : "", out);
        js_print_function(w, n);
        break;
    case N_CLASS:
        fputs("class ", out);
        js_print(w, first->kind == N_NAME ? first : &(js_node_t){.kind = N_HOLE});
        if (n->op) {
            fputs(" extends ", out);
            js_print(w, kids[1]);
        }
        fputc('{', out);
        js_print_all(w, kids + 1 + n->op, count - 1 - n->op, "");
        fputc('}', out);
        break;
    case N_DECL:
        if (n->op == JS_FUNCTION) {
            fputs(kids[1]->op & F_ASYNC ? "async function" : "function", out);
            fputs(kids[1]->op & F_GENERATOR ? "* " : " ", out);
            js_print(w, first);
            js_print_function(w, kids[1]);
        } else
            js_print_all(w, kids, count, "=");
        break;
    case N_VAR:
        fputs(n->op == 'v' ? "var " : n->op == 'l' ? "let " : "const ", out);
        js_print_all(w, kids, count, ",");
        fputc(';', out);
        break;
    case N_EXPR:
        js_print(w, first);
        fputc(';', out);
        break;
    case N_BLOCK:
        fputc('{', out);
        js_print_all(w, kids, count, "");
        fputc('}', out);
        break;
    case N_EMPTY:
        fputc(';', out);
        break;
    case N_IF:
    case N_WHILE:
    case N_WITH:
        fputs(n->kind == N_IF ? "if(" : n->kind == N_WHILE ? "while(" : "with(", out);
        js_print(w, first);
        fputc(')', out);
        if (count > 2 && js_dangles(kids[1])) {
            fputc('{', out);
            js_print(w, kids[1]);
            fputc('}', out);
        } else
            js_print(w, kids[1]);
        if (count > 2) {
            fputs("else ", out);
            js_print(w, kids[2]);
        }
        break;
    case N_DO:
        fputs("do ", out);
        js_print(w, first);
        fputs("while(", out);
        js_print(w, kids[1]);
        fputs(");", out);
        break;
    case N_FOR:
        fputs("for(", out);
        for (; i < 3; i++) {
            bool none = kids[i]->kind == N_EMPTY;
            if (!none)
                js_print(w, kids[i]);
            fputs(i == 2 || kids[i]->kind == N_VAR ? "" : ";", out);
        }
        fputc(')', out);
        js_print(w, kids[3]);
        break;
    case N_FOR_IN:
    case N_FOR_OF:
        fputs(n->op ? "for await(" : "for(", out);
        if (first->kind == N_VAR) { /* without the ; */
            fputs(first->op == 'v' ? "var " : first->op == 'l' ? "let " : "const ", out);
            js_print(w, first - 1);
        } else
            js_print(w, first);
        fputs(n->kind == N_FOR_IN ? " in " : " of ", out);
        js_print(w, kids[1]);
        fputc(')', out);
        js_print(w, kids[2]);
        break;
    case N_RETURN:
    case N_THROW:
    case N_BREAK:
    case N_CONTINUE:
        fputs(n->kind == N_RETURN  ? "return "
              : n->kind == N_THROW ? "throw "
              : n->kind == N_BREAK ? "break "
                                   : "continue ",
              out);
        js_print_all(w, kids, count, "");
        fputc(';', out);
        break;
    case N_LABEL:
        js_print(w, first);
        fputc(':', out);
        js_print(w, kids[1]);
        break;
    case N_TRY:
        fputs("try", out);
        js_print(w, kids[i++]);
        if (n->op & 1) {
            fputs("catch", out);
            if (n->op & 2) {
                fputc('(', out);
                js_print(w, kids[i++]);
                fputc(')', out);
            }
            js_print(w, kids[i++]);
        }
        if (n->op & 4) {
            fputs("finally", out);
            js_print(w, kids[i++]);
        }
        break;
    case N_SWITCH:
        fputs("switch(", out);
        js_print(w, first);
        fputs("){", out);
        js_print_all(w, kids + 1, count - 1, "");
        fputc('}', out);
        break;
    case N_CASE:
        fputs(n->op ? "default" : "case ", out);
        if (!n->op)
            js_print(w, kids[i++]);
        fputc(':', out);
        js_print_all(w, kids + i, count - i, "");
        break;
    case N_EXPORT:
        if (!n->op) {
            js_print_outside(w, n);
            break;
        }
        fputs(n->op == 2 ? "export default " : "export ", out);
        js_print_all(w, kids, count, "");
        /* A function or class ends without one. */
        fputs(n->op == 2 && first->kind != N_CLASS && first->kind != N_DECL &&
                      (first->kind != N_FUNC || first->op & F_ARROW)
                  ? ";"
                  : "",
              out);
        break;
    case N_SCRIPT:
        js_print_all(w, kids, count, "\n");
        break;
    default:
        fprintf(out, "?%d?", n->kind);
    }
}

static void js_print(js_print_t *w, const js_node_t *n)
{
    if (n->kind <= N_TEXT) {
        const char *from = w->src + n->at;
        fwrite(from, 1, (size_t)(js_leaf_end(w, n) - from), w->out);
        return;
    }
    const js_node_t **kids = js_kids(n);
    js_print_kids(w, n, kids);
    free(kids);
}
