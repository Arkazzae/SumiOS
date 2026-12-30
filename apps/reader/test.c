#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "stage/stage.h"
#include "test.h"
#include "test_pictures.h"
#include "text.h"
#include "words.h"

extern const os_app_t app_reader;

/* --- Books made here, from invented text --- */

typedef struct {
    uint8_t data[1 << 18];
    size_t size;
    uint8_t directory[1 << 16];
    size_t directory_size;
    int count;
} zip_maker_t;

static zip_maker_t zm;

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFF;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = c >> 1 ^ (0xEDB88320 & (0 - (c & 1)));
    }
    return ~c;
}

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

static void zip_begin(void)
{
    zm.size = zm.directory_size = 0;
    zm.count = 0;
}

/* `packed` is NULL for a stored entry, or deflate data that makes `data`. */
static void zip_add_packed(const char *name, const void *data, size_t size, const void *packed,
                           size_t packed_size)
{
    size_t n = strlen(name), local = zm.size;
    const void *body = packed ? packed : data;
    size_t body_size = packed ? packed_size : size;
    uint8_t *h = zm.data + zm.size;
    memset(h, 0, 30);
    put32(h, 0x04034b50);
    put16(h + 4, 20);
    put16(h + 8, packed ? 8 : 0);
    put32(h + 14, crc32(data, size));
    put32(h + 18, (uint32_t)body_size);
    put32(h + 22, (uint32_t)size);
    put16(h + 26, (unsigned)n);
    memcpy(h + 30, name, n);
    memcpy(h + 30 + n, body, body_size);
    zm.size += 30 + n + body_size;
    uint8_t *c = zm.directory + zm.directory_size;
    memset(c, 0, 46);
    put32(c, 0x02014b50);
    put16(c + 4, 20);
    put16(c + 6, 20);
    memcpy(c + 10, h + 8, 2);
    memcpy(c + 16, h + 14, 12);
    put16(c + 28, (unsigned)n);
    put32(c + 42, (uint32_t)local);
    memcpy(c + 46, name, n);
    zm.directory_size += 46 + n;
    zm.count++;
}

static void zip_add(const char *name, const char *text)
{
    zip_add_packed(name, text, strlen(text), NULL, 0);
}

static void zip_end(const char *path)
{
    size_t at = zm.size;
    memcpy(zm.data + zm.size, zm.directory, zm.directory_size);
    zm.size += zm.directory_size;
    uint8_t *e = zm.data + zm.size;
    memset(e, 0, 22);
    put32(e, 0x06054b50);
    put16(e + 8, (unsigned)zm.count);
    put16(e + 10, (unsigned)zm.count);
    put32(e + 12, (uint32_t)zm.directory_size);
    put32(e + 16, (uint32_t)at);
    zm.size += 22;
    stage_bytes(path, zm.data, zm.size);
}

/* Two chapters of an invented book, and what zlib made of them: one block with the fixed codes,
 * one with codes of its own. */
static const char harbour_one[] =
    "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Harbour</title></head><body>"
    "<h1 id=\"one\">The harbour at night</h1><p>Lanterns swung over the water, and the boat"
    "s knocked softly against the pier.</p><p>Nora counted them twice &amp; then a third "
    "time, because the numbers kept changing&#8230;</p></body></html>";
static const uint8_t harbour_one_packed[271] = {
    0xb3, 0xc9, 0x28, 0xc9, 0xcd, 0x51, 0xa8, 0xc8, 0xcd, 0xc9, 0x2b, 0xb6, 0x55, 0xca, 0x28, 0x29,
    0x29, 0xb0, 0xd2, 0xd7, 0x2f, 0x2f, 0x2f, 0xd7, 0x2b, 0x37, 0xd6, 0xcb, 0x2f, 0x4a, 0xd7, 0x37,
    0xb4, 0xb4, 0xb4, 0xd4, 0xaf, 0x00, 0xa9, 0x51, 0xb2, 0xb3, 0xc9, 0x48, 0x4d, 0x4c, 0xb1, 0xb3,
    0x29, 0xc9, 0x2c, 0xc9, 0x49, 0xb5, 0xf3, 0x48, 0x2c, 0x4a, 0xca, 0x2f, 0x2d, 0xb2, 0xd1, 0x87,
    0x70, 0x6d, 0xf4, 0x21, 0x92, 0x49, 0xf9, 0x29, 0x95, 0x40, 0x85, 0x86, 0x0a, 0x99, 0x29, 0xb6,
    0x4a, 0xf9, 0x79, 0xa9, 0x4a, 0x76, 0x21, 0x19, 0xa9, 0x0a, 0x19, 0x10, 0xc5, 0x0a, 0x89, 0x25,
    0x0a, 0x79, 0x99, 0xe9, 0x19, 0x25, 0x40, 0xd5, 0x86, 0x76, 0x36, 0x05, 0x76, 0x3e, 0x89, 0x79,
    0x25, 0xa9, 0x45, 0x79, 0xc5, 0x0a, 0xc5, 0xe5, 0xa5, 0x79, 0xe9, 0x0a, 0xf9, 0x65, 0xa9, 0x45,
    0x0a, 0x25, 0x40, 0xf5, 0xe5, 0x89, 0x40, 0x61, 0x1d, 0x85, 0xc4, 0xbc, 0x14, 0x30, 0x37, 0x29,
    0x3f, 0xb1, 0xa4, 0x58, 0x21, 0x3b, 0x2f, 0x3f, 0x39, 0x3b, 0x35, 0x45, 0xa1, 0x38, 0x3f, 0xad,
    0x24, 0xa7, 0x52, 0x21, 0x31, 0x3d, 0x31, 0x33, 0xaf, 0xb8, 0x04, 0xac, 0xa0, 0x20, 0x33, 0xb5,
    0x48, 0xcf, 0x46, 0xbf, 0x00, 0x64, 0xa6, 0x5f, 0x7e, 0x51, 0xa2, 0x42, 0x72, 0x7e, 0x29, 0xd0,
    0x64, 0xb0, 0xee, 0x5c, 0x85, 0x92, 0xf2, 0xcc, 0xe4, 0x54, 0x05, 0xb5, 0xc4, 0xdc, 0x02, 0x6b,
    0x90, 0x40, 0x9e, 0x42, 0x22, 0x90, 0xca, 0x2c, 0x02, 0xca, 0x66, 0xe6, 0xa6, 0xea, 0x28, 0x24,
    0xa5, 0x26, 0x27, 0x96, 0x16, 0xa7, 0x82, 0x0d, 0xca, 0x2b, 0xcd, 0x4d, 0x4a, 0x2d, 0x02, 0xda,
    0x95, 0x5a, 0x50, 0xa2, 0x90, 0x9c, 0x91, 0x98, 0x97, 0x9e, 0x99, 0x97, 0xae, 0xa6, 0x6c, 0x61,
    0x64, 0x6c, 0x60, 0x0d, 0x36, 0x5f, 0x1f, 0xe2, 0x41, 0x7d, 0x50, 0x88, 0xd8, 0x01, 0x00,
};
static const char harbour_two[] =
    "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><h1 id=\"two\">Morning boats</h1>\n"
    "<p>The tide came in slowly that evening. Old Peter mended a net by the door of the s"
    "hed, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that morning. Old Peter mended a net by the door of the s"
    "hed, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that night. Old Peter mended a net by the door of the she"
    "d, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that noon. Old Peter mended a net by the door of the shed"
    ", and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that day. Old Peter mended a net by the door of the shed,"
    " and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that week. Old Peter mended a net by the door of the shed"
    ", and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that evening. Old Peter mended a net by the door of the s"
    "hed, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that morning. Old Peter mended a net by the door of the s"
    "hed, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that night. Old Peter mended a net by the door of the she"
    "d, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that noon. Old Peter mended a net by the door of the shed"
    ", and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that day. Old Peter mended a net by the door of the shed,"
    " and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that week. Old Peter mended a net by the door of the shed"
    ", and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that evening. Old Peter mended a net by the door of the s"
    "hed, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that morning. Old Peter mended a net by the door of the s"
    "hed, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that night. Old Peter mended a net by the door of the she"
    "d, and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that noon. Old Peter mended a net by the door of the shed"
    ", and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that day. Old Peter mended a net by the door of the shed,"
    " and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>The tide came in slowly that week. Old Peter mended a net by the door of the shed"
    ", and the gulls argued about a fish head on the slipway.</p>\n"
    "<p>By six the first boat was out<br/>and the second was not far behind.</p></body></"
    "html>";
