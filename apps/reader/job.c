/* Converting a book, a few milliseconds per frame.
 *
 * An EPUB goes: the end of the ZIP, container.xml and encryption.xml, the OPF, the contents, the
 * place of each chapter in the ZIP, the chapters as text, the pages, the contents with places in
 * the text, and last the cover. A TXT file is read twice: once to learn its encoding and line
 * width, once for its text. Every file is written whole before `info` says the book is ready, so a
 * conversion that was cut short starts again from the beginning. */
#include <stdio.h>
#include <string.h>

#include "reader.h"
#include "text.h"

enum {
    OPEN,
    CONTAINER = PHASE_CONTAINER,
    ENCRYPTION = PHASE_ENCRYPTION,
    OPF = PHASE_OPF,
    TOC = PHASE_TOC,
    TEXT = PHASE_TEXT,
    END,
    FIND,
    FIND_OPF,
    AFTER_OPF,
    LOCATE,
    PAGES,
    CONTENTS,
    COVER,
    UNPACK,
    PICTURE,
    SHRINK,
    FINISH,
    SNIFF,
    PLAIN,
    STOPPED,
};

enum { UNIT = 256 }; /* Parts of the progress line for each file of the book. */
enum { ENTRIES_PER_STEP = 64, PAGES_PER_STEP = 16, COPY_PER_STEP = 64, CHAPTERS_PER_STEP = 8 };

/* --- The text that is written --- */

void writer_start(writer_t *w, os_file_t *file)
{
    memset(w, 0, sizeof *w);
    w->file = file;
    w->kind = FLUSH;
}

bool writer_flush(writer_t *w)
{
    if (w->used && !w->failed && !os_write(w->file, w->data, w->used))
        w->failed = true;
    w->used = 0;
    return !w->failed;
}

static void out(writer_t *w, uint8_t b)
{
    if (w->offset == TEXT_MAX) {
        w->failed = true;
        return;
    }
    if (w->used == sizeof w->data)
        writer_flush(w);
    w->data[w->used++] = (char)b;
    w->offset++;
}

static bool blank(uint32_t c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0xA0 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000;
}

static bool invisible(uint32_t c)
{
    return c < 0x20 || c == 0x7F || c == 0xAD || (c >= 0x200B && c <= 0x200D) || c == 0x2060 ||
           c == 0xFEFF || (c >= 0x80 && c < 0xA0);
}

void writer_char(writer_t *w, uint32_t c)
{
    if (blank(c)) {
        w->space = w->open;
        return;
    }
    if (invisible(c))
        return;
    if (!w->open) {
        w->heading = w->kind == HEADING;
        if (w->kind)
            out(w, w->kind);
        w->start = w->offset - (w->kind ? 1 : 0);
        w->open = true;
        w->space = false;
        w->heading_len = 0;
    }
    char bytes[4];
    size_t n = utf8_put(bytes, 0, sizeof bytes, c);
    if (w->space)
        out(w, ' ');
    w->space = false;
    for (size_t i = 0; i < n; i++)
        out(w, (uint8_t)bytes[i]);
    if (w->heading) {
        if (w->heading_len && c == ' ')
            return;
        w->heading_len =
            (uint8_t)utf8_put(w->heading_text, w->heading_len, sizeof w->heading_text - 1, c);
    }
}

void writer_byte(writer_t *w, uint8_t b)
{
    if (b < 0x80) {
        if (w->need)
            writer_char(w, 0xFFFD);
        w->need = 0;
        writer_char(w, b);
    } else if (b < 0xC0) {
        if (!w->need) {
            writer_char(w, 0xFFFD);
            return;
        }
        w->code = w->code << 6 | (b & 63);
        if (!--w->need)
            writer_char(w, w->code);
    } else {
        if (w->need)
            writer_char(w, 0xFFFD);
        w->need = b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
        w->code = b & (b < 0xE0 ? 31 : b < 0xF0 ? 15 : 7);
        if (b >= 0xF8)
            w->need = 0;
    }
}

bool writer_end_paragraph(writer_t *w, uint8_t next_kind)
{
    bool was_heading = w->open && w->heading;
    if (w->open) {
        out(w, '\n');
        w->open = false;
        w->kind = next_kind;
    } else if (next_kind == HEADING || (next_kind == FLUSH && w->kind == HEADING)) {
        w->kind = next_kind;
    }
    w->space = false;
    w->heading_text[w->heading_len] = 0;
    return was_heading;
}

