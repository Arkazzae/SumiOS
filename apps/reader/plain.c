/* Plain text files. UTF-8 when every byte of the file says so, Windows-1250 otherwise. An empty
 * line ends a paragraph. A file whose lines are all short was broken at a fixed width: there a
 * line that reaches near that width goes on in the next one. */
#include <string.h>

#include "reader.h"

enum {
    WRAPPED_MAX = 120, /* Longer lines mean that the file was not broken at a fixed width. */
};

/* Windows-1250 from 0x80 on, as Unicode. 0 where the code page has no character. */
static const uint16_t cp1250[128] = {
    0x20AC, 0,      0x201A, 0,      0x201E, 0x2026, 0x2020, 0x2021, 0,      0x2030, 0x0160, 0x2039,
    0x015A, 0x0164, 0x017D, 0x0179, 0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0,      0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A, 0x00A0, 0x02C7, 0x02D8, 0x0141,
    0x00A4, 0x0104, 0x00A6, 0x00A7, 0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
    0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7, 0x00B8, 0x0105, 0x015F, 0x00BB,
    0x013D, 0x02DD, 0x013E, 0x017C, 0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7,
    0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E, 0x0110, 0x0143, 0x0147, 0x00D3,
    0x00D4, 0x0150, 0x00D6, 0x00D7, 0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
    0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7, 0x010D, 0x00E9, 0x0119, 0x00EB,
    0x011B, 0x00ED, 0x00EE, 0x010F, 0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7,
    0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};

void txt_begin(job_t *j)
{
    j->need = 0;
    j->line = 0;
    j->indent = 0;
}

/* Counts characters per line and checks the UTF-8. */
void txt_sniff(job_t *j, const uint8_t *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uint8_t b = data[i];
        if (j->need) {
            if ((b & 0xC0) != 0x80)
                j->bad = true;
            j->need--;
            continue;
        }
        if (b >= 0x80) {
            j->need = b >= 0xC2 && b < 0xE0   ? 1
                      : b >= 0xE0 && b < 0xF0 ? 2
                      : b >= 0xF0 && b < 0xF5 ? 3
                                              : 0;
            if (!j->need)
                j->bad = true;
        }
        if (b == '\n') {
            if (j->line > j->longest)
                j->longest = j->line;
            j->line = 0;
        } else if (b != '\r' && (b & 0xC0) != 0x80 && j->line < 0xFFFF) {
            j->line++;
        }
    }
}

static void line_end(job_t *j)
{
    writer_t *w = &j->writer;
    bool wrapped = j->longest <= WRAPPED_MAX && j->line * 3 >= j->longest * 2;
    if (!j->line) {
        writer_end_paragraph(w, 0);
    } else if (wrapped) {
        writer_char(w, ' '); /* The paragraph goes on in the next line. */
    } else {
        writer_end_paragraph(w, 0);
    }
    j->line = 0;
    j->indent = 0;
}

static void character(job_t *j, uint32_t c)
{
    writer_t *w = &j->writer;
    if (c == '\r')
        return;
    if (c == '\n') {
        line_end(j);
        return;
    }
    if (c == '\f') {
        writer_end_paragraph(w, 0);
        return;
    }
    if (c == ' ' || c == '\t') {
        if (!j->line) {
            j->indent++;
        } else {
            j->line++;
            writer_char(w, ' ');
        }
        return;
    }
    if (!j->line) {
        /* An indented line starts a paragraph of its own. */
        if (j->indent)
            writer_end_paragraph(w, 0);
        j->line = j->indent;
    }
    j->line++;
    writer_char(w, c);
}

void txt_feed(job_t *j, const uint8_t *data, size_t n)
{
    bool utf8 = !j->bad;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = data[i];
        if (!utf8) {
            uint32_t c = b < 0x80 ? b : cp1250[b - 0x80];
            if (c)
                character(j, c);
            continue;
        }
        if (j->need) {
            j->code = j->code << 6 | (b & 63);
            if (--j->need)
                continue;
            character(j, j->code); /* The writer drops the mark at the start. */
            continue;
        }
        if (b < 0x80) {
            character(j, b);
        } else {
            j->need = b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
            j->code = b & (b < 0xE0 ? 31 : b < 0xF0 ? 15 : 7);
        }
    }
}

void txt_end(job_t *j)
{
    writer_end_paragraph(&j->writer, 0);
}
