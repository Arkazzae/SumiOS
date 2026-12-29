/* What the parts of the reader share.
 *
 * A book is turned once into plain text that is quick to page through. That text, its pages, its
 * contents and its cover live in /books/.reader/<hash of the file name>/, and the place where
 * somebody stopped lives in the same folder in a file of its own, which a new conversion leaves
 * alone. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sumios.h"

enum {
    SHELF_MAX = 256,
    SPINE_MAX = 512,
    TOC_MAX = 512,
    MANIFEST_MAX = 512,
    WINDOW = 32768, /* What deflate may look back on. */
    INPUT = 512,
    TITLE_MAX = 128,
    AUTHOR_MAX = 64,
    ENTRY_TITLE = 60, /* Bytes of a chapter name in the contents. */
    PATH_MAX_ = 256,  /* Of a file inside a book. */
    LINES = 6,
    PAGE_BYTES = 1536, /* A page never holds more, so that it fits the buffer of a page. */
    PAGE_AHEAD = PAGE_BYTES + 512,
    STEP = 4096, /* Bytes of text made per frame while a book is converted. */
    /* A book whose text is longer is taken for a broken one: a few MB of ZIP can inflate to
     * gigabytes, which would fill the card. The longest novels have a few MB. */
    TEXT_MAX = 32 << 20,
    IMAGE_MAX = 8 << 20, /* Bytes of a cover picture, for the same reason. */
};

/* The text of a converted book is UTF-8 with these marks. A paragraph ends with '\n' and may
 * start with HEADING or FLUSH (no indent). BREAK is a line break inside a paragraph, and CHAPTER
 * starts a new page. */
enum { HEADING = 1, FLUSH = 2, BREAK = 11, CHAPTER = 12 };

/* Why a book cannot be shown. */
typedef enum { FINE, BROKEN, LOCKED, NO_CARD, CARD_FULL, NO_BOOKS } trouble_t;

/* --- Files --- */

uint32_t hash(const void *data, size_t size, uint32_t h);
#define HASH_START 2166136261u
/* "/books/.reader/1a2b3c4d/name", or the folder alone when `name` is NULL. */
void cache_path(char *out, uint32_t book, const char *name);
/* Writes name.new, then puts it in the place of name. False when the card failed. */
bool replace_file(const char *path, const void *data, size_t size);
/* Reads a file of exactly `size` bytes, or what a swap that was cut short left in path.new. */
bool load_file(const char *path, void *data, size_t size);
uint32_t sum(const void *data, size_t size);
trouble_t card_trouble(void);

/* --- Reading a file a piece at a time --- */

typedef struct {
    os_file_t *file;
    uint32_t left; /* Bytes that may still be read. */
    uint32_t next; /* Where the next piece starts, for an input that shares its file. */
    uint16_t at, end;
    bool failed, shared;
    uint8_t data[INPUT];
} input_t;

void input_start(input_t *in, os_file_t *file, uint32_t from, uint32_t size);
/* An input that seeks before each read, so that several can read one file. */
void input_shared(input_t *in, os_file_t *file, uint32_t from, uint32_t size);
/* 0 and `failed` after the end. */
uint8_t input_byte(input_t *in);
bool input_skip(input_t *in, uint32_t n);

/* --- Inflate, RFC 1951 --- */

typedef enum { GOES_ON, ENDED, FAILED } flow_t;

typedef struct {
    input_t in;
    uint32_t bits;
    uint8_t count, state, method;
    bool last;
    uint16_t copy, distance;
    uint32_t stored;
    uint32_t made; /* Bytes made since the start. The window holds the last WINDOW of them. */
    uint16_t lit_count[16], lit_symbol[288], dist_count[16], dist_symbol[32];
    uint16_t lit_fast[256]; /* By the next 8 bits: length << 9 | symbol, 0 for a longer code. */
    uint8_t window[WINDOW];
} inflate_t;

/* `method` is 0 for stored bytes, 8 for deflate. */
void inflate_start(inflate_t *z, os_file_t *file, uint32_t from, uint32_t size, int method);
/* Makes about `budget` more bytes into the window. */
flow_t inflate_run(inflate_t *z, uint32_t budget);

/* --- ZIP, from its central directory --- */

typedef struct {
    uint32_t size, directory, directory_size, entries;
    uint32_t next_at, next; /* The entry zip_next gives next. */
} zip_t;