void writer_mark(writer_t *w, uint8_t mark)
{
    if (mark == BREAK) {
        if (w->open && w->broke != w->offset) {
            out(w, BREAK);
            w->broke = w->offset;
        }
        w->space = false;
        return;
    }
    writer_end_paragraph(w, FLUSH);
    if (w->offset)
        out(w, CHAPTER);
    w->kind = FLUSH;
}

/* --- Steps --- */

static void fail(job_t *j, trouble_t why)
{
    if (j->trouble == FINE) {
        j->trouble = why;
        /* When the card failed, the book may be fine: it is not marked as unreadable. */
        j->card_failed = os_error() != OS_OK;
    }
    j->phase = STOPPED;
}

/* A read failed: the card, or the book. */
static void read_failed(job_t *j)
{
    fail(j, os_error() == OS_NO_CARD ? NO_CARD : BROKEN);
}

static void find(job_t *j, uint32_t a, uint32_t b, uint8_t then, bool locate)
{
    j->locate = locate;
    j->want[0] = a;
    j->want[1] = b;
    memset(j->found, 0, sizeof j->found);
    j->then = then;
    j->phase = FIND;
    zip_rewind(&j->zip, &j->z.in, j->file);
}

static void find_step(job_t *j)
{
    zip_entry_t e;
    /* Names can be 64 KB long, so the bytes count as well. */
    for (uint32_t i = 0, bytes = 0; i < ENTRIES_PER_STEP && bytes < STEP; i++, bytes += e.bytes) {
        flow_t f = zip_next(&j->zip, &j->z.in, &e);
        if (f == ENDED) {
            j->phase = j->then;
            j->started = false;
            return;
        }
        if (f == FAILED) {
            if (os_error() == OS_NO_CARD)
                read_failed(j);
            else
                fail(j, BROKEN);
            return;
        }
        for (int k = 0; k < 2; k++) {
            if (e.name_hash == j->want[k] && !j->found[k]) {
                j->found[k] = e.local + 1; /* 0 means not found. */
            }
        }
        if (j->locate) {
            for (int s = 0; s < j->spine_count; s++) {
                if (!(j->t.book.found[s / 8] & 1 << s % 8) && j->t.book.spine[s] == e.name_hash) {
                    j->t.book.spine[s] = e.local;
                    j->t.book.found[s / 8] |= (uint8_t)(1 << s % 8);
                }
            }
        }
    }
}

/* Starts inflating the entry whose local header is at `local`. */
static bool entry_start(job_t *j, uint32_t local)
{
    zip_data_t d;
    uint8_t scratch[32];
    if (!zip_local(&j->zip, j->file, local, scratch, &d)) {
        if (os_error() == OS_NO_CARD)
            read_failed(j);
        return false;
    }
    if (d.locked) {
        fail(j, LOCKED);
        return false;
    }
    inflate_start(&j->z, j->file, d.at, d.packed, d.method);
    j->fed = 0;
    j->entry_size = d.packed;
    return true;
}

/* Inflates the next piece and gives it to the parser. */
static flow_t entry_step(job_t *j, uint32_t budget)
{
    flow_t f = inflate_run(&j->z, budget);
    while (j->fed != j->z.made) {
        uint32_t at = j->fed & (WINDOW - 1), n = j->z.made - j->fed;
        if (n > WINDOW - at)
            n = WINDOW - at;
        if (j->phase == PLAIN)
            txt_feed(j, j->z.window + at, n);
        else if (j->phase == SNIFF)
            txt_sniff(j, j->z.window + at, n);
        else
            xml_feed(&j->xml, j->z.window + at, n);
        j->fed += n;
    }
    if (f == FAILED && j->z.in.failed && os_error() == OS_NO_CARD)
        read_failed(j);
    return f;
}

static os_file_t *create(job_t *j, const char *name);

/* Contents that cannot be read are left out: the headings name the chapters instead. */
static void contents_unread(job_t *j, uint8_t next)
{
    if (j->titles)
        os_close(j->titles);
    j->titles = create(j, "titles");
    j->toc_count = 0;
    j->toc_kind = 0;
    j->started = false;
    if (j->phase != STOPPED)
        j->phase = next;
}

