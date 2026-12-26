/* One pass from a text cart to stack instructions. No syntax tree survives a
 * statement. A local in the outer chunk has a private global slot so callbacks
 * can keep using it after the chunk returns. */
#include "internal.h"

enum {
    NAME = 256,
    NUMBER,
    STRING,
    K_IF,
    K_THEN,
    K_ELSE,
    K_ELSEIF,
    K_END,
    K_FOR,
    K_IN,
    K_DO,
    K_WHILE,
    K_REPEAT,
    K_UNTIL,
    K_BREAK,
    K_RETURN,
    K_LOCAL,
    K_FUNCTION,
    K_AND,
    K_OR,
    K_NOT,
    K_TRUE,
    K_FALSE,
    K_NIL,
    K_EQ,
    K_NE,
    K_LE,
    K_GE,
    K_CONCAT,
    K_SHL,
    K_SHR,
    K_XOR,
    COMPOUND
};
typedef struct {
    p8_t *p;
    const char *at, *token;
    unsigned line, token_line, len;
    int kind, op, depth, scope, first, high, loops, breaks, function;
    int32_t number;
} parser_t;

static void error(parser_t *c, p8_result_t e)
{
    if (!c->p->error)
        c->p->line = c->token_line;
    fail(c->p, e);
    c->kind = 0;
}

static bool enter(parser_t *c, int cost)
{
    /* The device has a 12 KiB native stack, separate from the VM stack. */
    if (c->p->error)
        return false;
    c->depth += cost;
    if (c->depth <= 32)
        return true;
    error(c, P8_FULL);
    return false;
}

