/* For fuzz.js: reads cases with a \x01 between them, and answers each with what its nodes print, or
 * with ! and the error, and a \x01. -m takes them as modules.
 *
 * Each case lies in an allocation of its own and is also parsed with too few nodes, which has to
 * give the same nodes or say that they are too few. */
#include "print.h"

enum { ROOM = 1 << 20 };
static js_node_t nodes[ROOM];

static void few_nodes(const char *src, size_t size, const js_t *whole, bool module)
{
    static uint32_t state = 1;
    for (int i = 0; i < 3; i++) {
        state = state * 1103515245 + 12345;
        uint32_t room = (state >> 8) % (whole->count + 8);
        js_node_t *few = malloc((room + !room) * sizeof *few);
        js_t j;
        bool same = js_parse(&j, src, size, few, room, module)
                        ? !whole->error && j.count == whole->count &&
                              !memcmp(few, nodes, j.count * sizeof *few)
                        : j.full || (whole->error && !strcmp(j.error, whole->error));
        if (!same) {
            fprintf(stderr, "%u nodes change the result to %s\n%s\n", room, j.error, src);
            exit(EXIT_FAILURE);
        }
        free(few);
    }
}

static void answer(const char *text, size_t size, bool module)
{
    size_t whole = (size + JS_PAD + 15) & ~(size_t)15, length;
    char *src = aligned_alloc(16, whole), *made;
    memcpy(src, text, size);
    memset(src + size, 0, whole - size);
    js_t j;
    FILE *out = open_memstream(&made, &length);
    if (js_parse(&j, src, size, nodes, ROOM, module)) {
        js_print_t w = {.out = out,
                        .src = src,
                        .size = size,
                        .room = nodes + j.count,
                        .left = ROOM - j.count,
                        .module = module};
        js_print(&w, &nodes[j.count - 1]);
        few_nodes(src, size, &j, module);
        j.error = w.error;
        j.error_at = w.error_at;
    } else
        few_nodes(src, size, &j, module);
    fclose(out);
    if (j.error)
        printf("!%s at %u", j.error, j.error_at);
    else
        fwrite(made, 1, length, stdout);
    putchar(1);
    free(made);
    free(src);
}

int main(int argc, char **argv)
{
    size_t size = 0, room = 1 << 20;
    char *all = malloc(room);
    for (size_t n; (n = fread(all + size, 1, room - size, stdin));) {
        size += n;
        if (size == room)
            all = realloc(all, room *= 2);
    }
    for (char *p = all, *end = all + size; p < end;) {
        char *behind = memchr(p, 1, (size_t)(end - p));
        if (!behind)
            behind = end;
        answer(p, (size_t)(behind - p), argc > 1 && !strcmp(argv[1], "-m"));
        p = behind + 1;
    }
    free(all);
    return 0;
}