static const uint8_t harbour_two_packed[271] = {
    0xed, 0x96, 0xb1, 0x4e, 0xc4, 0x30, 0x10, 0x44, 0x7b, 0xbe, 0x62, 0x94, 0x1a, 0xc5, 0x3a, 0x51,
    0x1d, 0x32, 0x2e, 0xe8, 0x11, 0x14, 0xfc, 0x80, 0x73, 0xde, 0xc4, 0x16, 0x8e, 0x37, 0xb2, 0xf7,
    0xf0, 0xe5, 0xef, 0x49, 0x72, 0xa2, 0xa6, 0x0d, 0x52, 0xba, 0xb5, 0x76, 0x66, 0x35, 0x2e, 0x9e,
    0x34, 0xda, 0xcb, 0x18, 0x71, 0x1b, 0x63, 0x2a, 0x2f, 0x8d, 0x17, 0x99, 0x9e, 0x95, 0xaa, 0xb5,
    0xb6, 0xf5, 0xa9, 0xe5, 0x3c, 0xa8, 0xd3, 0xf9, 0x7c, 0x56, 0xb7, 0x55, 0xd3, 0x18, 0xdd, 0xb1,
    0x9b, 0x8d, 0xf6, 0x27, 0x04, 0xf7, 0xd2, 0x48, 0xe5, 0xc6, 0xbc, 0x71, 0x4e, 0x21, 0x0d, 0xe8,
    0xd8, 0x4a, 0xd1, 0xca, 0x9f, 0xcc, 0x83, 0x9e, 0xcc, 0xa7, 0x27, 0x48, 0x70, 0x84, 0x8b, 0x1d,
    0x09, 0x21, 0xa1, 0x44, 0xae, 0x71, 0x86, 0x78, 0x2b, 0xa0, 0x6f, 0x5a, 0x2d, 0x2d, 0xde, 0xa3,
    0xc3, 0x07, 0x09, 0x65, 0x8c, 0x94, 0x1c, 0x39, 0x58, 0x24, 0x12, 0x74, 0xab, 0x8e, 0xe0, 0x98,
    0x33, 0xb8, 0xdf, 0xe6, 0xe2, 0xc9, 0x3d, 0xc2, 0x26, 0xb7, 0xbd, 0x86, 0x6b, 0x8c, 0x05, 0x36,
    0x0f, 0xd7, 0xd5, 0xd3, 0xf1, 0x55, 0x16, 0x67, 0x1f, 0x8a, 0x87, 0x27, 0xeb, 0xc0, 0xe9, 0xee,
    0x89, 0x61, 0xaa, 0x76, 0x6e, 0xb5, 0x9a, 0xfe, 0xce, 0x34, 0xde, 0xbf, 0xb1, 0xab, 0x4c, 0x29,
    0x0c, 0x5e, 0xf6, 0x95, 0x88, 0x39, 0xed, 0x2a, 0x90, 0x5b, 0x84, 0x7b, 0xca, 0x53, 0x89, 0xbe,
    0x76, 0x15, 0xe8, 0x60, 0xed, 0x60, 0xed, 0x60, 0xed, 0x60, 0xed, 0x60, 0xed, 0x60, 0xed, 0x9f,
    0xb1, 0xf6, 0x3a, 0xa3, 0x84, 0xdb, 0xb6, 0xea, 0x43, 0x2e, 0xb2, 0x55, 0x4c, 0x54, 0x5b, 0xb0,
    0x1c, 0xd0, 0x5d, 0x56, 0xe6, 0xf7, 0x7e, 0xa1, 0x0b, 0x2f, 0xe3, 0xba, 0x4a, 0x2c, 0xe8, 0x6d,
    0x46, 0x47, 0x3e, 0x24, 0xb7, 0xdd, 0xd2, 0xea, 0xde, 0x5a, 0xd5, 0xda, 0x61, 0xcd, 0x0f,
};

static const char container[] =
    "<?xml version=\"1.0\"?><container version=\"1.0\" "
    "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile "
    "full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/>"
    "</rootfiles></container>";

static const char *const paragraphs[] = {
    "Rano nad jeziorem wisiała mgła tak gęsta, że łódki przy pomoście wyglądały jak "
    "narysowane ołówkiem na mokrym papierze.",
    "Marta zeszła do wody pierwsza. Wzięła ze sobą termos z herbatą, stary sweter po dziadku i "
    "notes, w którym od trzech lat zapisywała, jakie ptaki słyszy o świcie.",
    "— Znowu nie śpisz — powiedział Julek, kiedy usiadł obok niej na deskach.",
    "— Ktoś musi pilnować, żeby słońce wstało o czasie — odpowiedziała i podała mu kubek.",
    "Przez chwilę milczeli. Po drugiej stronie jeziora zaszczekał pies, a potem odezwała się "
    "czapla, zła na wszystkich, którzy ośmielili się wstać przed nią.",
};

static const char *const english_paragraphs[] = {
    "The harbour was quiet in the early hours, and the only sound was the slap of water against "
    "the stones.",
    "Nora walked along the wall with her hands in her pockets, counting the boats the way her "
    "father had taught her, from the red one to the one with no name.",
    "\u201cYou are up early,\u201d said the harbour master, leaning out of his little window.",
    "\u201cSomebody has to watch the tide,\u201d she said, and he laughed and handed her a cup of "
    "tea.",
    "For a while neither of them spoke. A gull landed on the rail, looked at them both and "
    "decided that they had nothing worth stealing.",
};

/* A chapter of the book, in XHTML. */
static void chapter(char *out, size_t size, const char *heading, int paragraphs_count, int seed,
                    bool english)
{
    size_t n = (size_t)snprintf(out, size,
                                "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE html>\n"
                                "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>"
                                "%s</title><style>p { margin: 0 }</style></head>\n<body>"
                                "<h2 id=\"start\">%s</h2>\n",
                                heading, heading);
    for (int i = 0; i < paragraphs_count; i++)
        n += (size_t)snprintf(out + n, size - n, "<p class=\"text\">%s</p>\n",
                              (english ? english_paragraphs : paragraphs)[(i + seed) % 5]);
    snprintf(out + n, size - n, "</body></html>");
}

typedef struct {
    const char *title, *author;
    int chapters, length;
    bool nav, ncx;
    const char *encryption;
    bool packed; /* English, and two more chapters, deflated. */
    const uint8_t *cover;
    size_t cover_size;
    bool cover_png, cover_meta; /* cover_meta: named by <meta name="cover">, as EPUB 2 does. */
} book_spec_t;

static const char *const chapter_names[] = {
    "Mgła nad jeziorem", "Stary pomost", "Ptaki o świcie", "Powrót",
    "Listy z miasta",    "Burza",        "Zimowy targ",    "Ostatnia łódka",
};
static const char *const english_names[] = {
    "The harbour wall",     "Nets and ropes", "A letter from the city",
    "The harbour at night", "Morning boats",
};

static const char *chapter_name(const book_spec_t *b, int i)
{
    return b->packed ? english_names[i] : chapter_names[i % 8];
}

static void make_book(const char *path, const book_spec_t *b)
{
    static char opf[65536], nav[65536], ncx[16384], text[65536];
    char name[64];
    zip_begin();
    zip_add("mimetype", "application/epub+zip");
    zip_add("META-INF/container.xml", container);
    if (b->encryption)
        zip_add("META-INF/encryption.xml", b->encryption);
    size_t o =
        (size_t)snprintf(opf, sizeof opf,
                         "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" "
                         "version=\"3.0\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
                         "<dc:title>%s</dc:title><dc:creator>%s</dc:creator></metadata><manifest>",
                         b->title, b->author);
    if (b->cover && b->cover_meta) {
        o -= strlen("</metadata><manifest>");
        o += (size_t)snprintf(opf + o, sizeof opf - o,
                              "<meta name=\"cover\" content=\"pic\"/></metadata><manifest>");
    }
    if (b->cover)
        o += (size_t)snprintf(
            opf + o, sizeof opf - o,
            "<item id=\"pic\" href=\"images/front.%s\" media-type=\"image/%s\"%s/>",
            b->cover_png ? "png" : "jpg", b->cover_png ? "png" : "jpeg",
            b->cover_meta ? "" : " properties=\"cover-image\"");
    if (b->nav)
        o += (size_t)snprintf(opf + o, sizeof opf - o,
                              "<item id=\"nav\" href=\"nav.xhtml\" "
                              "media-type=\"application/xhtml+xml\" properties=\"nav\"/>");
    if (b->ncx)
        o += (size_t)snprintf(opf + o, sizeof opf - o,
                              "<item id=\"ncx\" href=\"toc.ncx\" "
                              "media-type=\"application/x-dtbncx+xml\"/>");
    for (int i = 0; i < b->chapters + 2 * b->packed; i++)
        o += (size_t)snprintf(opf + o, sizeof opf - o,
                              "<item id=\"c%d\" href=\"text/part%d.xhtml\" "
                              "media-type=\"application/xhtml+xml\"/>",
                              i, i);
    o += (size_t)snprintf(opf + o, sizeof opf - o, "</manifest><spine>");
    for (int i = 0; i < b->chapters + 2 * b->packed; i++)
        o += (size_t)snprintf(opf + o, sizeof opf - o, "<itemref idref=\"c%d\"/>", i);
    snprintf(opf + o, sizeof opf - o, "</spine></package>");
    zip_add("OEBPS/content.opf", opf);
    if (b->nav) {
        size_t n = (size_t)snprintf(nav, sizeof nav,
                                    "<html xmlns=\"http://www.w3.org/1999/xhtml\" "
                                    "xmlns:epub=\"http://www.idpf.org/2007/ops\"><body>"
                                    "<nav epub:type=\"toc\"><ol>");
        for (int i = 0; i < b->chapters; i++)
            n += (size_t)snprintf(nav + n, sizeof nav - n,
                                  "<li><a href=\"text/part%d.xhtml#start\">%s</a></li>", i,
                                  chapter_name(b, i));
        snprintf(nav + n, sizeof nav - n, "</ol></nav></body></html>");
        zip_add("OEBPS/nav.xhtml", nav);
    }
    if (b->ncx) {
        size_t n = (size_t)snprintf(ncx, sizeof ncx,
                                    "<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\"><docTitle>"
                                    "<text>%s</text></docTitle><navMap>",
                                    b->title);
        for (int i = 0; i < b->chapters + 2 * b->packed; i++)
            n += (size_t)snprintf(ncx + n, sizeof ncx - n,
                                  "<navPoint id=\"p%d\"><navLabel><text>%s</text></navLabel>"
                                  "<content src=\"text/part%d.xhtml%s\"/></navPoint>",
                                  i, chapter_name(b, i), i,
                                  i < b->chapters    ? ""
                                  : i == b->chapters ? "#one"
                                                     : "#two");
        snprintf(ncx + n, sizeof ncx - n, "</navMap></ncx>");
        zip_add("OEBPS/toc.ncx", ncx);
    }
    if (b->cover)
        zip_add_packed(b->cover_png ? "OEBPS/images/front.png" : "OEBPS/images/front.jpg", b->cover,
                       b->cover_size, NULL, 0);
    for (int i = 0; i < b->chapters; i++) {
        chapter(text, sizeof text, chapter_name(b, i), b->length, i, b->packed);
        snprintf(name, sizeof name, "OEBPS/text/part%d.xhtml", i);
        zip_add(name, text);
    }
    if (b->packed) {
        snprintf(name, sizeof name, "OEBPS/text/part%d.xhtml", b->chapters);
        zip_add_packed(name, harbour_one, strlen(harbour_one), harbour_one_packed,
                       sizeof harbour_one_packed);
        snprintf(name, sizeof name, "OEBPS/text/part%d.xhtml", b->chapters + 1);
        zip_add_packed(name, harbour_two, strlen(harbour_two), harbour_two_packed,
                       sizeof harbour_two_packed);
    }
    zip_end(path);
}