static bool digit(int k)
{
    return k >= '0' && k <= '9';
}
static bool alpha(int k)
{
    return (k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z') || k == '_';
}

static int radix_digit(int k, int base)
{
    int n = digit(k) ? k - '0' : (k | 32) - 'a' + 10;
    if (!digit(k) && ((k | 32) < 'a' || (k | 32) > 'f'))
        return -1;
    return n < base ? n : -1;
}

static void number(parser_t *c)
{
    const char *s = c->at;
    int base = 10;
    if (*s == '0' && ((s[1] | 32) == 'x' || (s[1] | 32) == 'b')) {
        base = (s[1] | 32) == 'x' ? 16 : 2;
        s += 2;
    }
    uint32_t n = 0, frac = 0, divisor = 1;
    int d;
    bool any = false;
    while ((d = radix_digit(*s, base)) >= 0) {
        n = n * base + d;
        any = true;
        s++;
    }
    if (*s == '.' && s[1] != '.') {
        s++;
        while ((d = radix_digit(*s, base)) >= 0) {
            if (divisor <= UINT32_MAX / (unsigned)base) {
                frac = frac * base + d;
                divisor *= base;
            }
            s++;
            any = true;
        }
    }
    if (!any) {
        error(c, P8_SYNTAX);
        return;
    }
    c->number = (n << 16) + (uint32_t)(((uint64_t)frac << 16) / divisor);
    c->kind = NUMBER;
    c->at = s;
}

static void next(parser_t *c)
{
    if (c->p->error)
        return;
    const char *s = c->at;
    for (;;) {
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') {
            if (*s == '\n')
                c->line++;
            s++;
        }
        if (!strncmp(s, "--[[", 4)) {
            s += 4;
            while (*s && strncmp(s, "]]", 2))
                if (*s++ == '\n')
                    c->line++;
            if (!*s) {
                error(c, P8_SYNTAX);
                return;
            }
            s += 2;
        } else if (!strncmp(s, "--", 2) || !strncmp(s, "//", 2)) {
            while (*s && *s != '\n')
                s++;
        } else
            break;
    }
    c->token_line = c->line;
    c->token = c->at = s;
    c->kind = (unsigned char)*s;
    if (!*s)
        return;
    if ((unsigned char)*s >= 128) {
        /* Text carts spell the six button constants in UTF-8. Binary carts
         * use single P8SCII bytes. Editors may add a variation selector. */
        static const char *const buttons[] = {"⬅", "➡", "⬆", "⬇", "🅾", "❎"};
        static const uint8_t codes[] = {139, 145, 148, 131, 142, 151};
        for (unsigned i = 0; i < COUNT(codes); i++) {
            size_t len = strlen(buttons[i]);
            if (!strncmp(s, buttons[i], len)) {
                s += len;
                if (!strncmp(s, "\xef\xb8\x8f", 3))
                    s += 3;
            } else if ((unsigned char)*s == codes[i])
                s++;
            else
                continue;
            c->kind = NUMBER;
            c->number = i * ONE;
            c->at = s;
            return;
        }
    }
    if (digit(*s) || (*s == '.' && digit(s[1]))) {
        number(c);
        return;
    }
    if (alpha(*s)) {
        static const char *const words[] = {
            "if",       "then",  "else",   "elseif", "end",   "for",    "in",
            "do",       "while", "repeat", "until",  "break", "return", "local",
            "function", "and",   "or",     "not",    "true",  "false",  "nil"};
        while (alpha(*s) || digit(*s))
            s++;
        c->len = (unsigned)(s - c->token);
        c->kind = NAME;
        for (unsigned i = 0; i < COUNT(words); i++)
            if (strlen(words[i]) == c->len && !memcmp(words[i], c->token, c->len)) {
                c->kind = K_IF + i;
                break;
            }
    } else if (*s == '"' || *s == '\'' || !strncmp(s, "[[", 2)) {
        int q = *s;
        s += q == '[' ? 2 : 1;
        c->token = s;
        while (*s && (q == '[' ? strncmp(s, "]]", 2) != 0 : *s != q)) {
            if (*s == '\\' && s[1] && q != '[')
                s++;
            if (*s == '\n')
                c->line++;
            s++;
        }
        if (!*s) {
            error(c, P8_SYNTAX);
            return;
        }
        c->len = (unsigned)(s - c->token);
        s += q == '[' ? 2 : 1;
        c->kind = STRING;
    } else {
        int k = *s++;
        if (*s == '=') {
            switch (k) {
            case '=':
                c->kind = K_EQ;
                break;
            case '!':
            case '~':
                c->kind = K_NE;
                break;
            case '<':
                c->kind = K_LE;
                break;
            case '>':
                c->kind = K_GE;
                break;
            default:
                if (strchr("+-*/%\\^&|", k)) {
                    c->kind = COMPOUND;
                    c->op = k;
                } else
                    s--;
            }
            s++;
        } else if (k == '.' && *s == '.') {
            c->kind = K_CONCAT;
            if (*++s == '=') {
                s++;
                c->kind = COMPOUND;
                c->op = K_CONCAT;
            }
        } else if (k == '<' && *s == '<') {
            s++;
            c->kind = K_SHL;
        } else if (k == '>' && *s == '>') {
            s++;
            c->kind = K_SHR;
        } else if (k == '^' && *s == '^') {
            s++;
            c->kind = K_XOR;
        }
    }
    c->at = s;
}

static bool take(parser_t *c, int k)
{
    if (c->kind != k)
        return false;
    next(c);
    return true;
}

static void need(parser_t *c, int k)
{
    if (!take(c, k))
        error(c, P8_SYNTAX);
}

static int emit(parser_t *c, int op, int arg)
{
    p8_t *p = c->p;
    if (p->error)
        return 0;
    if (p->count >= COUNT(p->code)) {
        error(c, P8_FULL);
        return 0;
    }
    int pc = p->count++;
    p->code[pc] = (ins_t){op, 0, arg};
    return pc;
}

static void patch(parser_t *c, int pc)
{
    c->p->code[pc].arg = c->p->count;
}

static int string(parser_t *c, const char *s, unsigned n, bool escape)
{
    p8_t *p = c->p;
    if (p->strings + n + 1 > sizeof p->pool) {
        error(c, P8_FULL);
        return 0;
    }
    int start = p->strings;
    for (unsigned i = 0; i < n; i++) {
        char ch = s[i];
        if (escape && ch == '\\' && i + 1 < n) {
            ch = s[++i];
            if (ch == 'n')
                ch = '\n';
            if (ch == 't')
                ch = '\t';
        }
        p->pool[p->strings++] = ch;
    }
    p->pool[p->strings++] = 0;
    return start;
}