/* An XML file of the book, start to end, then the next phase. The contents may fail alone. */
static void xml_step(job_t *j, uint32_t found, uint8_t next)
{
    bool contents = j->phase == TOC;
    if (!j->started) {
        j->started = true;
        if (!found || !entry_start(j, found - 1)) {
            if (j->phase == STOPPED)
                return;
            if (contents)
                contents_unread(j, next);
            else
                fail(j, BROKEN);
            return;
        }
        epub_begin(j, j->phase);
    }
    flow_t f = entry_step(j, STEP);
    if (j->phase == STOPPED)
        return;
    if (f == FAILED) {
        if (contents)
            contents_unread(j, next);
        else
            fail(j, BROKEN);
    } else if (f == ENDED) {
        j->started = false;
        epub_end(j, j->phase);
        if (j->trouble != FINE)
            fail(j, j->trouble);
        else
            j->phase = next;
    }
}

static os_file_t *create(job_t *j, const char *name)
{
    char path[PATH_MAX_];
    cache_path(path, j->book, name);
    os_file_t *f = os_open(path, OS_WRITE);
    if (!f)
        fail(j, card_trouble());
    return f;
}

static void close_file(job_t *j, os_file_t **f)
{
    if (*f && !os_close(*f))
        fail(j, card_trouble());
    *f = NULL;
}

/* Said at the end of a book that is not all there. */
static void say_incomplete(writer_t *w)
{
    writer_mark(w, CHAPTER);
    for (const char *p = text_in(os_language(), TEXT_INCOMPLETE); *p; p++)
        writer_byte(w, (uint8_t)*p);
}

/* One chapter of the book, or a piece of it. Returns false when the frame has had enough. */
static bool chapter_step(job_t *j, uint32_t *budget)
{
    if (!j->started) {
        if (j->spine_at == j->spine_count) {
            if (j->incomplete && j->writer.offset)
                say_incomplete(&j->writer);
            writer_end_paragraph(&j->writer, 0);
            if (!writer_flush(&j->writer))
                fail(j, card_trouble());
            else if (!j->writer.offset)
                fail(j, BROKEN);
            j->info.text_size = j->writer.offset;
            close_file(j, &j->out);
            if (j->phase != STOPPED)
                j->phase = CONTENTS; /* Before the pages, which take the memory of the chapters. */
            return false;
        }
        uint16_t s = j->spine_at;
        if (!(j->t.book.found[s / 8] & 1 << s % 8) || !entry_start(j, j->t.book.spine[s])) {
            j->spine_at++; /* A chapter that is not there is left out. */
            j->incomplete = true;
            return j->phase != STOPPED;
        }
        j->started = true;
        epub_begin(j, TEXT);
    }
    uint32_t before = j->z.made;
    flow_t f = entry_step(j, *budget);
    uint32_t made = j->z.made - before;
    *budget = made < *budget ? *budget - made : 0;
    if (j->phase == STOPPED)
        return false;
    if (j->writer.failed) {
        fail(j, card_trouble());
        return false;
    }
    if (f != GOES_ON) {
        j->incomplete |= f == FAILED;
        epub_end(j, TEXT);
        if (j->trouble != FINE) {
            fail(j, j->trouble);
            return false;
        }
        j->started = false;
        j->spine_at++;
    }
    /* Within a file, by the share of its packed bytes read, so that a book of one large file
     * moves too. */
    j->done = (uint32_t)j->spine_at * UNIT;
    if (j->started && j->entry_size)
        j->done += (uint32_t)((uint64_t)UNIT * (j->entry_size - j->z.in.left) / j->entry_size);
    return *budget > 0;
}

/* Small chapters share a frame: each costs a few reads of the card, so at most a few of them. */
static void text_step(job_t *j)
{
    uint32_t budget = STEP;
    for (int files = 0; files < CHAPTERS_PER_STEP && chapter_step(j, &budget); files++)
        ;
}

/* --- Pages --- */

static bool pages_flush(job_t *j)
{
    if (j->t.pages.used && !os_write(j->out, j->t.pages.pages, j->t.pages.used * 4u)) {
        fail(j, card_trouble());
        return false;
    }
    j->t.pages.used = 0;
    return true;
}

