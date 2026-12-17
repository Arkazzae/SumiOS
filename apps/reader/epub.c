/* What the XML files of an EPUB mean: container.xml names the OPF, the OPF has the title, the
 * author, the files and their order, nav.xhtml or toc.ncx the chapters, and the XHTML files the
 * text. EPUB 3.3, sections 3 to 7. */
#include <string.h>

#include "reader.h"

enum { NAV = 1, NCX };
enum { CAPTURE_NONE, CAPTURE_TITLE, CAPTURE_AUTHOR, CAPTURE_ENTRY };

static const char wanted[] = " full-path uri id href idref media-type properties name content "
                             "linear type src ";
static const char wanted_text[] = " id ";

static bool tag_in(const char *tag, const char *list)
{
    size_t n = strlen(tag);
    for (const char *p = strstr(list, tag); p; p = strstr(p + 1, tag))
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n]))
            return true;
    return false;
}

static bool has_word(const char *value, const char *word)
{
    return value && tag_in(word, value);
}

static bool ends_with(const char *s, const char *end)
{
    size_t n = strlen(s), e = strlen(end);
    if (n < e)
        return false;
    for (size_t i = 0; i < e; i++) {
        char c = s[n - e + i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != end[i])
            return false;
    }
    return true;
}

static int hex(char c)
{
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

/* The path in the ZIP that `href` points to from the file `from`, without "." and "..", and the
 * hash of its fragment. Links may be percent-encoded. Returns the length of the path. */
static size_t resolve_path(const char *from, const char *href, char *out, uint32_t *frag)
{
    size_t n = 0;
    const char *slash = strrchr(from, '/');
    if (slash && href[0] != '/') {
        n = (size_t)(slash - from) + 1;
        if (n >= PATH_MAX_)
            n = 0;
        memmove(out, from, n);
    }
    const char *p = href[0] == '/' ? href + 1 : href;
    while (*p && *p != '#' && *p != '?' && n < PATH_MAX_ - 1) {
        if (p[0] == '.' && p[1] == '/') {
            p += 2;
            continue;
        }
        if (p[0] == '.' && p[1] == '.' && p[2] == '/') {
            /* Up one folder: back over the last name. */
            if (n)
                n--;
            while (n && out[n - 1] != '/')
                n--;
            p += 3;
            continue;
        }
        /* One name, up to and including its slash. */
        while (*p && *p != '#' && *p != '?' && n < PATH_MAX_ - 1) {
            char c = *p++;
            if (c == '%' && hex(p[0]) >= 0 && hex(p[1]) >= 0) {
                c = (char)(hex(p[0]) * 16 + hex(p[1]));
                p += 2;
            }
            out[n++] = c;
            if (c == '/')
                break;
        }
    }
    out[n] = 0;
    const char *f = strchr(href, '#');
    *frag = f && f[1] ? hash(f + 1, strlen(f + 1), HASH_START) : 0;
    return n;
}

static void resolve(const char *from, const char *href, uint32_t *path, uint32_t *frag)
{
    char out[PATH_MAX_];
    *path = hash(out, resolve_path(from, href, out, frag), HASH_START);
}

/* Text of a title, an author or a chapter name: spaces folded, cut at a whole character. */
static void capture(job_t *j, uint8_t b)
{
    char *to = j->capture == CAPTURE_TITLE    ? j->info.title
               : j->capture == CAPTURE_AUTHOR ? j->info.author
                                              : j->capture_text;
    size_t size = j->capture == CAPTURE_TITLE    ? TITLE_MAX
                  : j->capture == CAPTURE_AUTHOR ? AUTHOR_MAX
                                                 : ENTRY_TITLE;
    if (b == ' ' || b == '\n' || b == '\t' || b == '\r') {
        if (!j->capture_len || to[j->capture_len - 1] == ' ')
            return;
        b = ' ';
    }
    if (j->capture_len + 1u >= size)
        return;
    to[j->capture_len++] = (char)b;
    to[j->capture_len] = 0;
}

static void capture_begin(job_t *j, int what)
{
    j->capture = (uint8_t)what;
    j->capture_len = 0;
    if (what == CAPTURE_ENTRY)
        j->capture_text[0] = 0;
}

/* Ends a captured text: no space at its end, no character cut in two. */
static void capture_end(job_t *j)
{
    char *to = j->capture == CAPTURE_TITLE    ? j->info.title
               : j->capture == CAPTURE_AUTHOR ? j->info.author
                                              : j->capture_text;
    size_t n = j->capture_len;
    size_t keep = n;
    while (keep && ((uint8_t)to[keep - 1] & 0xC0) == 0x80)
        keep--;
    if (keep && (uint8_t)to[keep - 1] >= 0xC0) {
        uint8_t lead = (uint8_t)to[keep - 1];
        size_t length = lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        n = n - (keep - 1) == length ? n : keep - 1;
    }
    while (n && to[n - 1] == ' ')
        n--;
    to[n] = 0;
    j->capture = CAPTURE_NONE;
}

static int spine_of(const job_t *j, uint32_t path)
{
    for (int s = 0; s < j->spine_count; s++)
        if (j->t.book.spine[s] == path)
            return s;
    return -1;
}

/* A chapter for the contents: its name goes to a file, where it goes stays in memory. */
static void add_entry(job_t *j, int spine, uint32_t frag, uint32_t offset, const char *title)
{
    char record[ENTRY_TITLE];
    if (spine < 0 || j->toc_count == TOC_MAX || !j->titles)
        return;
    memset(record, 0, sizeof record);
    strncpy(record, title, sizeof record - 1);
    if (!os_write(j->titles, record, sizeof record)) {
        j->trouble = card_trouble();
        return;
    }
    j->t.book.toc_spine[j->toc_count] = (uint16_t)spine;
    j->t.book.toc_frag[j->toc_count] = frag;
    j->t.book.toc_offset[j->toc_count] = offset;
    j->toc_count++;
}

static void add_link(job_t *j)
{
    capture_end(j);
    if (j->capture_text[0])
        add_entry(j, spine_of(j, j->link_path), j->link_frag, UINT32_MAX, j->capture_text);
    j->in_link = false;
}

/* --- The OPF --- */

static void opf_item(job_t *j, const xml_t *x)
{
    const char *id = xml_attr(x, "id"), *href = xml_attr(x, "href");
    const char *type = xml_attr(x, "media-type"), *props = xml_attr(x, "properties");
    if (!href || !type)
        return;
    uint32_t path, frag, id_hash = id ? hash(id, strlen(id), HASH_START) : 0;
    resolve(j->opf_path, href, &path, &frag);
    if (has_word(props, "nav") ||
        (!strcmp(type, "application/x-dtbncx+xml") && j->toc_kind != NAV)) {
        /* The path itself, since its links are relative to it. */
        resolve_path(j->opf_path, href, j->toc_path, &frag);
        j->toc_hash = path;
        j->toc_kind = has_word(props, "nav") ? NAV : NCX;
    }
    if ((has_word(props, "cover-image") || (id && id_hash == j->cover_id)) &&
        (!strcmp(type, "image/jpeg") || !strcmp(type, "image/jpg") || !strcmp(type, "image/png"))) {
        j->cover_hash = path;
        j->cover_kind = type[6] == 'j' ? 1 : 2;
    }
    if (id && strstr(type, "html") && j->manifest_count < MANIFEST_MAX && j->mode == JOB_FULL) {
        j->t.manifest.id[j->manifest_count] = id_hash;
        j->t.manifest.path[j->manifest_count] = path;
        j->manifest_count++;
    }
}

static void opf_itemref(job_t *j, const xml_t *x)
{
    const char *idref = xml_attr(x, "idref"), *linear = xml_attr(x, "linear");
    if (!idref || (linear && !strcmp(linear, "no")) || j->mode != JOB_FULL)
        return;
    uint32_t h = hash(idref, strlen(idref), HASH_START);
    for (int i = 0; i < j->manifest_count && j->spine_count < SPINE_MAX; i++) {
        if (j->t.manifest.id[i] == h) {
            j->t.manifest.spine[j->spine_count++] = j->t.manifest.path[i];
            return;
        }
    }
    j->incomplete |= j->spine_count == SPINE_MAX || j->manifest_count == MANIFEST_MAX;
}

/* --- Text --- */

static const char blocks[] = "p div li ul ol dl dt dd blockquote section article header footer "
                             "aside nav figure figcaption table tr td th caption pre address "
                             "center main body hr";
static const char *const skipped[] = {"head", "script", "style", "svg", "math"};

static int skipped_tag(const char *tag)
{
    for (size_t i = 0; i < sizeof skipped / sizeof *skipped; i++)
        if (!strcmp(tag, skipped[i]))
            return (int)i + 1;
    return 0;
}

static void end_paragraph(job_t *j, uint8_t next)
{
    uint32_t start = j->writer.start;
    if (writer_end_paragraph(&j->writer, next) && j->toc_kind == 0 && !j->heading_taken) {
        /* A book without contents: the first heading of each file names a chapter. */
        j->heading_taken = true;
        add_entry(j, j->spine_at, 0, start, j->writer.heading_text);
    }
}

/* An element with an id may be where a chapter of the contents starts. */
static void text_anchor(job_t *j, const char *id)
{
    uint32_t h = hash(id, strlen(id), HASH_START);
    for (int i = 0; i < j->toc_count; i++)
        if (j->t.book.toc_spine[i] == j->spine_at && j->t.book.toc_frag[i] == h &&
            j->t.book.toc_offset[i] & PROVISIONAL)
            j->t.book.toc_offset[i] = j->writer.offset;
}

static void text_open(job_t *j, const char *tag, const xml_t *x, bool empty)
{
    /* Only the element that started the skipping is counted, since HTML leaves elements such
     * as <meta> and <link> open. An empty element is closed right after it opens. */
    (void)empty;
    if (j->skip) {
        if (j->skip_tag == 1 && !strcmp(tag, "body"))
            j->skip = 0; /* A head that was never closed. */
        else if (skipped_tag(tag) == j->skip_tag)
            j->skip = (uint8_t)(j->skip + (j->skip < 255));
        if (j->skip)
            return;
    }
    if (skipped_tag(tag)) {
        j->skip = 1;
        j->skip_tag = (uint8_t)skipped_tag(tag);
        return;
    }
    const char *id = xml_attr(x, "id");
    if (id)
        text_anchor(j, id);
    if (tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' && !tag[2])
        end_paragraph(j, HEADING);
    else if (!strcmp(tag, "br"))
        writer_mark(&j->writer, BREAK);
    else if (tag_in(tag, blocks))
        end_paragraph(j, 0);
}

static void text_close(job_t *j, const char *tag)
{
    if (j->skip) {
        if (skipped_tag(tag) == j->skip_tag)
            j->skip--;
        return;
    }
    if (tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' && !tag[2])
        end_paragraph(j, FLUSH);
    else if (tag_in(tag, blocks))
        end_paragraph(j, 0);
}

/* --- Calls from the parser --- */

static void on_open(void *job, const char *tag, const xml_t *x, bool empty)
{
    job_t *j = job;
    switch (j->phase) {
    case PHASE_CONTAINER:
        if (!strcmp(tag, "rootfile") && !j->opf_path[0]) {
            const char *path = xml_attr(x, "full-path");
            if (path && strlen(path) < PATH_MAX_) {
                strcpy(j->opf_path, path);
                j->opf_hash = hash(path, strlen(path), HASH_START);
            }
        }
        break;
    case PHASE_ENCRYPTION:
        /* Fonts are often scrambled in open books. Text listed here is locked. */
        if (!strcmp(tag, "cipherreference")) {
            const char *uri = xml_attr(x, "uri");
            if (uri && (ends_with(uri, ".xhtml") || ends_with(uri, ".html") ||
                        ends_with(uri, ".htm") || ends_with(uri, ".opf")))
                j->trouble = LOCKED;
        }
        break;
    case PHASE_OPF:
        if (!strcmp(tag, "metadata")) {
            j->in_metadata = !empty;
        } else if (j->in_metadata && !strcmp(tag, "title") && !j->titled && !empty) {
            j->titled = true; /* The first title is the title of the book. */
            capture_begin(j, CAPTURE_TITLE);
        } else if (j->in_metadata && !strcmp(tag, "creator") && !j->info.author[0] && !empty) {
            capture_begin(j, CAPTURE_AUTHOR);
        } else if (!strcmp(tag, "meta") && has_word(xml_attr(x, "name"), "cover")) {
            const char *c = xml_attr(x, "content");
            if (c)
                j->cover_id = hash(c, strlen(c), HASH_START);
        } else if (!strcmp(tag, "item")) {
            opf_item(j, x);
        } else if (!strcmp(tag, "itemref")) {
            opf_itemref(j, x);
        }
        break;
    case PHASE_TOC:
        if (j->toc_kind == NAV) {
            if (!strcmp(tag, "nav") && has_word(xml_attr(x, "type"), "toc")) {
                j->in_toc = !empty;
            } else if (j->in_toc && !strcmp(tag, "a") && !empty) {
                const char *href = xml_attr(x, "href");
                if (href) {
                    resolve(j->toc_path, href, &j->link_path, &j->link_frag);
                    j->in_link = true;
                    capture_begin(j, CAPTURE_ENTRY);
                }
            }
        } else if (!strcmp(tag, "navmap")) {
            /* Not pageList or navList, whose points are pages and figures. */
            j->in_toc = !empty;
        } else if (!j->in_toc) {
            break;
        } else if (!strcmp(tag, "navpoint")) {
            capture_begin(j, CAPTURE_NONE);
            j->capture_text[0] = 0;
        } else if (!strcmp(tag, "text") && !empty) {
            capture_begin(j, CAPTURE_ENTRY);
        } else if (!strcmp(tag, "content")) {
            const char *src = xml_attr(x, "src");
            if (src) {
                resolve(j->toc_path, src, &j->link_path, &j->link_frag);
                add_entry(j, spine_of(j, j->link_path), j->link_frag, UINT32_MAX, j->capture_text);
            }
        }
        break;
    case PHASE_TEXT:
        text_open(j, tag, x, empty);
        break;
    }
}

static void on_close(void *job, const char *tag)
{
    job_t *j = job;
    switch (j->phase) {
    case PHASE_OPF:
        if (!strcmp(tag, "metadata"))
            j->in_metadata = false;
        if (j->capture && (!strcmp(tag, "title") || !strcmp(tag, "creator")))
            capture_end(j);
        break;
    case PHASE_TOC:
        if ((j->toc_kind == NAV && !strcmp(tag, "nav")) ||
            (j->toc_kind == NCX && !strcmp(tag, "navmap")))
            j->in_toc = false;
        else if (j->toc_kind == NAV && j->in_link && !strcmp(tag, "a"))
            add_link(j);
        else if (j->toc_kind == NCX && !strcmp(tag, "text") && j->capture)
            capture_end(j);
        break;
    case PHASE_TEXT:
        text_close(j, tag);
        break;
    }
}

static void on_text(void *job, uint8_t b)
{
    job_t *j = job;
    if (j->phase == PHASE_TEXT) {
        if (!j->skip)
            writer_byte(&j->writer, b);
    } else if (j->capture) {
        capture(j, b);
    }
}

static const xml_calls_t calls = {on_open, on_close, on_text};

void epub_begin(job_t *j, int phase)
{
    xml_start(&j->xml, &calls, j, phase == PHASE_TEXT ? wanted_text : wanted);
    j->capture = CAPTURE_NONE;
    j->skip = 0;
    j->in_toc = false;
    if (phase == PHASE_OPF) {
        j->titled = false;
        j->info.author[0] = 0;
    }
    if (phase == PHASE_TOC && j->toc_kind == NCX)
        j->capture_text[0] = 0;
    if (phase == PHASE_TEXT) {
        /* Chapters in this file start with it, until their element is found. */
        for (int i = 0; i < j->toc_count; i++)
            if (j->t.book.toc_spine[i] == j->spine_at && j->t.book.toc_offset[i] == UINT32_MAX)
                j->t.book.toc_offset[i] =
                    j->writer.offset | (j->t.book.toc_frag[i] ? PROVISIONAL : 0);
        writer_mark(&j->writer, CHAPTER);
        j->heading_taken = false;
    }
}

void epub_end(job_t *j, int phase)
{
    if (j->capture)
        capture_end(j);
    if (phase == PHASE_CONTAINER && !j->opf_path[0])
        j->trouble = BROKEN;
    if (phase == PHASE_OPF) {
        if (!j->info.title[0] || !j->titled)
            title_from_name(j->info.title, TITLE_MAX, j->name);
        if (j->mode == JOB_FULL && !j->spine_count)
            j->trouble = BROKEN;
    }
    if (phase == PHASE_TOC && !j->toc_count)
        j->toc_kind = 0; /* Empty contents: headings instead. */
    if (phase == PHASE_TEXT)
        end_paragraph(j, 0);
}