/* --- Pictures --- */

/* The scene of every test picture: two gradients and a soft light, so that the average of any
 * part of it is close to its value in the middle. */
static void scene(double u, double v, int c[3])
{
    double light = exp(-((u - 0.5) * (u - 0.5) + (v - 0.35) * (v - 0.35)) / 0.02);
    c[0] = (int)(40 + 170 * u + 0.5);
    c[1] = (int)(50 + 140 * v + 0.5);
    c[2] = (int)(150 - 90 * u * v + 80 * light + 0.5);
}

enum { PNG_W = 100, PNG_H = 140, PNG_ALPHA = 200 };

/* What a PNG of `colour` type holds at (u, v), and how that looks over the background. */
static int png_pixel(int colour, double u, double v, uint8_t *out, int seen[3])
{
    static const uint8_t back[3] = {0x14, 0x12, 0x10};
    int c[3], bytes = 0;
    scene(u, v, c);
    int grey = (c[0] + c[1] + c[2]) / 3, index = (int)(u * 255);
    int alpha = colour >= 4 ? PNG_ALPHA : 255;
    if (colour == 0 || colour == 4) {
        out[bytes++] = (uint8_t)grey;
        c[0] = c[1] = c[2] = grey;
    } else if (colour == 3) {
        out[bytes++] = (uint8_t)index;
        c[0] = 40 + index * 170 / 255;
        c[1] = 90;
        c[2] = 120;
    } else {
        for (int k = 0; k < 3; k++)
            out[bytes++] = (uint8_t)c[k];
    }
    if (colour >= 4)
        out[bytes++] = (uint8_t)alpha;
    for (int k = 0; k < 3 && seen; k++)
        seen[k] = (c[k] * alpha + back[k] * (255 - alpha) + 127) / 255;
    return bytes;
}

static size_t png_chunk(uint8_t *out, size_t at, const char *type, const uint8_t *data, size_t n)
{
    for (int k = 0; k < 4; k++)
        out[at + (size_t)k] = (uint8_t)(n >> (24 - 8 * k));
    memcpy(out + at + 4, type, 4);
    if (n)
        memcpy(out + at + 8, data, n);
    uint32_t crc = crc32(out + at + 4, n + 4);
    for (int k = 0; k < 4; k++)
        out[at + 8 + n + (size_t)k] = (uint8_t)(crc >> (24 - 8 * k));
    return at + 12 + n;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    for (int k = 0; k < 4; k++)
        p[k] = (uint8_t)(v >> (24 - 8 * k));
}

/* A PNG of the scene. Each row has the next of the five filters, and the zlib stream is made of
 * stored blocks, since the inflate has tests of its own. */
static size_t make_png(uint8_t *out, int colour)
{
    static uint8_t rows[PNG_H * (1 + 4 * PNG_W)], zlib[sizeof rows + 64];
    uint8_t raw[4 * PNG_W], prev[4 * PNG_W] = {0};
    size_t n = 0;
    int bpp = 1;
    for (int y = 0; y < PNG_H; y++) {
        int filter = y % 5, w = 0;
        for (int x = 0; x < PNG_W; x++)
            w += bpp = png_pixel(colour, (x + 0.5) / PNG_W, (y + 0.5) / PNG_H, raw + w, NULL);
        rows[n++] = (uint8_t)filter;
        for (int i = 0; i < w; i++) {
            int a = i >= bpp ? raw[i - bpp] : 0, b = prev[i], c = i >= bpp ? prev[i - bpp] : 0;
            int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
            int paeth = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            int predict = filter == 1   ? a
                          : filter == 2 ? b
                          : filter == 3 ? (a + b) / 2
                          : filter == 4 ? paeth
                                        : 0;
            rows[n++] = (uint8_t)(raw[i] - predict);
        }
        memcpy(prev, raw, (size_t)w);
    }
    size_t z = 0;
    zlib[z++] = 0x78;
    zlib[z++] = 0x01;
    for (size_t at = 0; at < n;) {
        size_t piece = n - at < 30000 ? n - at : 30000;
        zlib[z++] = at + piece == n;
        put16(zlib + z, (unsigned)piece);
        put16(zlib + z + 2, (unsigned)~piece & 0xFFFF);
        memcpy(zlib + z + 4, rows + at, piece);
        z += 4 + piece;
        at += piece;
    }
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + rows[i]) % 65521;
        b = (b + a) % 65521;
    }
    put_be32(zlib + z, b << 16 | a);
    z += 4;
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    uint8_t ihdr[13] = {0, 0, 0, PNG_W, 0, 0, 0, PNG_H, 8, (uint8_t)colour, 0, 0, 0};
    memcpy(out, signature, 8);
    size_t at = png_chunk(out, 8, "IHDR", ihdr, sizeof ihdr);
    if (colour == 3) {
        uint8_t palette[768];
        for (int i = 0; i < 256; i++) {
            palette[3 * i] = (uint8_t)(40 + i * 170 / 255);
            palette[3 * i + 1] = 90;
            palette[3 * i + 2] = 120;
        }
        at = png_chunk(out, at, "PLTE", palette, sizeof palette);
    }
    at = png_chunk(out, at, "tEXt", (const uint8_t *)"Comment\0none", 12);
    at = png_chunk(out, at, "IDAT", zlib, z / 2);
    at = png_chunk(out, at, "IDAT", zlib + z / 2, z - z / 2);
    return png_chunk(out, at, "IEND", NULL, 0);
}

static uint8_t lake_png[64000];

static const book_spec_t lake = {"Jezioro o świcie, część pierwsza",
                                 "Ewa Malinowska",
                                 8,
                                 12,
                                 true,
                                 false,
                                 NULL,
                                 false,
                                 lake_png,
                                 sizeof lake_png,
                                 true,
                                 false};
static const book_spec_t harbour = {
    "The Quiet Harbour", "Daniel Moss",      3,     6,   false, true, NULL, true,
    jpeg_rgb422,         sizeof jpeg_rgb422, false, true};

/* --- Driving the app --- */

static void press(unsigned code, int times)
{
    for (int i = 0; i < times; i++)
        stage_press(code, 0);
}

/* Lets a conversion or a scan finish. */
static void settle(void)
{
    stage_wait(4000);
}

static uint32_t screen_hash(void)
{
    return hash(stage_pixels(), GFX_W * GFX_H * 2, HASH_START);
}

/* The lines of a page, without the line that shows how far it is. */
static uint32_t text_hash(void)
{
    return hash(stage_pixels(), GFX_W * 120 * 2, HASH_START);
}

static uint32_t book_of(const char *name)
{
    return hash(name, strlen(name), HASH_START);
}

static const char *cache_text(const char *name, const char *file)
{
    char path[PATH_MAX_];
    cache_path(path, book_of(name), file);
    return stage_file_text(path);
}

/* Removes every file and folder on the card. */
static void wipe(void)
{
    char paths[64][OS_PATH_MAX + 1];
    for (;;) {
        int at = 0, n = 0;
        bool folder;
        const void *data;
        size_t size;
        const char *path;
        while (n < 64 && (path = stage_card_next(&at, &folder, &data, &size)))
            strcpy(paths[n++], path);
        if (!n)
            return;
        /* Deepest first, so that folders are empty when they go. */
        for (int pass = 0; pass < 8; pass++)
            for (int i = 0; i < n; i++)
                os_remove(paths[i]);
    }
}

static void fresh(const char *language)
{
    stage_close();
    stage_card_in(true);
    stage_card_space(1u << 20);
    wipe();
    stage_forget();
    stage_language(language);
}

/* --- Screens people use every day --- */

