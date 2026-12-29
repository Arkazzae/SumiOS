#pragma once
/* An ESP32-S3 application image of ESP-IDF, as its second stage reads it:
 * a header of 24 bytes, up to 16 segments of 8 bytes of address and length
 * and then the data, a checksum that ends a block of 16 bytes, and the
 * SHA-256 of all before it. Every length and address here comes from a file
 * of someone else and is checked before it is used.
 *
 * The same code reads an image from the card and, at each start, the
 * headers in flash. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    GUEST_OK,
    GUEST_NOT_FIRMWARE, /* No image where one must begin. */
    GUEST_OTHER_CHIP,
    GUEST_DAMAGED,      /* Short, or a sum is wrong. */
    GUEST_ENCRYPTED,
    GUEST_UNSUPPORTED,  /* Sound, but laid out in a way that this system cannot start. */
    GUEST_TOO_LARGE,
} guest_error_t;

enum {
    GUEST_SEGMENTS = 16, GUEST_HEAD = 24, GUEST_SEGMENT_HEAD = 8, GUEST_DIGEST = 32,
    GUEST_PAGE = 65536,
    /* Data RAM from here to there belongs to an image, on either bus. ESP-IDF
     * ends an application's static memory at 0x3fcdc700 up to 5.1 and at
     * 0x3fcdb700 from 5.3 on (SRAM_DRAM_END in its memory.ld.in), below its
     * own second stage. Our stage lies above both. */
    GUEST_RAM = 0x3fc88000, GUEST_RAM_END = 0x3fcdc700, GUEST_BUS = 0x6f0000,
    /* Before it 16 KB of instruction cache. */
    GUEST_CODE = 0x40374000, GUEST_CODE_END = GUEST_RAM_END + GUEST_BUS,
    GUEST_RTC_FAST = 0x600fe000, GUEST_RTC_FAST_END = 0x60100000,
    GUEST_RTC_SLOW = 0x50000000, GUEST_RTC_SLOW_END = 0x50002000,
    /* The last page of the constants' window shows the image's first page,
     * by which an application finds itself. An image may not cover it. */
    GUEST_CONSTANTS = 0x3c000000, GUEST_CONSTANTS_END = 0x3dff0000,
    GUEST_TEXT = 0x42000000, GUEST_TEXT_END = 0x43ff0000,
};

typedef enum { GUEST_SKIP, GUEST_TO_RAM, GUEST_TO_RTC, GUEST_MAP_CONSTANTS, GUEST_MAP_TEXT } guest_kind_t;

typedef struct {
    uint32_t to, from, bytes; /* from: of the data, in the image. */
    guest_kind_t kind;
} guest_segment_t;

typedef struct {
    uint32_t entry, limit;
    uint32_t at;   /* Of the next header, or behind the last segment. */
    uint32_t size; /* With checksum and digest, once guest_image_end took it. */
    unsigned total, count;
    guest_segment_t segment[GUEST_SEGMENTS];
} guest_image_t;

/* The three in this order: the first GUEST_HEAD bytes, then for each of
 * `total` segments the GUEST_SEGMENT_HEAD bytes at `at`, then the end. No
 * image is longer than limit bytes. */
guest_error_t guest_image_head(guest_image_t *image, const uint8_t head[GUEST_HEAD], uint32_t limit);
guest_error_t guest_image_segment(guest_image_t *image, const uint8_t head[GUEST_SEGMENT_HEAD]);
guest_error_t guest_image_end(guest_image_t *image);
/* Whether any part of it runs from flash. A second stage has none. */
bool guest_image_mapped(const guest_image_t *image);

static inline uint32_t guest_word(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