static void pages_step(job_t *j)
{
    if (!j->started) {
        char path[PATH_MAX_];
        cache_path(path, j->book, "text");
        j->text = os_open(path, OS_READ);
        j->out = create(j, "pages");
        if (!j->text || !j->out) {
            fail(j, card_trouble());
            return;
        }
        j->started = true;
        j->t.pages.start = j->t.pages.length = 0;
        j->t.pages.used = 0;
        j->at = 0;
        j->info.pages = 0;
    }
    line_t lines[LINES];
    for (int i = 0; i < PAGES_PER_STEP && j->at < j->info.text_size; i++) {
        /* Enough text for a page after `at` in the buffer. */
        uint32_t rel = j->at - j->t.pages.start;
        if (j->t.pages.length - rel < PAGE_AHEAD &&
            j->t.pages.start + j->t.pages.length < j->info.text_size) {
            uint32_t from = j->at ? j->at - 1 : 0;
            size_t got;
            if (!os_seek(j->text, from) ||
                !(got = os_read(j->text, j->t.pages.text, sizeof j->t.pages.text))) {
                read_failed(j);
                return;
            }
            j->t.pages.start = from;
            j->t.pages.length = (uint32_t)got;
            rel = j->at - from;
        }
        if (rel >= j->t.pages.length) {
            read_failed(j); /* The text is shorter than what was written. */
            return;
        }
        int count;
        uint8_t before = rel ? (uint8_t)j->t.pages.text[rel - 1] : 0;
        size_t next =
            layout_page(j->t.pages.text + rel, j->t.pages.length - rel, before, lines, &count);
        if (count) {
            if (j->t.pages.used == 64 && !pages_flush(j))
                return;
            j->t.pages.pages[j->t.pages.used++] = j->at;
            j->info.pages++;
        }
        j->at += (uint32_t)(next ? next : j->t.pages.length - rel);
    }
    j->done =
        (uint32_t)j->spine_count * UNIT + (uint32_t)((uint64_t)j->at * j->spine_count * UNIT / 4 /
                                                     (j->info.text_size ? j->info.text_size : 1));
    if (j->at < j->info.text_size)
        return;
    os_close(j->text);
    j->text = NULL;
    if (!pages_flush(j))
        return;
    close_file(j, &j->out);
    if (!j->info.pages)
        fail(j, BROKEN);
    j->started = false;
    if (j->phase != STOPPED)
        j->phase = COVER;
}

/* The contents: names from the file of titles, places from memory, without the chapters whose
 * place was never found. */
static void contents_step(job_t *j)
{
    if (!j->started) {
        char path[PATH_MAX_];
        close_file(j, &j->titles);
        cache_path(path, j->book, "titles");
        j->titles = os_open(path, OS_READ);
        j->out = create(j, "toc");
        if (!j->out || (!j->titles && j->toc_count)) {
            fail(j, card_trouble());
            return;
        }
        j->started = true;
        j->toc_written = 0;
        j->info.chapters = 0;
        j->at = 0;
    }
    for (int i = 0; i < COPY_PER_STEP && j->toc_written < j->toc_count; i++, j->toc_written++) {
        uint8_t record[4 + ENTRY_TITLE];
        uint32_t offset = j->t.book.toc_offset[j->toc_written];
        if (os_read(j->titles, record + 4, ENTRY_TITLE) != ENTRY_TITLE) {
            read_failed(j);
            return;
        }
        if (offset != UINT32_MAX)
            offset &= ~PROVISIONAL;
        if (offset >= j->info.text_size)
            continue;
        memcpy(record, &offset, 4);
        if (!os_write(j->out, record, sizeof record)) {
            fail(j, card_trouble());
            return;
        }
        j->info.chapters++;
    }
    if (j->toc_written < j->toc_count)
        return;
    if (j->titles)
        os_close(j->titles);
    j->titles = NULL;
    close_file(j, &j->out);
    char path[PATH_MAX_];
    cache_path(path, j->book, "titles");
    os_remove(path);
    j->started = false;
    j->phase = PAGES;
}

/* --- The cover --- */

static const uint8_t cover_sizes[3][2] = {{COVER_W, COVER_H}, {68, 96}, {50, 71}};

static void remove_file(job_t *j, const char *name)
{
    char path[PATH_MAX_];
    cache_path(path, j->book, name);
    os_remove(path);
}