static void everyday(void)
{
    fresh("pl");
    make_book("/books/jezioro.epub", &lake);
    stage_file("/books/Notatki z podróży.txt", "Pierwszy dzień.\n\nDrugi dzień.\n");
    stage_open(&app_reader);
    settle();
    uint32_t shelf = screen_hash();

    /* The first time, the book is converted with a line that shows how far it got. */
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(40);
    CHECK(stage_picture("pl-preparing"));
    settle();
    CHECK(stage_picture("pl-book"));
    CHECK(cache_text("jezioro.epub", "info"));

    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-page"));

    /* Back shows exactly the pages that came before, at any distance. */
    uint32_t seen[40];
    for (int i = 0; i < 40; i++) {
        seen[i] = screen_hash();
        stage_press(i % 3 ? OS_KEY_RIGHT : ' ', 0);
    }
    for (int i = 39; i >= 0; i--) {
        stage_press(i % 2 ? OS_KEY_LEFT : OS_KEY_UP, 0);
        CHECK_EQ(screen_hash(), seen[i]);
    }
    stage_press(OS_KEY_LEFT, 0);
    CHECK_EQ(screen_hash(), seen[0]);
    press(OS_KEY_DOWN, 25);

    /* The contents, with the chapter of the page chosen. Enter goes there. */
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("pl-contents"));
    press(OS_KEY_DOWN, 3);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-chapter"));
    stage_press(OS_KEY_RIGHT, 0);

    /* The place is kept, and the app opens on the same page. */
    uint32_t here = screen_hash();
    stage_close();
    stage_open(&app_reader);
    CHECK_EQ(screen_hash(), here);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK_EQ(screen_hash(), here);

    /* Saved a moment after the last turn, not with every page. */
    unsigned changes = stage_changes();
    press(OS_KEY_RIGHT, 3);
    CHECK_EQ(stage_changes(), changes);
    stage_wait(2100);
    CHECK(stage_changes() > changes);

    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("pl-book-started"));
    stage_press(OS_KEY_ESC, 0);
    settle();
    CHECK(stage_picture("pl-shelf-read"));
    CHECK(screen_hash() != shelf); /* It shows how far the book is read. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

/* An English book with deflated chapters and an NCX, and the longest English texts. */
static void english(void)
{
    fresh("en");
    make_book("/books/harbour.epub", &harbour);
    make_book("/books/jezioro.epub", &lake);
    stage_open(&app_reader);
    settle();
    CHECK(stage_picture("en-shelf"));
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(stage_picture("en-book"));
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("en-contents"));
    press(OS_KEY_DOWN, 4);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("en-page"));
    const char *text = cache_text("harbour.epub", "text");
    CHECK(text && strstr(text, "\001The harbour at night\n\002Lanterns swung over the water"));
    CHECK(text && strstr(text, "twice & then a third time, because the numbers kept changing…"));
    CHECK(text && strstr(text, "the first boat was out\013and the second"));
    CHECK(text && !strstr(text, "Harbour</title"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    settle();
    uint32_t read = screen_hash();
    /* The book read last comes first, also after the app opens again. */
    stage_close();
    stage_open(&app_reader);
    settle();
    CHECK_EQ(screen_hash(), read);
}

/* --- Plain text --- */

static void text_files(void)
{
    fresh("en");
    /* Broken at a fixed width, with a mark at the start, in UTF-8. */
    stage_file("/books/Długi spacer.txt", "\xEF\xBB\xBF"
                                          "Chapter one\n\n"
                                          "The path went up through the beech wood and then along\n"
                                          "the ridge, where the wind had flattened the grass into\n"
                                          "long silver stripes.\n"
                                          "  A new paragraph starts with spaces, even\n"
                                          "when the line before it was long enough to go on.\n\n\n"
                                          "Zażółć gęślą jaźń.\n");
    /* Windows-1250: "Łódź, środa" and a dash. */
    stage_bytes("/books/stary.txt", "\xA3\xF3\x64\x9F, \x9C\x72oda \x96 deszcz.\r\n", 23);
    stage_bytes("/books/pusty.txt", "", 0);
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(!strcmp(cache_text("Długi spacer.txt", "text"),
                  "\002Chapter one\nThe path went up through the beech wood and then along the "
                  "ridge, where the wind had flattened the grass into long silver stripes.\n"
                  "A new paragraph starts with spaces, even when the line before it was long "
                  "enough to go on.\nZażółć gęślą jaźń.\n"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("en-text-page"));
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("en-no-contents"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    settle();
    /* Sorted: the one just read, then by title. */
    stage_press(OS_KEY_RIGHT, 0);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text("pusty.txt", "info")); /* Remembered as unreadable. */
    CHECK(!cache_text("pusty.txt", "pages"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(!strcmp(cache_text("stary.txt", "text"), "\002Łódź, środa – deszcz.\n"));
}

static void legacy_text(void)
{
    static const char russian[] = "\xA8\xE6\xE8\xEA \x97 \xB9" "7, \xB8\xEB\xEA\xE0.";
    static const char polish[] = "Za\xBF\xF3\xB3\xE6 g\xEA\x9Cl\xB9 ja\x9F\xF1.";
    static const struct {
        const char *language, *bytes, *want;
    } files[] = {
        {"en", russian, "Ёжик — №7, ёлка."},
        {"ru", polish, "Zażółć gęślą jaźń."},
        {"pl", "Привет, Łódź!", "Привет, Łódź!"},
        {"ru", "\xCC\xEE\xF0\xE5", "Море"}, /* Last byte looks like a UTF-8 lead. */
    };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        fresh(files[i].language);
        stage_file("/books/book.txt", files[i].bytes);
        stage_open(&app_reader);
        settle();
        stage_press(OS_KEY_ENTER, 0);
        settle();
        char expected[128];
        snprintf(expected, sizeof expected, "\002%s\n", files[i].want);
        const char *text = cache_text("book.txt", "text");
        CHECK(text && !strcmp(text, expected));
    }

    /* A book opened before Windows-1251 support has a valid cache with the wrong letters. */
    stage_close();
    uint32_t book = book_of("book.txt");
    info_t info;
    CHECK(info_load(book, &info) && info.version == TXT_VERSION);
    info.version = INFO_VERSION;
    CHECK(info_save(book, &info));
    char path[PATH_MAX_];
    cache_path(path, book, "text");
    stage_file(path, "\002Ěîđĺ\n");
    stage_open(&app_reader);
    settle();
    CHECK(info_load(book, &info) && info.version == TXT_VERSION);
    CHECK(!strcmp(cache_text("book.txt", "text"), "\002Море\n"));
}

/* --- What can go wrong --- */

static const char fonts_only[] =
    "<encryption xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\" "
    "xmlns:enc=\"http://www.w3.org/2001/04/xmlenc#\"><enc:EncryptedData><enc:EncryptionMethod "
    "Algorithm=\"http://www.idpf.org/2008/embedding\"/><enc:CipherData><enc:CipherReference "
    "URI=\"OEBPS/fonts/serif.otf\"/></enc:CipherData></enc:EncryptedData></encryption>";
static const char text_locked[] =
    "<encryption xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\" "
    "xmlns:enc=\"http://www.w3.org/2001/04/xmlenc#\"><enc:EncryptedData><enc:CipherData>"
    "<enc:CipherReference URI=\"OEBPS/text/part0.xhtml\"/></enc:CipherData>"
    "</enc:EncryptedData></encryption>";

static void troubles(void)
{
    static const text_place_t places[] = {
        /* What goes wrong is said in one line under the covers. */
        {TEXT_BROKEN, OS_FONT_15_BOLD, 216, 0},
        {TEXT_LOCKED, OS_FONT_15_BOLD, 216, 0},
        {TEXT_NO_CARD, OS_FONT_15_BOLD, 216, 0},
        {TEXT_CARD_FULL, OS_FONT_15_BOLD, 216, 0},
        /* Beside the pictures of an empty shelf and an empty list of chapters. */
        {TEXT_NO_BOOKS, OS_FONT_17_BOLD, 126, 2},
        {TEXT_NO_CARD, OS_FONT_17_BOLD, 126, 2},
        {TEXT_PUT_CARD, OS_FONT_14, 126, 2},
        {TEXT_CARD_FULL, OS_FONT_17_BOLD, 126, 2},
        {TEXT_FREE_SPACE, OS_FONT_14, 126, 2},
        {TEXT_NO_CONTENTS, OS_FONT_17_BOLD, 134, 2},
        {TEXT_CONTENTS_BACK, OS_FONT_14, 134, 2},
        /* Before a book. */
        {TEXT_PREPARING, OS_FONT_12, 126, 0},
        {TEXT_READ, OS_FONT_15_BOLD, 114, 0},
        {TEXT_READ_ON, OS_FONT_15_BOLD, 114, 0},
        {TEXT_PUT_BOOKS, OS_FONT_14, 126, 2},
    };
    WORDS_FIT(places);
    fresh("en");
    stage_card_in(false);
    stage_open(&app_reader);
    settle();
    CHECK(stage_picture("en-no-card"));
    /* The card comes back: the shelf looks again by itself. */
    stage_card_in(true);
    settle();
    CHECK(stage_picture("en-no-books"));
    stage_close();
    for (int i = 0; i < LANGUAGES; i++) {
        char name[16];
        snprintf(name, sizeof name, "%s-no-books", languages[i]);
        fresh(languages[i]);
        stage_open(&app_reader);
        settle();
        CHECK(stage_picture(name));
        stage_close();
    }
    fresh("pl");
    stage_card_in(false);
    stage_open(&app_reader);
    settle();
    CHECK(stage_picture("pl-no-card"));
    stage_close();
    stage_card_in(true);
    fresh("en");

    book_spec_t locked = lake, fonts = lake;
    locked.title = "Zamknięta";
    locked.encryption = text_locked;
    fonts.title = "Czcionki";
    fonts.encryption = fonts_only;
    make_book("/books/a-zamknieta.epub", &locked);
    make_book("/books/b-czcionki.epub", &fonts);
    stage_file("/books/c-zepsuta.epub", "This is not a ZIP file at all, only some text.");
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(stage_picture("en-locked"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text("b-czcionki.epub", "pages")); /* Only its fonts are scrambled. */
    stage_press(OS_KEY_ESC, 0);
    settle();
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(stage_picture("en-broken"));
    stage_close();

    /* Esc while a book is converted: it starts again cleanly next time. */
    fresh("en");
    make_book("/books/jezioro.epub", &lake);
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(30);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!cache_text("jezioro.epub", "pages"));
    stage_press(OS_KEY_ENTER, 0);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    uint32_t first = screen_hash();

    /* The card is pulled while a book is converted, then comes back. */
    fresh("en");
    make_book("/books/jezioro.epub", &lake);
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(40);
    stage_card_in(false);
    settle();
    CHECK(stage_picture("en-no-card"));
    stage_card_in(true);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(screen_hash(), first);
    stage_close();

    /* A full card. */
    fresh("pl");
    make_book("/books/jezioro.epub", &lake);
    stage_open(&app_reader);
    settle();
    stage_card_space(4);
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(stage_picture("pl-card-full"));
    CHECK(!cache_text("jezioro.epub", "text")); /* What was written of it does not stay. */
    stage_close();
}

/* A book replaced by a longer one is converted again, and the place stays. */
static void changed(void)
{
    fresh("en");
    book_spec_t shorter = lake;
    shorter.chapters = 4;
    make_book("/books/jezioro.epub", &shorter);
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    press(OS_KEY_RIGHT, 12);
    uint32_t page = text_hash();
    stage_close();
    stage_wait(2000); /* A newer date. */
    make_book("/books/jezioro.epub", &lake);
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0); /* From the book screen the app reopened on. */
    CHECK_EQ(text_hash(), page);
    stage_press(OS_KEY_ESC, 0);
    os_entry_t toc;
    char path[PATH_MAX_];
    cache_path(path, book_of("jezioro.epub"), "toc");
    CHECK(os_look(path, &toc) && toc.size == 8 * 64);
    stage_close();
}

/* Two hundred books: the shelf is ready in a moment and goes to the end. */
static void many(void)
{
    fresh("en");
    char path[64];
    for (int i = 0; i < 200; i++) {
        snprintf(path, sizeof path, "/books/Volume %03d.txt", 199 - i);
        stage_file(path, "A short book.\n");
    }
    stage_open(&app_reader);
    unsigned drawn = stage_drawn();
    stage_wait(300);
    CHECK(stage_drawn() - drawn <= 18);
    CHECK(stage_picture("en-many"));
    uint32_t screen_of_start = screen_hash();
    for (int i = 0; i < 199; i++)
        stage_press(OS_KEY_RIGHT, 0);
    stage_wait(100);
    uint32_t end = screen_hash();
    CHECK(end != screen_of_start);
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(100);
    CHECK_EQ(screen_hash(), end);

    /* A name of 255 bytes, the most a card allows. */
    char name[300];
    memset(name, 'n', 251);
    strcpy(name + 251, ".txt");
    snprintf(path, sizeof path, "/books/");
    char full[320];
    snprintf(full, sizeof full, "/books/%s", name);
    stage_file(full, "Long name.\n");
    stage_close();
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text(name, "text") && !strcmp(cache_text(name, "text"), "\002Long name.\n"));
    /* Hundreds of chapters. */
    book_spec_t long_book = lake;
    long_book.chapters = 300;
    long_book.length = 1;
    make_book("/books/Aaa.epub", &long_book);
    stage_close();
    stage_open(&app_reader);
    settle();
    /* The app comes back to the long name, and the shelf stands on it. The new book is first, by
     * its title. */
    stage_press(OS_KEY_ESC, 0);
    settle();
    press(OS_KEY_LEFT, 210);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    stage_press(OS_KEY_TAB, 0);
    press(OS_KEY_DOWN, 299);
    CHECK(stage_picture("en-contents-end"));
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_RIGHT, 0);
    uint32_t last = screen_hash();
    stage_press(OS_KEY_RIGHT, 0);
    CHECK_EQ(screen_hash(), last);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);

    stage_close();
}