static int symbol(parser_t *c, const char *s, unsigned n)
{
    p8_t *p = c->p;
    uint16_t hash = 1;
    for (unsigned i = 0; i < n; i++)
        hash = hash * 31 + (unsigned char)s[i];
    for (unsigned i = 1; i < p->names; i++) {
        if (p->hash[i] != hash)
            continue;
        const char *name = p->pool + p->name[i];
        if (strlen(name) == n && !memcmp(name, s, n))
            return i;
    }
    if (p->names == COUNT(p->name)) {
        error(c, P8_FULL);
        return 0;
    }
    int id = p->names++;
    p->hash[id] = hash;
    p->name[id] = string(c, s, n, false);
    int api = p8_api(p->pool + p->name[id]);
    p->globals[id] = api < 0 ? (value_t){0} : val(API, api);
    return id;
}

static int identifier(parser_t *c)
{
    if (c->kind != NAME) {
        error(c, P8_SYNTAX);
        return 0;
    }
    int id = symbol(c, c->token, c->len);
    next(c);
    return id;
}

static void literal(parser_t *c, int32_t n)
{
    p8_t *p = c->p;
    if (!(n & 65535)) {
        emit(c, INTEGER, n >> 16);
        return;
    }
    unsigned i = 0;
    while (i < p->numbers && p->constants[i] != n)
        i++;
    if (i >= COUNT(p->constants)) {
        error(c, P8_FULL);
        return;
    }
    if (i == p->numbers)
        p->constants[p->numbers++] = n;
    emit(c, CONST, i);
}

/* Negative slots denote globals. Loop temporaries always live on the VM stack. */
static int declare(parser_t *c, int id, bool temp)
{
    p8_t *p = c->p;
    if (c->scope >= 255 || p->names >= COUNT(p->name)) {
        error(c, P8_FULL);
        return 0;
    }
    int slot = c->scope - c->first;
    if (temp || c->function)
        c->high = max(c->high, slot + 1);
    else {
        slot = -(int)p->names++;
        p->hash[-slot] = 0;
        p->globals[-slot] = (value_t){0};
        p->name[-slot] = 0;
    }
    p->locals[c->scope] = id;
    p->slots[c->scope++] = (uint16_t)slot;
    return slot;
}

static int resolve(parser_t *c, int id)
{
    for (int i = c->scope - 1; i >= 0; i--) {
        if (c->p->locals[i] != id)
            continue;
        int slot = (int16_t)c->p->slots[i];
        if (slot >= 0 && i < c->first)
            error(c, P8_SYNTAX);
        return slot;
    }
    return -id;
}

static void load(parser_t *c, int slot)
{
    emit(c, slot < 0 ? GLOBAL : LOCAL, slot < 0 ? -slot : slot);
}

static void save(parser_t *c, int slot)
{
    emit(c, slot < 0 ? SET_GLOBAL : SET_LOCAL, slot < 0 ? -slot : slot);
}

static int binary(int k)
{
    switch (k) {
    case K_AND:
        return AND;
    case K_OR:
        return OR;
    case '+':
        return PLUS;
    case '-':
        return MINUS;
    case '*':
        return TIMES;
    case '/':
        return DIVIDE;
    case '\\':
        return IDIV;
    case '%':
        return MOD;
    case '^':
        return POWER;
    case K_CONCAT:
        return CONCAT;
    case K_EQ:
        return EQ;
    case K_NE:
        return NE;
    case '<':
        return LT;
    case '>':
        return GT;
    case K_LE:
        return LE;
    case K_GE:
        return GE;
    case '&':
        return BAND;
    case '|':
        return BOR;
    case K_XOR:
        return XOR;
    case K_SHL:
        return SHL;
    case K_SHR:
        return SHR;
    default:
        return 0;
    }
}

static int precedence(int op)
{
    if (op == OR)
        return 1;
    if (op == AND)
        return 2;
    if (op >= EQ && op <= GE)
        return 3;
    if (op == BOR)
        return 4;
    if (op == XOR)
        return 5;
    if (op == BAND)
        return 6;
    if (op == SHL || op == SHR)
        return 7;
    if (op == CONCAT)
        return 8;
    if (op == PLUS || op == MINUS)
        return 9;
    if (op >= TIMES && op <= MOD)
        return 10;
    return op == POWER ? 12 : 0;
}

static void expression(parser_t *c, int level);
static void block(parser_t *c, unsigned line);
static void function(parser_t *c, bool method);