typedef struct {
    uint32_t name_hash, local;
    uint32_t bytes; /* Of its record in the directory. */
} zip_entry_t;

typedef struct {
    uint32_t at, packed;
    int method;
    bool locked;
} zip_data_t;

/* Finds the end of the central directory, reading at most `chunks` pieces. */
flow_t zip_find_end(zip_t *zip, input_t *in, os_file_t *file, uint32_t size, uint32_t *searched);
void zip_rewind(zip_t *zip, input_t *in, os_file_t *file);
/* The next entry of the directory. ENDED after the last. */
flow_t zip_next(zip_t *zip, input_t *in, zip_entry_t *entry);
bool zip_local(const zip_t *zip, os_file_t *file, uint32_t local, uint8_t *scratch, zip_data_t *d);

#include "picture.h"

/* --- XML, a byte at a time --- */

typedef struct xml xml_t;

typedef struct {
    void (*open)(void *job, const char *tag, const xml_t *x, bool empty);
    void (*close)(void *job, const char *tag);
    void (*text)(void *job, uint8_t byte);
} xml_calls_t;

enum { XML_VALUES = 384 };

struct xml {
    const xml_calls_t *calls;
    void *job;
    const char *wanted; /* Attributes to keep, as " id href ". */
    uint8_t state, quote, run, entity_len, name_len, attr_len;
    bool closing, keep, in_value;
    uint16_t values_len, value_start;
    char name[16], attr[16], entity[12];
    char values[XML_VALUES]; /* name\0value\0 for each attribute kept. */
};

void xml_start(xml_t *x, const xml_calls_t *calls, void *job, const char *wanted);
void xml_feed(xml_t *x, const uint8_t *data, size_t n);
const char *xml_attr(const xml_t *x, const char *name);
/* Appends a code point as UTF-8. Returns the new length. */
size_t utf8_put(char *out, size_t at, size_t size, uint32_t c);

/* --- Converting a book --- */

/* A book on the shelf. */
typedef struct {
    uint32_t book, recent; /* recent is 0 for a book never opened. */
    uint16_t name;         /* Record in the file of names. */
    uint16_t progress;     /* Permille. */
    char key[16];          /* For the order by title. */
} shelf_entry_t;

typedef struct {
    uint8_t version, stage, trouble, cover;
    uint32_t size, date; /* Of the book file when it was converted. */
    uint32_t text_size, pages;
    uint16_t chapters;
    char title[TITLE_MAX], author[AUTHOR_MAX];
    uint32_t check;
} info_t;

enum { INFO_VERSION = 2, TXT_VERSION = 3, STAGE_ABOUT = 1, STAGE_READY = 2 };

/* A chapter whose element has not been found yet points at the start of its file. */
#define PROVISIONAL 0x80000000u

/* The text a converter writes, paragraph by paragraph. */
typedef struct {
    os_file_t *file;
    uint32_t offset; /* Bytes written so far. */
    uint32_t start;  /* Of the paragraph that is open. */
    uint32_t code;   /* UTF-8 being decoded. */
    uint32_t broke;  /* The offset after the last BREAK, so that breaks in a row make one. */
    uint16_t used;
    uint8_t kind;     /* Of the paragraph that starts next: 0, HEADING or FLUSH. */
    bool open, space; /* A paragraph has text; a space waits before the next character. */
    bool heading;     /* The open paragraph is a heading. */
    bool failed;      /* The card failed, or the text grew past TEXT_MAX. */
    uint8_t need, heading_len;
    char heading_text[ENTRY_TITLE];
    char data[512];
} writer_t;

void writer_start(writer_t *w, os_file_t *file);
void writer_char(writer_t *w, uint32_t c);
void writer_byte(writer_t *w, uint8_t b); /* UTF-8 */
/* True when the paragraph that ended was a heading. */
bool writer_end_paragraph(writer_t *w, uint8_t next_kind);
void writer_mark(writer_t *w, uint8_t mark); /* BREAK or CHAPTER. */
bool writer_flush(writer_t *w);

