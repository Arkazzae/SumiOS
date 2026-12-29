/* What an app looks like in flash, and where things are while it runs. The system, the packer and
 * the stubs in front of an app share this file. From SumiOS 1.0 on nothing here changes.
 *
 * A package is one file, and exactly that file is in flash: this header, the icon, the constants
 * and the code. It starts at a multiple of OS_APP_PAGE. While the app is open its pages are mapped
 * twice, once for code and once for data. */
#pragma once

#define OS_APP_PAGE 0x10000
#define OS_APP_CODE 0x43000000 /* Where the file starts when code is fetched, */
#define OS_APP_DATA 0x3D000000 /* and when data is read. */

/* One word of RAM that holds the address of the system's table (os_table_t). The 16 bytes from here
 * are never used for anything else. */
#define OS_TABLE_AT 0x3FCE9700

#ifndef __ASSEMBLER__
#include <stddef.h>
#include <stdint.h>

enum { OS_PACKAGE_MAGIC = 0x50504143 /* "CAPP" */, OS_PACKAGE_FORMAT = 1 };

typedef enum { OS_GROUP_NONE, OS_GROUP_GAMES, OS_GROUP_EMULATORS } os_group_t;

typedef struct {
    uint32_t count;            /* Functions that follow. */
    void (*functions[])(void); /* In the order of exports.h. */
} os_table_t;

typedef struct {
    uint32_t magic;
    uint16_t format;
    uint16_t header;         /* Bytes of this structure. It can grow at its end. */
    uint32_t size;           /* Bytes of the whole file. */
    uint32_t crc;            /* CRC-32 of everything after this field. */
    uint16_t api;            /* The app interface it was built for. */
    uint16_t needs;          /* Functions the system's table must have at least. */
    uint32_t app;            /* Address of the os_app_t, in the data window. */
    uint32_t icon;           /* Offset of the icon in the file, 0 if it has none. See gfx/path.h. */
    uint32_t code, code_end; /* Offsets of the code. */
    char id[16];      /* Lower case letters, digits and -. Ends with a zero, like the others. */
    char name[32];    /* UTF-8. */
    char version[16]; /* "1.2.0" */
    /* An older package ends its header here, so these are read through the functions below. */
    uint8_t group; /* os_group_t */
    uint8_t zero[3];
    /* Offset of the names in other languages, 0 for none: pairs of zero-ended strings, a code
     * such as "pl" and the name, ended by an empty one. */
    uint32_t names;
    /* Offset of the cover, 0 for none. A game shows it in the Games screen of the launcher. */
    uint32_t cover;
    /* Offset of the hosts and the account the app declares for os_http, 0 for none. Only a package
     * that has them has this field. tools/apps/network.py makes the section and
     * targets/s3/svc/rules.h describes and reads it. */
    uint32_t network;
    /* Offset of the endings of the files the app opens for other apps, 0 for none: strings such as
     * "epub", each ended by a zero, and an empty one at the end. They lie before the cover. Only a
     * package that has them has this field, and `network` is 0 there when it declares no hosts.
     * catalog_opens in components/system checks and reads the section. */
    uint32_t opens;
} os_package_t;

enum {
    OS_ENDING_MAX = 4, /* Lower case letters and digits of an ending, */
    OS_OPENS_MAX = 8,  /* and how many an app has at most. */
};

/* A cover lies after the names and the icon and before the constants, at a multiple of 4. It is
 * OS_COVER_BYTES:
 *   16 colours, RGB565 in native byte order, the unused ones 0;
 *   the picture, OS_COVER_W x OS_COVER_H pixels from the top left, a row after the other, two
 *   pixels per byte with the even x in the low four bits, each the number of its colour;
 *   the small cover, OS_COVER_SMALL_W x OS_COVER_SMALL_H pixels of RGB565, the average of the
 *   part of the picture each one covers. */
enum {
    OS_COVER_W = 240,
    OS_COVER_H = 135,
    OS_COVER_SMALL_W = 57,
    OS_COVER_SMALL_H = 32,
    OS_COVER_PALETTE = 16 * 2,
    OS_COVER_PICTURE = OS_COVER_W / 2 * OS_COVER_H,
    OS_COVER_SMALL = OS_COVER_PALETTE + OS_COVER_PICTURE, /* Where the small cover starts. */
    OS_COVER_BYTES = OS_COVER_SMALL + OS_COVER_SMALL_W * OS_COVER_SMALL_H * 2,
};

static inline uint8_t os_package_group(const os_package_t *p)
{
    return p->header > offsetof(os_package_t, group) ? p->group : OS_GROUP_NONE;
}

static inline uint32_t os_package_names(const os_package_t *p)
{
    return p->header >= offsetof(os_package_t, names) + 4 ? p->names : 0;
}

static inline uint32_t os_package_cover(const os_package_t *p)
{
    return p->header >= offsetof(os_package_t, cover) + 4 ? p->cover : 0;
}

static inline uint32_t os_package_network(const os_package_t *p)
{
    return p->header >= offsetof(os_package_t, network) + 4 ? p->network : 0;
}

static inline uint32_t os_package_opens(const os_package_t *p)
{
    return p->header >= offsetof(os_package_t, opens) + 4 ? p->opens : 0;
}
#endif