static int arguments(parser_t *c)
{
    int count = 0;
    need(c, '(');
    if (!take(c, ')')) {
        do {
            expression(c, 1);
            count++;
        } while (take(c, ','));
        need(c, ')');
    }
    return count;
}

static void fields(parser_t *c)
{
    while (c->kind) {
        if (take(c, '.')) {
            int id = identifier(c);
            emit(c, TEXT, c->p->name[id]);
            emit(c, INDEX, 0);
        } else if (take(c, '[')) {
            expression(c, 1);
            need(c, ']');
            emit(c, INDEX, 0);
        } else if (take(c, ':')) {
            int id = identifier(c);
            emit(c, METHOD, c->p->name[id]);
            int n = arguments(c);
            emit(c, CALL, n + 1);
        } else if (c->kind == '(') {
            int n = arguments(c);
            emit(c, CALL, n);
        } else
            break;
    }
}

static void table(parser_t *c)
{
    emit(c, NEW, 0);
    int index = 1;
    while (c->kind && c->kind != '}') {
        emit(c, DUP, 0);
        const char *s = c->at;
        while (*s == ' ' || *s == '\t')
            s++;
        if (c->kind == NAME && s[0] == '=' && s[1] != '=') {
            int id = identifier(c);
            emit(c, TEXT, c->p->name[id]);
            need(c, '=');
        } else if (take(c, '[')) {
            expression(c, 1);
            need(c, ']');
            need(c, '=');
        } else
            emit(c, INTEGER, index++);
        expression(c, 1);
        emit(c, STORE, 0);
        if (!take(c, ',') && !take(c, ';'))
            break;
    }
    need(c, '}');
}

static void expression(parser_t *c, int level)
{
    if (!enter(c, 1))
        return;
    int k = c->kind;
    if (k == NUMBER) {
        literal(c, c->number);
        next(c);
    } else if (k == STRING) {
        emit(c, TEXT, string(c, c->token, c->len, true));
        next(c);
    } else if (k == NAME)
        load(c, resolve(c, identifier(c)));
    else if (take(c, '(')) {
        expression(c, 1);
        need(c, ')');
    } else if (take(c, '{'))
        table(c);
    else if (take(c, K_FUNCTION))
        function(c, false);
    else if (k == K_NIL || k == K_TRUE || k == K_FALSE) {
        next(c);
        emit(c, LITERAL, k == K_TRUE ? 2 : k == K_FALSE ? 1 : 0);
    } else if (k == '-' || k == '#' || k == '~' || k == K_NOT || k == '!') {
        next(c);
        expression(c, 11);
        emit(c, k == '-' ? NEG : k == '#' ? LEN : k == '~' ? BNOT : NOT, 0);
    } else
        error(c, P8_SYNTAX);
    fields(c);
    for (;;) {
        int op = binary(c->kind), rank = precedence(op);
        if (rank < level)
            break;
        next(c);
        if (op == AND || op == OR) {
            int test = emit(c, op, 0);
            expression(c, rank + 1);
            patch(c, test);
        } else {
            expression(c, rank + (op != POWER && op != CONCAT));
            emit(c, op, 0);
        }
    }
    c->depth--;
}

static void function(parser_t *c, bool method)
{
    int skip = emit(c, JUMP, 0), entry = emit(c, ENTER, 0);
    int first = c->first, high = c->high, loops = c->loops, breaks = c->breaks;
    c->first = c->scope;
    c->high = c->loops = c->breaks = 0;
    c->function++;
    need(c, '(');
    if (method)
        declare(c, symbol(c, "self", 4), false);
    if (!take(c, ')')) {
        do {
            declare(c, identifier(c), false);
        } while (take(c, ','));
        need(c, ')');
    }
    c->p->code[entry].extra = c->high;
    block(c, 0);
    need(c, K_END);
    emit(c, RETURN, 0);
    c->p->code[entry].arg = c->high;
    c->function--;
    c->scope = c->first;
    c->first = first;
    c->high = high;
    c->loops = loops;
    c->breaks = breaks;
    patch(c, skip);
    emit(c, LITERAL, entry + 3);
}