/* The book has no picture that can be used: the app makes a cover from its title. */
static void no_cover(job_t *j)
{
    if (j->out)
        os_close(j->out);
    if (j->text)
        os_close(j->text);
    j->out = j->text = NULL;
    remove_file(j, "image");
    j->info.cover = COVER_NONE;
    j->started = false;
    j->phase = FINISH;
}

/* A write failed: the card is full or gone, which says nothing about the book. The text is
 * kept, and the cover is tried again the next time. */
static void cover_failed(job_t *j)
{
    trouble_t t = card_trouble();
    no_cover(j);
    if (t != FINE)
        j->info.cover = COVER_UNKNOWN;
}

static void cover_begin(job_t *j)
{
    info_t old;
    /* Already made by the light pass over this very file. */
    if (j->mode == JOB_FULL && info_load(j->book, &old) && old.size == j->size &&
        old.date == j->date && old.cover != COVER_UNKNOWN) {
        j->info.cover = old.cover;
        j->phase = FINISH;
        return;
    }
    if (j->kind || !j->cover_hash) {
        j->info.cover = COVER_NONE;
        j->phase = FINISH;
        return;
    }
    find(j, j->cover_hash, 0, UNPACK, false);
}

/* The picture is copied out of the book, so that its decoder can read it without the window. */
static void unpack_step(job_t *j)
{
    if (!j->started) {
        zip_data_t d;
        uint8_t scratch[32];
        if (!j->found[0] || !zip_local(&j->zip, j->file, j->found[0] - 1, scratch, &d) ||
            d.locked) {
            no_cover(j);
            return;
        }
        j->out = create(j, "image");
        if (j->phase == STOPPED)
            return;
        inflate_start(&j->z, j->file, d.at, d.packed, d.method);
        j->fed = 0;
        j->picture = 0;
        j->started = true;
    }
    flow_t f = inflate_run(&j->z, STEP);
    if (j->z.made > IMAGE_MAX) {
        no_cover(j);
        return;
    }
    while (j->fed != j->z.made) {
        uint32_t at = j->fed & (WINDOW - 1), n = j->z.made - j->fed;
        if (n > WINDOW - at)
            n = WINDOW - at;
        const uint8_t *data = j->z.window + at;
        if (!j->picture) {
            /* What the picture is, from its first byte. */
            j->picture = data[0] == 0xFF ? 1 : data[0] == 0x89 ? 2 : 3;
            if (j->picture == 2)
                memset(&j->png, 0, offsetof(png_t, row));
        }
        bool ok = j->picture == 1   ? os_write(j->out, data, n)
                  : j->picture == 2 ? png_unpack(&j->png, data, n, j->out)
                                    : false;
        if (!ok) {
            if (j->picture == 1 || (j->picture == 2 && j->png.card))
                cover_failed(j);
            else
                no_cover(j);
            return;
        }
        j->fed += n;
    }
    if (f == FAILED) {
        if (j->z.in.failed && os_error() == OS_NO_CARD)
            read_failed(j);
        else
            no_cover(j);
        return;
    }
    if (f == GOES_ON && !(j->picture == 2 && j->png.ended))
        return;
    close_file(j, &j->out);
    if (j->phase == STOPPED)
        return;
    if (j->picture == 2 && !png_unpacked(&j->png)) {
        no_cover(j);
        return;
    }
    j->started = false;
    j->phase = PICTURE;
}

static void picture_step(job_t *j)
{
    if (!j->started) {
        char path[PATH_MAX_];
        os_entry_t e;
        cache_path(path, j->book, "image");
        if (!os_look(path, &e) || !(j->text = os_open(path, OS_READ))) {
            cover_failed(j);
            return;
        }
        j->out = create(j, cover_name(COVER_W));
        if (j->phase == STOPPED)
            return;
        j->started = true;
        if (j->picture == 1) {
            jpeg_start(&j->jpeg, j->text, e.size, j->out);
        } else if (!png_start(&j->png, &j->z, j->text, e.size, j->out)) {
            no_cover(j);
            return;
        }
    }
    flow_t f = j->picture == 1 ? jpeg_step(&j->jpeg) : png_step(&j->png, &j->z);
    uint32_t all = (uint32_t)j->spine_count * UNIT, base = all + all / 4, part = all / 8 + UNIT;
    if (j->picture == 1 && j->jpeg.mcus_y)
        j->done = base + part * j->jpeg.row / j->jpeg.mcus_y;
    else if (j->picture == 2 && j->png.height)
        j->done = base + part * j->png.y / j->png.height;
    if (f == GOES_ON)
        return;
    bool card = (j->picture == 1 ? j->jpeg.sink.failed : j->png.sink.failed);
    if (f == FAILED) {
        if (card)
            cover_failed(j);
        else
            no_cover(j);
        return;
    }
    os_close(j->text);
    j->text = NULL;
    close_file(j, &j->out);
    if (j->phase == STOPPED)
        return;
    remove_file(j, "image");
    j->started = false;
    j->at = 1;
    j->phase = SHRINK;
}