/* Saved values from an older or broken version are not trusted. */
static void saved(void)
{
    fresh("en");
    make_book("/books/jezioro.epub", &lake);
    uint8_t junk[300];
    memset(junk, 0xFF, sizeof junk);
    os_save("state", junk, sizeof junk);
    stage_open(&app_reader);
    settle();
    uint32_t shelf = screen_hash();
    stage_close();
    stage_forget();
    stage_open(&app_reader);
    settle();
    CHECK_EQ(screen_hash(), shelf);
    stage_close();
    junk[0] = 1;
    junk[1] = 2;
    strcpy((char *)junk + 2, "../../etc.epub");
    os_save("state", junk, 2 + OS_NAME_MAX + 1);
    stage_open(&app_reader);
    settle();
    CHECK_EQ(screen_hash(), shelf);
    stage_close();
    /* A place whose swap was cut short: the new file is whole, the old one is gone. */
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    uint32_t first = text_hash();
    press(OS_KEY_RIGHT, 5);
    uint32_t sixth = screen_hash();
    stage_close();
    char place[PATH_MAX_], place_new[PATH_MAX_ + 4];
    cache_path(place, book_of("jezioro.epub"), "place");
    snprintf(place_new, sizeof place_new, "%s.new", place);
    CHECK(os_rename(place, place_new));
    stage_open(&app_reader);
    CHECK_EQ(screen_hash(), sixth);
    CHECK(stage_file_text(place) && !stage_file_text(place_new));
    stage_close();

    /* A place that is broken starts at the beginning. */
    char path[PATH_MAX_];
    cache_path(path, book_of("jezioro.epub"), "place");
    stage_bytes(path, junk, 12);
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(text_hash(), first);
    stage_close();
}

/* --- Parsers, with pieces cut off and bytes changed --- */

static job_t job;

static void run_job(const char *name, int mode)
{
    job_start(&job, name, book_of(name), mode);
    int steps = 0;
    while (job_run(&job) == GOES_ON && steps < 20000)
        steps++;
    CHECK(steps < 20000);
}

static void inflate_check(const void *packed, size_t size, const char *want)
{
    stage_bytes("/p", packed, size);
    os_file_t *f = os_open("/p", OS_READ);
    inflate_start(&job.z, f, 0, (uint32_t)size, 8);
    flow_t r;
    while ((r = inflate_run(&job.z, 100)) == GOES_ON)
        ;
    CHECK(r == ENDED);
    CHECK_EQ(job.z.made, strlen(want));
    CHECK(!memcmp(job.z.window, want, strlen(want)));
    os_close(f);
}

static void inflate_junk(const uint8_t *data, size_t size)
{
    stage_bytes("/p", data, size);
    os_file_t *f = os_open("/p", OS_READ);
    inflate_start(&job.z, f, 0, (uint32_t)size, 8);
    for (int i = 0; i < 100 && inflate_run(&job.z, 4096) == GOES_ON; i++)
        ;
    os_close(f);
}

typedef struct {
    char text[4096];
    size_t n;
} collected_t;

static void collect_open(void *c, const char *tag, const xml_t *x, bool empty)
{
    collected_t *t = c;
    const char *id = xml_attr(x, "id");
    t->n += (size_t)snprintf(t->text + t->n, sizeof t->text - t->n, "<%s%s%s%s>", tag,
                             id ? " " : "", id ? id : "", empty ? "/" : "");
}

static void collect_close(void *c, const char *tag)
{
    collected_t *t = c;
    t->n += (size_t)snprintf(t->text + t->n, sizeof t->text - t->n, "</%s>", tag);
}

static void collect_text(void *c, uint8_t b)
{
    collected_t *t = c;
    if (t->n < sizeof t->text - 1)
        t->text[t->n++] = (char)b;
    t->text[t->n] = 0;
}

static void parsers(void)
{
    fresh("en");
    inflate_check(harbour_one_packed, sizeof harbour_one_packed, harbour_one);
    inflate_check(harbour_two_packed, sizeof harbour_two_packed, harbour_two);

    /* Deflate data from nowhere, and with bytes changed or cut off. */
    uint8_t junk[400];
    stage_random(7);
    for (int round = 0; round < 300; round++) {
        size_t n = 1 + os_random() % sizeof junk;
        if (round % 3 == 0) {
            for (size_t i = 0; i < n; i++)
                junk[i] = (uint8_t)os_random();
        } else {
            const uint8_t *from = round % 3 == 1 ? harbour_one_packed : harbour_two_packed;
            n = os_random() % 271 + 1;
            memcpy(junk, from, n);
            junk[os_random() % n] ^= (uint8_t)(1 << os_random() % 8);
        }
        inflate_junk(junk, n);
    }

    /* XML in pieces of one byte gives what it gives whole. */
    static const char doc[] =
        "<?xml version=\"1.0\"?><!DOCTYPE html [<!ENTITY x \"y\">]><!-- a > b --><html><body "
        "id=b class='c'><p id=\"one\">A&amp;B &#x17C;&#378; &nbsp;&unknown; &#99999999;</p>"
        "<br/><![CDATA[<raw> ]] text]]><dc:title>T</dc:title><img src=x alt='>'/></body>";
    static const xml_calls_t calls = {collect_open, collect_close, collect_text};
    static collected_t whole, bytes;
    xml_t x;
    xml_start(&x, &calls, &whole, " id ");
    xml_feed(&x, (const uint8_t *)doc, strlen(doc));
    xml_start(&x, &calls, &bytes, " id ");
    for (size_t i = 0; doc[i]; i++)
        xml_feed(&x, (const uint8_t *)doc + i, 1);
    CHECK(!strcmp(whole.text, bytes.text));
    CHECK(!strcmp(whole.text, "<html><body b><p one>A&B żź \xC2\xA0&unknown; &#99999999;</p><br/>"
                              "</br><raw> ]] text<title>T</title><img/></img></body>"));

    /* Books cut off and with bytes changed. A stored and a deflated one. */
    for (int round = 0; round < 160; round++) {
        make_book("/books/f.epub", round % 2 ? &lake : &harbour);
        size_t n = zm.size;
        if (round % 4 < 2)
            n = os_random() % n;
        else
            for (int k = 0; k < 4; k++)
                zm.data[os_random() % n] ^= (uint8_t)(1 << os_random() % 8);
        stage_bytes("/books/f.epub", zm.data, n);
        run_job("f.epub", round % 8 == 7 ? JOB_ABOUT : JOB_FULL);
    }
    /* Text files of random bytes. */
    for (int round = 0; round < 40; round++) {
        size_t n = os_random() % sizeof junk;
        for (size_t i = 0; i < n; i++)
            junk[i] = (uint8_t)(os_random() % 4 ? 32 + os_random() % 96 : os_random());
        stage_bytes("/books/f.txt", junk, n);
        run_job("f.txt", JOB_FULL);
    }
}

/* --- Covers --- */

static const uint8_t *cover_file(const char *book, const char *name, size_t size)
{
    static uint8_t data[COVER_W * COVER_H * 2];
    char path[PATH_MAX_];
    cache_path(path, book_of(book), name);
    os_file_t *f = os_open(path, OS_READ);
    size_t got = f ? os_read(f, data, sizeof data) : 0;
    if (f)
        os_close(f);
    return got == size ? data : NULL;
}

/* The mean difference of a channel between a cover and the scene it was made from. `kind` is
 * the PNG colour type, or -1 for a JPEG in colour and -2 for a grey one. Bars beside a picture
 * that was fitted must have the colour of the background. */
static double cover_error(const char *book, int kind, int w, int h)
{
    const uint8_t *data = cover_file(book, "cover", COVER_W * COVER_H * 2);
    CHECK(data);
    if (!data)
        return 255;
    /* Where the picture lies in the cover, as the app works it out. A large JPEG is read at 1/8. */
    static uint32_t sum[COVER_W * 3];
    static uint16_t hits[COVER_W];
    sink_t k;
    int gw = w, gh = h;
    if (kind < 0 && sink_start(&k, sum, hits, 1, (w + 7) / 8, (h + 7) / 8, COVER_W, COVER_H, NULL))
        gw = (w + 7) / 8, gh = (h + 7) / 8;
    CHECK(sink_start(&k, sum, hits, 1, gw, gh, COVER_W, COVER_H, NULL));
    double error = 0;
    int count = 0;
    for (int y = 0; y < COVER_H; y++)
        for (int x = 0; x < COVER_W; x++) {
            unsigned v = data[2 * (y * COVER_W + x)] | data[2 * (y * COVER_W + x) + 1] << 8;
            if (x < k.ox || x >= k.ox + k.fw || y < k.oy || y >= k.oy + k.fh) {
                CHECK_EQ(v, 2u << 11 | 4u << 5 | 2u);
                continue;
            }
            double u = (k.x0 + (x - k.ox + 0.5) * k.cw / k.fw) / gw;
            double t = (k.y0 + (y - k.oy + 0.5) * k.ch / k.fh) / gh;
            int want[3];
            uint8_t bytes[4];
            if (kind >= 0) {
                png_pixel(kind, u, t, bytes, want);
            } else {
                scene(u, t, want);
                if (kind == -2)
                    want[0] = want[1] = want[2] =
                        (want[0] * 299 + want[1] * 587 + want[2] * 114) / 1000;
            }
            unsigned r = v >> 11, g = v >> 5 & 63, b = v & 31;
            int got[3] = {(int)(r << 3 | r >> 2), (int)(g << 2 | g >> 4), (int)(b << 3 | b >> 2)};
            for (int c = 0; c < 3; c++, count++)
                error += abs(got[c] - want[c]);
        }
    return count ? error / count : 255;
}