static void assignment(parser_t *c, bool local)
{
    int id = identifier(c), slots[16], n = 1;
    slots[0] = local ? id : resolve(c, id);
    bool indexed = false;
    if (!local && (c->kind == '.' || c->kind == '[' || c->kind == ':' || c->kind == '(')) {
        load(c, slots[0]);
        fields(c);
        if (c->p->error)
            return;
        int op = c->p->code[c->p->count - 1].op;
        if (op == CALL) {
            emit(c, POP, 0);
            return;
        }
        if (op != INDEX) {
            error(c, P8_SYNTAX);
            return;
        }
        c->p->count--;
        indexed = true;
    }
    if (c->kind == COMPOUND && !local) {
        int op = binary(c->op);
        next(c);
        if (indexed) {
            emit(c, PAIR, 0);
            emit(c, INDEX, 0);
        } else
            load(c, slots[0]);
        expression(c, 1);
        emit(c, op, 0);
    } else {
        while (!indexed && take(c, ',')) {
            if (n == 16) {
                error(c, P8_FULL);
                return;
            }
            id = identifier(c);
            slots[n++] = local ? id : resolve(c, id);
        }
        int got = 0;
        if (take(c, '=')) {
            do {
                expression(c, 1);
                got++;
            } while (take(c, ','));
        } else if (!local)
            error(c, P8_SYNTAX);
        for (int i = n; i < got; i++)
            emit(c, POP, 0);
        for (int i = got; i < n; i++)
            emit(c, LITERAL, 0);
    }
    if (indexed)
        emit(c, STORE, 0);
    else {
        if (local)
            for (int i = 0; i < n; i++)
                slots[i] = declare(c, slots[i], false);
        while (n)
            save(c, slots[--n]);
    }
}

static void patch_list(parser_t *c, int first)
{
    while (first && !c->p->error) {
        int prev = c->p->code[first].arg;
        patch(c, first);
        first = prev;
    }
}

static void condition(parser_t *c)
{
    int done = 0;
    for (;;) {
        bool shorthand = c->kind == '(';
        unsigned line = c->token_line;
        expression(c, 1);
        int no = emit(c, FALSE_JUMP, 0);
        if (!take(c, K_THEN)) {
            if (!shorthand)
                error(c, P8_SYNTAX);
            block(c, line);
            if (c->token_line == line && take(c, K_ELSE)) {
                done = emit(c, JUMP, done);
                patch(c, no);
                block(c, line);
            } else
                patch(c, no);
            patch_list(c, done);
            return;
        }
        block(c, 0);
        done = emit(c, JUMP, done);
        patch(c, no);
        if (!take(c, K_ELSEIF))
            break;
    }
    if (take(c, K_ELSE))
        block(c, 0);
    need(c, K_END);
    patch_list(c, done);
}

static void loop(parser_t *c, int k)
{
    int scope = c->scope, breaks = c->breaks;
    c->loops++;
    c->breaks = 0;
    int start = c->p->count, test = 0, slot = 0;
    bool numeric = false;
    if (k == K_FOR) {
        int name = identifier(c);
        numeric = take(c, '=');
        if (numeric) {
            expression(c, 1);
            need(c, ',');
            expression(c, 1);
            if (take(c, ','))
                expression(c, 1);
            else
                emit(c, INTEGER, 1);
        } else {
            need(c, K_IN);
            if (c->kind != NAME || c->len != 3 || memcmp(c->token, "all", 3))
                error(c, P8_SYNTAX);
            next(c);
            need(c, '(');
            expression(c, 1);
            need(c, ')');
            emit(c, INTEGER, 0);
            emit(c, LITERAL, 0);
        }
        slot = declare(c, numeric ? name : 0, true);
        declare(c, 0, true);
        declare(c, numeric ? 0 : name, true);
        for (int i = 2; i >= 0; i--)
            save(c, slot + i);
        start = emit(c, numeric ? FOR_TEST : ITERATE, slot);
        test = emit(c, FALSE_JUMP, 0);
    } else if (k == K_WHILE) {
        expression(c, 1);
        test = emit(c, FALSE_JUMP, 0);
    }
    if (k != K_REPEAT)
        need(c, K_DO);
    block(c, 0);
    if (k == K_REPEAT) {
        need(c, K_UNTIL);
        expression(c, 1);
        emit(c, FALSE_JUMP, start);
    } else {
        need(c, K_END);
        if (numeric) {
            load(c, slot);
            load(c, slot + 2);
            emit(c, PLUS, 0);
            save(c, slot);
        }
        emit(c, JUMP, start);
        patch(c, test);
    }
    patch_list(c, c->breaks);
    c->breaks = breaks;
    c->loops--;
    c->scope = scope;
}

