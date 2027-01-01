/* The pages of flash that an app can have for its data. Each piece is a block of its own here, so that
 * the sanitizers notice a pointer that goes beyond its end or is used after the app has closed. */
#include <stdlib.h>
#include <string.h>

#include "stage/internal.h"
#include "stage/stage.h"
#include "../../sdk/package.h"

enum {
    PAGE = OS_APP_PAGE,
    PAGES = 44, /* What a device without apps has. */
    ZEROS = 16, /* After each piece. */
};

static size_t all = PAGES * PAGE - ZEROS, together = PAGES * PAGE - ZEROS;
static bool fails;
static uint8_t *pieces[PAGES * PAGE / OS_FLASH_STEP + 1];
static int count;         /* Of the finished ones. pieces[count] is the one that grows. */
static size_t size, done; /* Of that one, 0 when there is none. */
static size_t used;       /* By all of them, in whole steps. */

void stage_flash(size_t room, size_t longest)
{
    stage_require(longest <= room && room <= PAGES * PAGE - ZEROS, "stage_flash() has more than a device");
    all = room;
    together = longest;
}

void stage_flash_fails(bool is)
{
    fails = is;
}

static size_t steps(size_t bytes)
{
    return (bytes + ZEROS + OS_FLASH_STEP - 1) / OS_FLASH_STEP * OS_FLASH_STEP;
}

static void drop(void)
{
    free(pieces[count]);
    pieces[count] = NULL;
    size = done = 0;
}

static void give_up(void)
{
    if (size)
        used -= steps(size);
    drop();
}

void stage_flash_end(void)
{
    drop();
    while (count)
        free(pieces[--count]);
    memset(pieces, 0, sizeof pieces);
    used = 0;
}

size_t os_flash_room(size_t *longest)
{
    size_t left = stage_is_open() && all > used ? all - used : 0;
    if (longest)
        *longest = left < together ? left : together;
    return left;
}

bool os_flash_start(size_t bytes)
{
    size_t longest;
    if (!stage_is_open())
        return false;
    give_up();
    os_flash_room(&longest);
    if (!bytes || bytes > longest)
        return false;
    stage_require(!posix_memalign((void **)&pieces[count], OS_FLASH_STEP, bytes + ZEROS), "no memory");
    memset(pieces[count], 0xFF, bytes + ZEROS); /* Flash that is erased. */
    size = bytes;
    used += steps(bytes);
    return true;
}

const void *os_flash_add(const void *data, size_t bytes)
{
    static const uint32_t magic = OS_PACKAGE_MAGIC;
    if (!size)
        return NULL;
    stage_require(data && bytes == (size - done < OS_FLASH_STEP ? size - done : OS_FLASH_STEP),
                  "os_flash_add() takes OS_FLASH_STEP bytes, and in the last call what is left");
    /* A device takes no data that looks like the start of an app's package where a page starts. */
    if ((used - steps(size) + done) % PAGE == 0 && bytes >= sizeof magic && !memcmp(data, &magic, sizeof magic)) {
        give_up();
        return NULL;
    }
    if (fails) {
        drop(); /* Its pages stay out of the way until the app closes, as on a device. */
        return NULL;
    }
    uint8_t *piece = pieces[count];
    memcpy(piece + done, data, bytes);
    done += bytes;
    if (done == size) {
        memset(piece + size, 0, ZEROS);
        ++count;
        size = done = 0;
    }
    return piece;
}