/* The two covers of the shelf, made from the large one. */
static void shrink_phase(job_t *j)
{
    if (!j->started) {
        char path[PATH_MAX_];
        cache_path(path, j->book, cover_name(COVER_W));
        if (!(j->text = os_open(path, OS_READ))) {
            cover_failed(j);
            return;
        }
        j->out = create(j, cover_name(cover_sizes[j->at][0]));
        if (j->phase == STOPPED)
            return;
        j->started = true;
        if (!shrink_start(&j->shrink, j->text, j->out, cover_sizes[j->at][0],
                          cover_sizes[j->at][1])) {
            no_cover(j);
            return;
        }
    }
    flow_t f = shrink_step(&j->shrink);
    if (f == GOES_ON)
        return;
    if (f == FAILED) {
        cover_failed(j);
        return;
    }
    os_close(j->text);
    j->text = NULL;
    close_file(j, &j->out);
    j->started = false;
    if (j->phase != STOPPED && ++j->at == 3) {
        j->info.cover = COVER_MADE;
        j->phase = FINISH;
    }
}

static void finish(job_t *j)
{
    j->info.stage = j->mode == JOB_FULL ? STAGE_READY : STAGE_ABOUT;
    j->info.trouble = FINE;
    j->info.size = j->size;
    j->info.date = j->date;
    if (!info_save(j->book, &j->info))
        fail(j, card_trouble());
    else
        j->phase = STOPPED;
    j->done = j->total;
}

/* --- Starting --- */

static void open_book(job_t *j)
{
    char path[OS_PATH_MAX + 1];
    os_entry_t e;
    if (*j->name == '/')
        strcpy(path, j->name);
    else
        snprintf(path, sizeof path, "/books/%.*s", OS_NAME_MAX, j->name);
    if (!os_look(path, &e) || e.folder) {
        fail(j, os_error() == OS_NO_CARD ? NO_CARD : BROKEN);
        return;
    }
    j->size = e.size;
    j->date = e.changed;
    j->file = os_open(path, OS_READ);
    if (!j->file) {
        read_failed(j);
        return;
    }
    if (*j->name == '/')
        os_make_folder("/books");
    os_make_folder("/books/.reader");
    cache_path(path, j->book, NULL);
    os_make_folder(path);
    if (os_error() != OS_OK && os_error() != OS_EXISTS) {
        fail(j, card_trouble());
        return;
    }
    if (j->mode == JOB_FULL) {
        j->out = create(j, "text");
        if (j->phase == STOPPED)
            return;
        writer_start(&j->writer, j->out);
    }
    if (j->kind) {
        inflate_start(&j->z, j->file, 0, j->size, 0);
        j->fed = 0;
        j->phase = SNIFF;
    } else {
        j->phase = END;
        j->searched = 0;
    }
}

void job_start(job_t *j, const char *name, uint32_t book, int mode)
{
    bool txt;
    memset(j, 0, offsetof(job_t, t));
    j->z.in.file = NULL;
    snprintf(j->name, sizeof j->name, "%s", name);
    j->book = book;
    j->mode = (uint8_t)mode;
    is_book(name, &txt);
    j->kind = txt;
    j->info.version = txt ? TXT_VERSION : INFO_VERSION;
    j->phase = OPEN;
    j->total = 1;
    const char *leaf = strrchr(name, '/');
    title_from_name(j->info.title, sizeof j->info.title, leaf ? leaf + 1 : name);
}