static int cover_of(const char *book)
{
    info_t info;
    return info_load(book_of(book), &info) ? info.cover : -1;
}

typedef struct {
    const uint8_t *data;
    size_t size;
    int kind, w, h;
} picture_t;

static const picture_t jpegs[] = {
    {jpeg_small420, sizeof jpeg_small420, -1, 160, 224},
    {jpeg_grey422, sizeof jpeg_grey422, -2, 152, 214},
    {jpeg_rgb422, sizeof jpeg_rgb422, -1, 152, 214},
    {jpeg_wide444, sizeof jpeg_wide444, -1, 176, 128},
    {jpeg_prog, sizeof jpeg_prog, -1, 640, 900},
    {jpeg_separate, sizeof jpeg_separate, -1, 640, 900},
};

enum { JPEGS = sizeof jpegs / sizeof *jpegs };

static void cover_book(const uint8_t *data, size_t size, bool png, bool meta)
{
    book_spec_t b = lake;
    b.chapters = 1;
    b.length = 1;
    b.cover = data;
    b.cover_size = size;
    b.cover_png = png;
    b.cover_meta = meta;
    make_book("/books/p.epub", &b);
}

/* Moving along the shelf while the covers are made: each title goes to its own book, so that the
 * next time the shelf is in the order of the titles. */
static void moving(void)
{
    static const char *const files[] = {"a.epub", "b.epub", "c.epub"};
    static const char *const titles[] = {"Gamma", "Beta", "Alfa"};
    fresh("en");
    for (int i = 0; i < 3; i++) {
        char path[32];
        book_spec_t b = lake;
        b.title = titles[i];
        b.chapters = 1;
        snprintf(path, sizeof path, "/books/%s", files[i]);
        make_book(path, &b);
    }
    stage_open(&app_reader);
    stage_wait(30);
    CHECK(!cache_text("a.epub", "info")); /* Still at work on the first book. */
    stage_press(OS_KEY_RIGHT, 0);
    settle();
    stage_press(OS_KEY_LEFT, 0);
    settle();
    stage_close();
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text("c.epub", "text") && !cache_text("a.epub", "text") &&
          !cache_text("b.epub", "text"));
    stage_close();
}

static void covers(void)
{
    static uint8_t png[64000], broken[64000];
    double worst_jpeg = 0, worst_png = 0;
    fresh("en");
    for (size_t i = 0; i < sizeof jpegs / sizeof *jpegs; i++) {
        const picture_t *p = &jpegs[i];
        cover_book(p->data, p->size, false, i % 2);
        run_job("p.epub", JOB_ABOUT);
        CHECK_EQ(cover_of("p.epub"), COVER_MADE);
        double e = cover_error("p.epub", p->kind, p->w, p->h);
        CHECK(e < 4);
        worst_jpeg = e > worst_jpeg ? e : worst_jpeg;
        CHECK(cover_file("p.epub", "cover2", 68 * 96 * 2) &&
              cover_file("p.epub", "cover3", 50 * 71 * 2));
    }
    static const int types[] = {0, 2, 3, 4, 6};
    for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
        size_t n = make_png(png, types[i]);
        cover_book(png, n, true, false);
        run_job("p.epub", JOB_ABOUT);
        CHECK_EQ(cover_of("p.epub"), COVER_MADE);
        double e = cover_error("p.epub", types[i], PNG_W, PNG_H);
        CHECK(e < 3);
        worst_png = e > worst_png ? e : worst_png;
    }
    printf("covers: %.1f of 255 from the scene at worst for JPEG, %.1f for PNG\n", worst_jpeg,
           worst_png);

    /* Kinds that a cover does without: an interlaced PNG, 16 bits, an arithmetic JPEG. The book
     * itself is fine and gets a cover of type. */
    size_t n = make_png(png, 2);
    memcpy(broken, png, n);
    broken[8 + 8 + 12] = 1;
    cover_book(broken, n, true, false);
    run_job("p.epub", JOB_FULL);
    CHECK_EQ(job.trouble, FINE);
    CHECK_EQ(cover_of("p.epub"), COVER_NONE);
    memcpy(broken, png, n);
    broken[8 + 8 + 8] = 16;
    cover_book(broken, n, true, false);
    run_job("p.epub", JOB_ABOUT);
    CHECK_EQ(cover_of("p.epub"), COVER_NONE);
    memcpy(broken, jpeg_small420, sizeof jpeg_small420);
    for (size_t i = 0; i + 1 < sizeof jpeg_small420; i++)
        if (broken[i] == 0xFF && broken[i + 1] == 0xC0)
            broken[i + 1] = 0xC9;
    cover_book(broken, sizeof jpeg_small420, false, false);
    run_job("p.epub", JOB_ABOUT);
    CHECK_EQ(cover_of("p.epub"), COVER_NONE);

    /* Pictures cut off and with bytes changed: a cover or none, and never a broken book. */
    stage_random(11);
    for (int round = 0; round < 280; round++) {
        size_t which = os_random() % (JPEGS + 2);
        const uint8_t *from = png;
        if (which < JPEGS) {
            from = jpegs[which].data;
            n = jpegs[which].size;
        } else {
            n = make_png(png, which == JPEGS ? 3 : 6);
        }
        memcpy(broken, from, n);
        if (round % 3 == 0)
            n = os_random() % n;
        else
            for (int k = 0, flips = 1 + (int)(os_random() % 4); k < flips; k++)
                broken[os_random() % n] ^= (uint8_t)(1 << os_random() % 8);
        cover_book(broken, n, which >= JPEGS, false);
        run_job("p.epub", round % 5 ? JOB_ABOUT : JOB_FULL);
        CHECK_EQ(job.trouble, FINE);
        int c = cover_of("p.epub");
        CHECK(c == COVER_MADE || c == COVER_NONE);
    }
}

/* --- Edge cases: entities, contents, places, card failures --- */

/* An EPUB of its own: a package with `manifest` and `spine`, a contents file and two chapters. */
static void small_book(const char *path, const char *manifest, const char *ncx, bool ncx_broken,
                       const char *head)
{
    static char opf[4096], part[4096];
    zip_begin();
    zip_add("mimetype", "application/epub+zip");
    zip_add("META-INF/container.xml", container);
    snprintf(opf, sizeof opf,
             "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" "
             "version=\"2.0\"><metadata><dc:title>Kr&oacute;l</dc:title></metadata><manifest>"
             "<item id=\"a\" href=\"a.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"b\" href=\"b.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>%s"
             "</manifest><spine toc=\"ncx\"><itemref idref=\"a\"/><itemref idref=\"b\"/>"
             "</spine></package>",
             manifest);
    zip_add("OEBPS/content.opf", opf);
    if (ncx_broken) {
        static const uint8_t junk[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x13};
        zip_add_packed("OEBPS/toc.ncx", ncx, strlen(ncx), junk, sizeof junk);
    } else {
        zip_add("OEBPS/toc.ncx", ncx);
    }
    for (int i = 0; i < 2; i++) {
        snprintf(part, sizeof part,
                 "<html xmlns=\"http://www.w3.org/1999/xhtml\">%s<body><h1>Part %c</h1>"
                 "<p>The text of part %c.</p></body></html>",
                 head, 'A' + i, 'A' + i);
        zip_add(i ? "OEBPS/b.xhtml" : "OEBPS/a.xhtml", part);
    }
    if (strstr(manifest, "front.jpg"))
        zip_add_packed("OEBPS/front.jpg", jpeg_small420, sizeof jpeg_small420, NULL, 0);
    zip_end(path);
}

static const char ncx_two[] =
    "<ncx><navMap><navPoint><navLabel><text>One</text></navLabel><content src=\"a.xhtml\"/>"
    "</navPoint><navPoint><navLabel><text>Two</text></navLabel><content src=\"b.xhtml\"/>"
    "</navPoint></navMap><pageList><pageTarget><navLabel><text>1</text></navLabel>"
    "<content src=\"a.xhtml\"/></pageTarget><pageTarget><navLabel><text>2</text></navLabel>"
    "<content src=\"b.xhtml\"/></pageTarget></pageList><navList><navTarget><navLabel><text>"
    "Map</text></navLabel><content src=\"b.xhtml\"/></navTarget></navList></ncx>";

static info_t info_of(const char *name)
{
    info_t info;
    memset(&info, 0, sizeof info);
    info_load(book_of(name), &info);
    return info;
}

/* The entry of a book in the saved shelf. */
static bool shelf_entry(const char *name, shelf_entry_t *out)
{
    os_file_t *f = os_open("/books/.reader/shelf", OS_READ);
    uint8_t header[8];
    bool found = false;
    if (f && os_read(f, header, 8) == 8)
        while (!found && os_read(f, out, sizeof *out) == sizeof *out)
            found = out->book == book_of(name);
    if (f)
        os_close(f);
    return found;
}

/* The line under the chosen cover. */
static uint32_t shelf_line(void)
{
    const uint16_t *p = stage_pixels();
    return hash(p + 108 * GFX_W, GFX_W * 27 * 2, HASH_START);
}