static bool boundary(int k)
{
    return !k || k == K_END || k == K_ELSE || k == K_ELSEIF || k == K_UNTIL;
}

/* foreach(t, f) is a loop in the VM, so a callback can itself yield.
 * Evaluate both arguments only once. The iterator keeps the previous item
 * to avoid skipping its successor when a callback deletes an element. */
static void foreach_statement(parser_t *c)
{
    next(c);
    need(c, '(');
    expression(c, 1);
    need(c, ',');
    expression(c, 1);
    need(c, ')');
    int count = c->scope;
    int fn = declare(c, 0, true), it = declare(c, 0, true);
    declare(c, 0, true);
    declare(c, 0, true);
    save(c, fn);
    save(c, it);
    emit(c, INTEGER, 0);
    save(c, it + 1);
    int start = emit(c, ITERATE, it);
    int done = emit(c, FALSE_JUMP, 0);
    load(c, fn);
    load(c, it + 2);
    emit(c, CALL, 1);
    emit(c, POP, 0);
    emit(c, JUMP, start);
    patch(c, done);
    c->scope = count;
}

static void statement(parser_t *c)
{
    int k = c->kind;
    unsigned line = c->token_line;
    if (k == NAME) {
        if (c->len == 7 && !memcmp(c->token, "foreach", 7))
            foreach_statement(c);
        else
            assignment(c, false);
        return;
    }
    next(c);
    switch (k) {
    case ';':
        break;
    case K_LOCAL:
        if (!take(c, K_FUNCTION)) {
            assignment(c, true);
            break;
        }
        {
            int slot = declare(c, identifier(c), false);
            function(c, false);
            save(c, slot);
        }
        break;
    case K_FUNCTION: {
        int slot = resolve(c, identifier(c));
        bool indexed = c->kind == '.' || c->kind == ':', method = false;
        if (indexed) {
            load(c, slot);
            do {
                method = c->kind == ':';
                next(c);
                int id = identifier(c);
                emit(c, TEXT, c->p->name[id]);
                if (c->kind != '.' && c->kind != ':')
                    break;
                emit(c, INDEX, 0);
            } while (!c->p->error);
        }
        function(c, method);
        if (indexed)
            emit(c, STORE, 0);
        else
            save(c, slot);
        break;
    }
    case K_IF:
        condition(c);
        break;
    case K_FOR:
    case K_WHILE:
    case K_REPEAT:
        loop(c, k);
        break;
    case K_BREAK:
        if (!c->loops)
            error(c, P8_SYNTAX);
        c->breaks = emit(c, JUMP, c->breaks);
        break;
    case K_RETURN: {
        bool has = !boundary(c->kind) && c->kind != ';' && c->token_line == line;
        if (has)
            expression(c, 1);
        emit(c, RETURN, has);
        break;
    }
    case '?': {
        load(c, resolve(c, symbol(c, "print", 5)));
        int n = 0;
        do {
            expression(c, 1);
            n++;
        } while (take(c, ','));
        emit(c, CALL, n);
        emit(c, POP, 0);
        break;
    }
    case K_DO:
        block(c, 0);
        need(c, K_END);
        break;
    default:
        error(c, P8_SYNTAX);
    }
}

static void block(parser_t *c, unsigned line)
{
    if (!enter(c, 3))
        return;
    int scope = c->scope;
    while (!boundary(c->kind) && (!line || c->token_line == line))
        statement(c);
    c->scope = scope;
    c->depth -= 3;
}

void p8_compile(p8_t *p)
{
    parser_t c = {.p = p, .at = p->source, .line = 1, .token_line = 1};
    static const char *const hooks[] = {"_init", "_update", "_update60", "_draw"};
    p->names = 1;
    p->strings = 1;
    p->pool[0] = 0;
    for (int i = 0; i < 4; i++)
        p->hooks[i] = symbol(&c, hooks[i], strlen(hooks[i]));
    emit(&c, ENTER, 0);
    next(&c);
    block(&c, 0);
    if (c.kind || p->count == 1)
        error(&c, P8_SYNTAX);
    emit(&c, RETURN, 0);
    p->code[0].arg = c.high;
}