flow_t job_run(job_t *j)
{
    switch (j->phase) {
    case OPEN:
        open_book(j);
        break;
    case END: {
        flow_t f = zip_find_end(&j->zip, &j->z.in, j->file, j->size, &j->searched);
        if (f == FAILED)
            fail(j, os_error() == OS_NO_CARD ? NO_CARD : BROKEN);
        else if (f == ENDED)
            find(j, hash("META-INF/container.xml", 22, HASH_START),
                 hash("META-INF/encryption.xml", 23, HASH_START), CONTAINER, false);
        break;
    }
    case FIND:
        find_step(j);
        break;
    case CONTAINER:
        j->encryption = j->found[1];
        xml_step(j, j->found[0], j->encryption ? ENCRYPTION : FIND_OPF);
        break;
    case ENCRYPTION:
        xml_step(j, j->encryption, FIND_OPF);
        break;
    case FIND_OPF:
        find(j, j->opf_hash, 0, OPF, false);
        break;
    case OPF:
        xml_step(j, j->found[0], AFTER_OPF);
        break;
    case AFTER_OPF:
        if (j->mode == JOB_ABOUT) {
            j->phase = COVER;
        } else {
            uint32_t all = (uint32_t)j->spine_count * UNIT;
            j->total = all + all / 4 + all / 8 + 2 * UNIT;
            j->titles = create(j, "titles");
            if (j->phase != STOPPED)
                find(j, j->toc_hash, j->cover_hash, TOC, false);
        }
        break;
    case TOC:
        if (j->found[0]) {
            xml_step(j, j->found[0], LOCATE);
        } else {
            j->toc_kind = 0;
            j->phase = LOCATE;
        }
        if (j->phase == LOCATE) {
            memset(j->t.book.found, 0, sizeof j->t.book.found);
            find(j, 0, 0, TEXT, true);
            j->spine_at = 0;
        }
        break;
    case TEXT:
        text_step(j);
        break;
    case SNIFF:
    case PLAIN: {
        flow_t f = entry_step(j, 2 * STEP);
        if (j->phase == STOPPED)
            break;
        if (j->writer.failed) {
            fail(j, card_trouble());
        } else if (f == FAILED) {
            read_failed(j);
        } else if (f == ENDED && j->phase == SNIFF) {
            inflate_start(&j->z, j->file, 0, j->size, 0);
            j->fed = 0;
            j->phase = PLAIN;
            txt_rewind(j);
        } else if (f == ENDED) {
            txt_end(j);
            if (!writer_flush(&j->writer)) {
                fail(j, card_trouble());
                break;
            }
            j->info.text_size = j->writer.offset;
            close_file(j, &j->out);
            if (j->phase != STOPPED)
                j->phase = PAGES;
            if (!j->info.text_size)
                fail(j, BROKEN);
        }
        j->done = (uint32_t)((uint64_t)j->z.made * 2 / (j->size ? j->size : 1)) +
                  (j->phase == PLAIN ? 2 : 0);
        j->total = 6;
        break;
    }
    case PAGES:
        pages_step(j);
        break;
    case CONTENTS:
        contents_step(j);
        break;
    case COVER:
        cover_begin(j);
        break;
    case UNPACK:
        unpack_step(j);
        break;
    case PICTURE:
        picture_step(j);
        break;
    case SHRINK:
        shrink_phase(j);
        break;
    case FINISH:
        finish(j);
        break;
    }
    if (j->phase != STOPPED)
        return GOES_ON;
    job_stop(j);
    return ENDED;
}

void job_stop(job_t *j)
{
    os_file_t **files[] = {&j->file, &j->out, &j->titles, &j->text};
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        if (*files[i])
            os_close(*files[i]);
        *files[i] = NULL;
    }
    if (j->mode == JOB_FULL && (j->trouble != FINE || j->info.stage != STAGE_READY)) {
        /* An unfinished text can be large, and it is made again anyway. */
        remove_file(j, "text");
        remove_file(j, "pages");
    }
    if ((j->trouble == BROKEN || j->trouble == LOCKED) && !j->card_failed) {
        /* Remembered, so that the shelf can say it without trying again. */
        j->info.stage = STAGE_ABOUT;
        j->info.trouble = (uint8_t)j->trouble;
        j->info.size = j->size;
        j->info.date = j->date;
        info_save(j->book, &j->info);
    }
    j->phase = STOPPED;
}

int job_progress(const job_t *j)
{
    uint32_t total = j->total ? j->total : 1;
    uint32_t done = j->done < total ? j->done : total;
    return (int)(done * 1000 / total);
}