static void edge_cases(void)
{
    /* Named entities of HTML, beyond the five of XML. */
    static const xml_calls_t calls = {collect_open, collect_close, collect_text};
    static collected_t got;
    xml_t x;
    static const char names[] = "<p>Kr&oacute;l &OElig;&scaron;&Yuml; &dagger;&permil;&lsaquo;"
                                "&minus;&prime;&zwj;&thorn;&euro;&yuml;&notaname;</p>";
    memset(&got, 0, sizeof got);
    xml_start(&x, &calls, &got, " ");
    xml_feed(&x, (const uint8_t *)names, strlen(names));
    CHECK(!strcmp(got.text, "<p>Król ŒšŸ †‰‹−′‍þ€ÿ&notaname;</p>"));

    /* Only the navMap of an NCX names chapters, and a head left open loses no text. The title of
     * the book has an entity too. */
    fresh("en");
    small_book("/books/k.epub", "", ncx_two, false,
               "<head><meta charset=\"utf-8\"><link rel=\"stylesheet\" href=\"s.css\">"
               "<title>Part</title></head>");
    run_job("k.epub", JOB_FULL);
    info_t info = info_of("k.epub");
    CHECK_EQ(info.chapters, 2);
    CHECK(!strcmp(info.title, "Król"));
    CHECK(cache_text("k.epub", "text") &&
          strstr(cache_text("k.epub", "text"), "The text of part B."));

    /* Contents that cannot be unpacked: the headings name the chapters. A cover typed image/jpg. */
    small_book("/books/h.epub",
               "<item id=\"c\" href=\"front.jpg\" media-type=\"image/jpg\" "
               "properties=\"cover-image\"/>",
               ncx_two, true, "");
    run_job("h.epub", JOB_FULL);
    info = info_of("h.epub");
    CHECK_EQ(info.stage, STAGE_READY);
    CHECK_EQ(info.trouble, FINE);
    CHECK_EQ(info.chapters, 2);
    CHECK_EQ(info.cover, COVER_MADE);

    /* A book entered and left while it is prepared keeps no place of the book read before, and
     * the shelf stands on it. So does a locked one. */
    fresh("en");
    book_spec_t locked = lake;
    locked.encryption = text_locked;
    locked.title = "Zamek";
    make_book("/books/a.epub", &lake);
    make_book("/books/b.epub", &harbour);
    make_book("/books/c.epub", &locked);
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0); /* The lake: first by its title. */
    settle();
    stage_press(OS_KEY_ENTER, 0);
    press(OS_KEY_RIGHT, 5);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    settle();
    /* The locked book has no title yet and sorts by its name, before the harbour. */
    press(OS_KEY_RIGHT, 2);
    stage_press(OS_KEY_ENTER, 0); /* The harbour, left while it is prepared. */
    stage_wait(30);
    stage_press(OS_KEY_ESC, 0);
    settle();
    shelf_entry_t e;
    CHECK(shelf_entry("b.epub", &e) && e.recent == 0 && e.progress == UINT16_MAX);
    CHECK(shelf_entry("a.epub", &e) && e.recent && e.progress != UINT16_MAX);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_ENTER, 0); /* Locked. */
    settle();
    CHECK(shelf_entry("c.epub", &e) && e.recent == 0 && e.progress == UINT16_MAX);
    CHECK(info_of("c.epub").trouble == LOCKED); /* The fault of the book is remembered. */
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0); /* The shelf stood on the locked one: this is the harbour. */
    settle();
    CHECK(cache_text("b.epub", "pages"));

    /* A file of a ready book goes: the book is prepared again. */
    char path[PATH_MAX_];
    cache_path(path, book_of("b.epub"), "pages");
    stage_press(OS_KEY_ENTER, 0);
    uint32_t first = text_hash();
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    settle();
    CHECK(os_remove(path));
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text("b.epub", "pages"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(text_hash(), first);
    stage_close();

    /* The names of the files change places: the saved shelf follows them. */
    fresh("en");
    stage_file("/books/a.txt", "First book.\n");
    stage_file("/books/b.txt", "Second book.\n");
    stage_open(&app_reader);
    settle();
    stage_close();
    os_remove("/books/a.txt");
    os_remove("/books/b.txt");
    stage_file("/books/b.txt", "Second book.\n");
    stage_file("/books/a.txt", "First book.\n");
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    stage_press(OS_KEY_ESC, 0);
    settle();
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text("a.txt", "text") && cache_text("b.txt", "text"));
    /* The saved shelf is gone while a book is open: the folder is read again, and a book added
     * meanwhile is found. */
    os_remove("/books/.reader/shelf");
    stage_file("/books/c.txt", "Third book.\n");
    stage_press(OS_KEY_ESC, 0);
    settle();
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text("c.txt", "pages"));
    stage_close();

    /* The card fails while a book is prepared: nothing says the book is broken. */
    fresh("en");
    make_book("/books/a.epub", &lake);
    stage_open(&app_reader);
    settle();
    os_make_folder("/books/.reader");
    char folder[PATH_MAX_];
    cache_path(path, book_of("a.epub"), "pages");
    strcpy(folder, path);
    *strrchr(folder, '/') = 0;
    os_make_folder(folder);
    os_make_folder(path); /* A folder where a file goes fails as a card does. */
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(info_of("a.epub").trouble == FINE);
    os_remove(path);
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(cache_text("a.epub", "pages"));
    stage_close();

    /* The same while the shelf learns the title: it is not tried again and again. */
    fresh("en");
    make_book("/books/a.epub", &lake);
    os_make_folder("/books/.reader");
    os_make_folder(folder);
    cache_path(path, book_of("a.epub"), "info.new");
    os_make_folder(path);
    stage_open(&app_reader);
    settle();
    unsigned before = stage_drawn();
    stage_wait(1000);
    CHECK_EQ(stage_drawn() - before, 0);
    stage_close();

    /* A broken file replaced by a good one is not called broken. */
    fresh("en");
    stage_file("/books/a.epub", "Not a book.");
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    uint32_t broken = shelf_line();
    CHECK(info_of("a.epub").trouble == BROKEN);
    stage_close();
    stage_wait(2000);
    make_book("/books/a.epub", &lake);
    stage_open(&app_reader);
    settle();
    CHECK(shelf_line() != broken);
    stage_close();

    /* A ready book without chapters opens at once: its files are whole. */
    fresh("en");
    stage_file("/books/d.txt", "No headings here.\n");
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    settle();
    CHECK(info_of("d.txt").stage == STAGE_READY && info_of("d.txt").chapters == 0);
    uint32_t ready = screen_hash();
    stage_press(OS_KEY_ESC, 0);
    settle();
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(screen_hash(), ready);
    stage_close();

    /* No room on the card before the shelf is read. Files held open here use up what the card
     * allows, which the app hears as a full card. */
    fresh("pl");
    os_file_t *held[4];
    for (int i = 0; i < 4; i++) {
        char name[16];
        snprintf(name, sizeof name, "/held%d", i);
        stage_file(name, "x");
        held[i] = os_open(name, OS_READ);
    }
    os_make_folder("/books");
    stage_open(&app_reader);
    settle();
    CHECK(stage_picture("pl-no-room"));
    for (int i = 0; i < 4; i++)
        os_close(held[i]);
    stage_close();
}

/* --- Books made to break the reader --- */

/* Text between two places that holds nothing to see. */
static bool only_marks(const char *text, size_t from, size_t to)
{
    for (size_t i = from; i < to; i++)
        if ((uint8_t)text[i] >= 32)
            return false;
    return true;
}

/* Every page, laid out as draw_page lays it out, ends where the next one starts. */
static void pages_agree(const char *name)
{
    info_t info = info_of(name);
    const char *text = cache_text(name, "text");
    char path[PATH_MAX_];
    static uint32_t starts[4096];
    if (info.stage != STAGE_READY || info.pages > 4096 || !text)
        return;
    cache_path(path, book_of(name), "pages");
    os_file_t *f = os_open(path, OS_READ);
    CHECK(f && os_read(f, starts, info.pages * 4u) == info.pages * 4u);
    os_close(f);
    for (uint32_t p = 0; p < info.pages; p++) {
        uint32_t at = starts[p], next = p + 1 < info.pages ? starts[p + 1] : info.text_size;
        size_t skip = at ? 1 : 0, n = info.text_size - at + skip;
        line_t lines[LINES];
        int count;
        if (n > PAGE_AHEAD + 512)
            n = PAGE_AHEAD + 512;
        size_t end =
            at + layout_page(text + at, n - skip, skip ? (uint8_t)text[at - 1] : 0, lines, &count);
        CHECK(count > 0 && at < next);
        CHECK(end <= next ? only_marks(text, end, next) : only_marks(text, next, end));
    }
}

/* Pieces that parsers trip on. */
static const char *const pieces[] = {
    "<",
    ">",
    "/>",
    "</",
    "&",
    "&#x",
    "&#1114112;",
    "&amp",
    "]]>",
    "<![CDATA[",
    "<!--",
    "-->",
    "<?",
    "<!DOCTYPE x [",
    "]>",
    "<head>",
    "<script>",
    "</script>",
    "<h2 id=\"x\">",
    "</h2>",
    "<br/>",
    "<p id='x'>",
    "</p>",
    "\"",
    "=",
    "#",
    "../",
    "%2F",
    "\xFF",
    "\xC3",
    "\x0B",
    "\x0C",
    "<navPoint>",
    "<text>",
    "<content src=\"b.xhtml#x\"/>",
    "<itemref idref=\"a\"/>",
    "<a href=\"#\">",
};

static size_t mutate(char *t, size_t n, size_t size)
{
    size_t at = os_random() % (n + 1);
    uint32_t kind = os_random() % 5;
    if (kind == 0 && n)
        t[os_random() % n] = (char)os_random(); /* Zeros too. */
    else if (kind == 1)
        n = at;
    else if (kind == 2 && n) {
        size_t cut = os_random() % (n - at + 1);
        memmove(t + at, t + at + cut, n - at - cut);
        n -= cut;
    } else {
        const char *p = pieces[os_random() % (sizeof pieces / sizeof *pieces)];
        size_t len = strlen(p);
        for (int times = kind == 4 ? 40 : 1; times-- && n + len <= size;) {
            memmove(t + at + len, t + at, n - at);
            memcpy(t + at, p, len);
            n += len;
        }
    }
    return n;
}

