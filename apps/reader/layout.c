/* Lines and pages. Pages are made once, when a book is converted, and drawn later from the same
 * function, so a page always ends where the next one begins. Lines break at spaces, and a word
 * wider than the line is cut. A heading is bold, has an empty line before and after it, and does
 * not start at the bottom of a page. */
#include <string.h>

#include "reader.h"

enum { WIDTH = 216, INDENT = 12, LINE_BYTES = 400 };

static bool paragraph_end(uint8_t b)
{
    return b == '\n' || b == BREAK || b == CHAPTER;
}

/* One line from `at`: where its text ends and where the next line starts. */
static void next_line(const char *t, size_t at, size_t end, const gfx_font_t *font, int width,
                      size_t *line_end, size_t *next)
{
    /* Marks of zero width could make a line of any length. */
    size_t fit =
        gfx_text_fit(font, t + at, end - at < LINE_BYTES ? end - at : LINE_BYTES, 0, width);
    if (at + fit >= end) {
        *line_end = *next = end;
        return;
    }
    size_t cut = at + fit;
    if (t[cut] != ' ') {
        size_t space = cut;
        while (space > at && t[space] != ' ')
            space--;
        if (space > at) {
            cut = space;
        } else if (!fit) {
            /* Not even one character fits: take one anyway. */
            const char *p = t + at;
            gfx_utf8(&p, t + end);
            cut = (size_t)(p - t);
        }
    }
    *line_end = cut;
    while (cut < end && t[cut] == ' ')
        cut++;
    *next = cut;
}

/* The end of the paragraph segment that starts at `at`: the next mark, or the end of the text. */
static size_t segment_end(const char *t, size_t at, size_t n)
{
    while (at < n && !paragraph_end((uint8_t)t[at]))
        at++;
    return at;
}

/* How many lines a heading from `at` takes. */
static int heading_lines(const char *t, size_t at, size_t n, const gfx_font_t *font)
{
    int lines = 0;
    for (;;) {
        size_t end = segment_end(t, at, n), line_end, next;
        while (at < end && lines <= LINES) {
            next_line(t, at, end, font, WIDTH, &line_end, &next);
            at = next;
            lines++;
        }
        if (end >= n || t[end] != BREAK || lines > LINES)
            return lines;
        at = end + 1;
    }
}

size_t layout_page(const char *t, size_t n, uint8_t before, line_t *lines, int *count)
{
    const gfx_font_t *regular = os_font(OS_FONT_15), *bold = os_font(OS_FONT_15_BOLD);
    size_t at = 0;
    int rows = 0;
    bool fresh = before == 0 || before == '\n' || before == CHAPTER, heading = false;
    bool after_heading = false;
    *count = 0;
    while (at < n && rows < LINES) {
        uint8_t b = (uint8_t)t[at];
        if (b == CHAPTER) {
            if (*count)
                break;
            at++;
            fresh = true;
            continue;
        }
        if (b == '\n' || b == BREAK) {
            at++;
            fresh = b == '\n';
            if (fresh && heading)
                after_heading = true;
            if (fresh)
                heading = false;
            continue;
        }
        if (at >= PAGE_BYTES && *count)
            break;
        size_t start = at;
        int indent = 0;
        if (fresh) {
            heading = b == HEADING;
            if (b == HEADING || b == FLUSH)
                at++;
            else if (*count || before != 0)
                indent = INDENT;
            if (b != HEADING && b != FLUSH && after_heading)
                indent = 0;
            int gap = *count && (heading || after_heading);
            if (heading && *count && rows + gap + heading_lines(t, at, n, bold) > LINES)
                return start;
            rows += gap;
            after_heading = false;
            if (rows >= LINES)
                return start;
        }
        fresh = false;
        size_t end = segment_end(t, at, n), line_end, next;
        next_line(t, at, end, heading ? bold : regular, WIDTH - indent, &line_end, &next);
        lines[*count] =
            (line_t){(uint16_t)at, (uint16_t)line_end, (uint8_t)rows, heading, (int8_t)indent};
        (*count)++;
        rows++;
        at = next;
    }
    return at;
}