typedef struct {
    uint8_t phase, then, mode, picture; /* picture: 1 JPEG, 2 PNG. */
    bool kind;                          /* TXT. */
    trouble_t trouble;
    uint32_t book, size, date;
    uint32_t done, total; /* For the progress line. */
    os_file_t *file, *out, *titles, *text;
    zip_t zip;
    uint32_t searched, fed, at, entry_size;
    uint32_t want[2], found[2]; /* found is 1 + the local header, 0 while not found. */
    uint32_t encryption;
    bool started, locate, card_failed;
    uint16_t spine_count, spine_at, toc_count, manifest_count, toc_written;
    uint32_t opf_hash, toc_hash, cover_hash, cover_id, link_path, link_frag;
    uint8_t toc_kind, cover_kind, capture, skip, skip_tag;
    bool in_metadata, in_toc, in_link, heading_taken, titled;
    bool incomplete; /* A part of the book was left out, which the end of its text says. */
    /* TXT: its encoding and how wide its lines are. */
    bool bad, cyrillic;
    uint8_t previous;
    uint32_t pairs, mixed;
    uint16_t line, longest, indent;
    uint32_t code;
    uint8_t need;
    info_t info;
    char name[OS_PATH_MAX + 1]; /* A shelf name or an absolute path from Files. */
    char opf_path[PATH_MAX_], toc_path[PATH_MAX_];
    uint8_t capture_len;
    char capture_text[ENTRY_TITLE];
    union {
        struct {
            xml_t xml;
            writer_t writer;
        };
        png_t png; /* Only once the text is done. */
    };
    union {
        struct {
            uint32_t spine[SPINE_MAX]; /* Shared with book.spine below. */
            uint32_t id[MANIFEST_MAX], path[MANIFEST_MAX];
        } manifest;
        struct {
            uint32_t spine[SPINE_MAX]; /* Hashes of paths, then where each starts in the ZIP. */
            uint8_t found[SPINE_MAX / 8];
            uint32_t toc_frag[TOC_MAX], toc_offset[TOC_MAX]; /* UINT32_MAX until it is known. */
            uint16_t toc_spine[TOC_MAX];
        } book;
        struct {
            uint32_t pages[64];
            uint16_t used;
            uint32_t start; /* Of the text in `text`. */
            uint32_t length;
            char text[4096];
        } pages;
        shelf_entry_t shelf[SHELF_MAX]; /* The app's, while only the light pass runs. */
    } t;
    union {
        inflate_t z;
        jpeg_t jpeg; /* Only once the picture is out of the book. */
        shrink_t shrink;
    };
} job_t;

enum { JOB_ABOUT, JOB_FULL };

/* Starts converting the book in /books/<name>. */
void job_start(job_t *j, const char *name, uint32_t book, int mode);
/* One step of at most a few milliseconds. ENDED when it is done or failed: see `trouble`. */
flow_t job_run(job_t *j);
void job_stop(job_t *j);
/* Permille of the work done. */
int job_progress(const job_t *j);

bool info_load(uint32_t book, info_t *info);
bool info_save(uint32_t book, info_t *info);
/* The title of a book that has none yet, from its file name. */
void title_from_name(char *out, size_t size, const char *name);
bool is_book(const char *name, bool *txt);

/* --- EPUB and TXT --- */

/* Phases of a job that epub.c and plain.c need to know. */
enum { PHASE_CONTAINER = 1, PHASE_ENCRYPTION, PHASE_OPF, PHASE_TOC, PHASE_TEXT };

/* Before and after one XML file of the book, in the phase that reads it. */
void epub_begin(job_t *j, int phase);
void epub_end(job_t *j, int phase);
void txt_rewind(job_t *j);
void txt_sniff(job_t *j, const uint8_t *data, size_t n);
void txt_feed(job_t *j, const uint8_t *data, size_t n);
void txt_end(job_t *j);

/* --- Pages --- */

typedef struct {
    uint16_t start, end; /* Bytes of the text given to layout_page. */
    uint8_t row;         /* 0 to 5. */
    bool heading;
    int8_t indent;
} line_t;

/* Lays out one page from the start of `text`, and returns where the next page starts. `before`
 * is the byte in front of the page, 0 at the start of the text. The result is the same for any
 * `n` from PAGE_AHEAD on, or when the text ends at `n`. */
size_t layout_page(const char *text, size_t n, uint8_t before, line_t *lines, int *count);

/* --- Drawing --- */

void draw_made_cover(gfx_surface_t *s, int x, int y, int w, int h, int radius, const char *title,
                     const char *author);
/* Lines of text that wrap at spaces, the last one ending with an ellipsis. Returns lines drawn. */
int draw_wrapped(gfx_surface_t *s, int x, int y, int width, int step, int max_lines,
                 const char *text, const gfx_style_t *style);