/* A book of five files, stored, with one of them changed `changes` times. Without b.xhtml when
 * `missing`. */
static void broken_book(const char *path, int target, int changes, bool missing)
{
    static char files[5][4096];
    static const char *const names[] = {"META-INF/container.xml", "OEBPS/content.opf",
                                        "OEBPS/toc.ncx", "OEBPS/a.xhtml", "OEBPS/b.xhtml"};
    strcpy(files[0], container);
    strcpy(files[1], "<package version=\"2.0\"><metadata><dc:title>Most</dc:title><dc:creator>Ola "
                     "Kos</dc:creator></metadata><manifest><item id=\"a\" href=\"a.xhtml\" "
                     "media-type=\"application/xhtml+xml\"/><item id=\"b\" href=\"b.xhtml\" "
                     "media-type=\"application/xhtml+xml\"/><item id=\"ncx\" href=\"toc.ncx\" "
                     "media-type=\"application/x-dtbncx+xml\"/></manifest><spine><itemref "
                     "idref=\"a\"/><itemref idref=\"b\"/></spine></package>");
    strcpy(files[2], ncx_two);
    for (int i = 3; i < 5; i++) {
        size_t n = (size_t)snprintf(files[i], sizeof files[i],
                                    "<html><head><style>p{}</style></head><body><h1 id=\"x\">Most "
                                    "%d</h1><p>Pod mostem p&#322;ynie <b>rzeka</b>.<br/>Dalej "
                                    "&amp; dalej.</p>",
                                    i);
        for (int p = 0; p < 6; p++)
            n += (size_t)snprintf(files[i] + n, sizeof files[i] - n,
                                  "<p id=\"p%d\">Woda niesie liście i patyki, a most stoi.</p>", p);
        strcpy(files[i] + n, "</body></html>");
    }
    size_t sizes[5];
    for (int i = 0; i < 5; i++)
        sizes[i] = strlen(files[i]);
    for (int c = 0; c < changes; c++)
        sizes[target] = mutate(files[target], sizes[target], sizeof files[target]);
    zip_begin();
    zip_add("mimetype", "application/epub+zip");
    for (int i = 0; i < 5 - missing; i++)
        zip_add_packed(names[i], files[i], sizes[i], NULL, 0);
    zip_end(path);
}

static void hostile(void)
{
    fresh("en");
    /* Files changed piece by piece, read whole, then every page as it is drawn. */
    stage_random(23);
    for (int round = 0; round < 200; round++) {
        broken_book("/books/m.epub", (int)(os_random() % 5), 1 + (int)(os_random() % 12), false);
        run_job("m.epub", round % 6 ? JOB_FULL : JOB_ABOUT);
        pages_agree("m.epub");
    }

    /* A zero in the name of an element. */
    static const char zeros[] = "<html><body><p>a<\0p>b</\0><x\0 id=\"\0\"/>c</p></body></html>";
    zip_begin();
    zip_add("META-INF/container.xml", container);
    zip_add("OEBPS/content.opf",
            "<package><manifest><item id=\"a\" href=\"a.xhtml\" "
            "media-type=\"application/xhtml+xml\"/></manifest><spine><itemref idref=\"a\"/>"
            "</spine></package>");
    zip_add_packed("OEBPS/a.xhtml", zeros, sizeof zeros - 1, NULL, 0);
    zip_end("/books/z.epub");
    run_job("z.epub", JOB_FULL);
    CHECK(cache_text("z.epub", "text") && strstr(cache_text("z.epub", "text"), "a\nbc\n"));

    /* Line breaks in a row make one, and a chapter that is not there is said at the end. */
    broken_book("/books/n.epub", 0, 0, true);
    run_job("n.epub", JOB_FULL);
    const char *text = cache_text("n.epub", "text");
    CHECK(text && strstr(text, "rzeka.\x0B"
                               "Dalej"));
    CHECK(text && strstr(text, "Some parts of this book could not be read.\n"));
    broken_book("/books/n.epub", 0, 0, false);
    run_job("n.epub", JOB_FULL);
    CHECK(!strstr(cache_text("n.epub", "text"), "Some parts"));

    /* Empty blocks make nothing, yet each costs time: one call reads only some of them. */
    static uint8_t empty[12500];
    for (size_t i = 0; i < 10000; i++) {
        size_t bit = i * 10 + 1; /* Not last, fixed codes, then the end of the block. */
        empty[bit / 8] |= (uint8_t)(1 << bit % 8);
    }
    empty[sizeof empty - 2] = 0x03; /* The last block. */
    stage_bytes("/p", empty, sizeof empty);
    os_file_t *f = os_open("/p", OS_READ);
    inflate_start(&job.z, f, 0, sizeof empty, 8);
    CHECK_EQ(inflate_run(&job.z, STEP), GOES_ON);
    CHECK(job.z.in.left > sizeof empty / 2);
    int calls = 1;
    while (inflate_run(&job.z, STEP) == GOES_ON)
        calls++;
    CHECK(calls > 100);
    os_close(f);

    /* A picture of nothing but tables is read a part per call. */
    static uint8_t tables[3 * 65540];
    size_t n = 0;
    tables[n++] = 0xFF, tables[n++] = 0xD8;
    for (int segment = 0; segment < 3; segment++) {
        tables[n++] = 0xFF, tables[n++] = 0xC4, tables[n++] = 0xFF, tables[n++] = 0xF2;
        for (int t = 0; t < 240; t++, n += 273) {
            memset(tables + n, 0, 273);
            tables[n] = (uint8_t)(t & 1);
            tables[n + 8] = 255; /* 255 codes of 8 bits and one of 16. */
            tables[n + 16] = 1;
            for (int k = 0; k < 256; k++)
                tables[n + 17 + k] = (uint8_t)k;
        }
    }
    stage_bytes("/img", tables, n);
    f = os_open("/img", OS_READ);
    jpeg_start(&job.jpeg, f, (uint32_t)n, NULL);
    CHECK_EQ(jpeg_step(&job.jpeg), GOES_ON);
    CHECK_EQ(jpeg_step(&job.jpeg), GOES_ON);
    os_close(f);

    /* Text past TEXT_MAX ends the book as broken. */
    writer_t w;
    f = os_open("/w", OS_WRITE);
    writer_start(&w, f);
    w.offset = TEXT_MAX - 3;
    writer_char(&w, 'a');
    CHECK(!w.failed);
    writer_char(&w, 0x17C);
    CHECK(w.failed);
    os_close(f);

    /* "]]]>" ends a CDATA section. */
    static const xml_calls_t calls_ = {collect_open, collect_close, collect_text};
    static collected_t got;
    xml_t x;
    static const char cdata[] = "<p><![CDATA[a]]]>b</p>";
    xml_start(&x, &calls_, &got, " ");
    xml_feed(&x, (const uint8_t *)cdata, strlen(cdata));
    CHECK(!strcmp(got.text, "<p>a]b</p>"));
}

/* Books in Russian stand in the order of the alphabet, after those in Latin letters. */
static void russian_order(void)
{
    static const char *const titles[] = {"Zorro", "Анна Каренина", "Ёлка", "Ель зелёная", "Идиот",
                                         "ЯМА"};
    char key[16], last[16] = "";
    for (int i = 0; i < 6; i++) {
        sort_key(key, titles[i]);
        CHECK(memcmp(last, key, sizeof key) < 0);
        memcpy(last, key, sizeof key);
    }
    sort_key(key, "яма");
    CHECK(!memcmp(last, key, sizeof key));

    /* A list saved before Cyrillic had an order gets it when the folder is read. */
    fresh("ru");
    stage_file("/books/Яблоко.txt", "Раз.\n");
    stage_file("/books/Абрикос.txt", "Два.\n");
    stage_open(&app_reader);
    stage_wait(500);
    stage_close();
    size_t size;
    const uint8_t *saved = stage_file_bytes("/books/.reader/shelf", &size);
    uint8_t good[8 + 2 * sizeof(shelf_entry_t)], old[sizeof good];
    CHECK(saved && size == sizeof good);
    if (!saved || size != sizeof good)
        return;
    memcpy(good, saved, sizeof good);
    memcpy(old, good, sizeof old);
    for (int i = 0; i < 2; i++) {
        shelf_entry_t e;
        memcpy(&e, old + 8 + (1 - i) * sizeof e, sizeof e);
        for (int k = 0; k < 16 && e.key[k]; k++)
            e.key[k] = '~';
        memcpy(old + 8 + i * sizeof e, &e, sizeof e);
    }
    uint32_t check = sum(old + 8, sizeof old - 8);
    memcpy(old + 4, &check, 4);
    stage_bytes("/books/.reader/shelf", old, sizeof old);
    stage_open(&app_reader);
    stage_wait(500);
    stage_close();
    saved = stage_file_bytes("/books/.reader/shelf", &size);
    CHECK(saved && size == sizeof good);
    for (int i = 0; saved && i < 2; i++) {
        shelf_entry_t was, is;
        memcpy(&was, good + 8 + i * sizeof was, sizeof was);
        memcpy(&is, saved + 8 + i * sizeof is, sizeof is);
        CHECK(was.book == is.book && !memcmp(was.key, is.key, sizeof is.key));
    }
}

static void from_files(void)
{
    fresh("en");
    info_t info;
    stage_file("/Trips/notes.txt", "Read on the road.");
    stage_opened("/Trips/notes.txt");
    stage_open(&app_reader);
    settle();
    CHECK(info_load(book_of("/Trips/notes.txt"), &info) && info.stage == STAGE_READY);
    CHECK(!strcmp(info.title, "notes"));
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    make_book("/books/lake.epub", &lake);
    stage_opened("/books/lake.epub");
    stage_open(&app_reader);
    settle();
    CHECK(info_load(book_of("lake.epub"), &info) && info.stage == STAGE_READY);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_open(&app_reader);
    settle();
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

int main(void)
{
    make_png(lake_png, 2);
    from_files();
    everyday();
    russian_order();
    english();
    text_files();
    legacy_text();
    troubles();
    changed();
    many();
    saved();
    parsers();
    moving();
    covers();
    edge_cases();
    hostile();
    stage_close();
    TEST_END();
}
