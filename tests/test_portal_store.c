/* The words of the Store's calls. Whatever else a browser sends is refused whole. */
#include <string.h>

#include "portal/store.h"
#include "test.h"

static bool command(portal_store_request_t *r, const char *body)
{
    memset(r, 0xa5, sizeof *r);
    return portal_store_command(r, body, strlen(body));
}

static bool piece(portal_store_request_t *r, const char *query, size_t length)
{
    memset(r, 0xa5, sizeof *r);
    return portal_store_piece(r, query, strlen(query), length);
}

static void commands(void)
{
    portal_store_request_t r;
    CHECK(command(&r, "select snake") && r.command == WEB_STORE_SELECT && !strcmp(r.id, "snake"));
    CHECK(command(&r, "install a-15-letter-id1 4294967295") && r.command == WEB_STORE_INSTALL &&
          !strcmp(r.id, "a-15-letter-id1") && r.token == UINT32_MAX);
    CHECK(command(&r, "remove snake 7") && r.command == WEB_STORE_REMOVE && r.token == 7);
    CHECK(command(&r, "stop 7") && r.command == WEB_STORE_STOP && r.token == 7);
    static const char *const wrong[] = {
        "", "select", "select ", "select  snake", " select snake", "select snake ", "select Snake", "select ../snake",
        "select sna_ke", "select a-16-letter-id12", "select snake 7", "install snake", "install snake ", "install snake 0",
        "install snake 07", "install snake -7", "install snake 4294967296", "install snake 7 7", "install 7", "remove snake",
        "stop", "stop ", "stop 0", "stop snake", "stop 7 7", "open snake", "close 7", "status", "SELECT snake",
        "select snake\n", "stop 7\r\n", "stop 99999999999",
    };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; ++i)
        if (command(&r, wrong[i])) {
            printf("taken: \"%s\"\n", wrong[i]);
            ++test_failures;
        }
    CHECK(!portal_store_command(&r, "select sn\0ke", 12));
    /* The size counts, not a zero after it. */
    CHECK(portal_store_command(&r, "stop 77", 6) && r.token == 7);
}

static void pieces(void)
{
    portal_store_request_t r;
    CHECK(piece(&r, "id=snake&token=7&offset=0", 1) && !strcmp(r.id, "snake") && r.token == 7 && !r.offset);
    CHECK(piece(&r, "id=a-15-letter-id1&token=4294967295&offset=4294965247", 2048) && r.offset == UINT32_MAX - 2048);
    static const char *const wrong[] = {
        "", "id=", "id=snake", "id=snake&token=7", "id=snake&token=7&offset=", "id=snake&token=&offset=0",
        "id=&token=7&offset=0", "id=snake&token=0&offset=0", "id=snake&token=7&offset=00", "id=snake&token=7&offset=-1",
        "id=snake&token=7&offset=4294967296", "id=snake&token=7&offset=4294965248", "id=snake&token=07&offset=0",
        "id=snake&token=7&offset=0&offset=0", "id=snake&offset=0&token=7", "token=7&id=snake&offset=0",
        "id=snake&token=7&offset=0&size=9", "id=../x&token=7&offset=0", "id=sna%6be&token=7&offset=0",
        "id=a-16-letter-id12&token=7&offset=0", "id=snake&token=7&offset= 0", "ID=snake&token=7&offset=0",
    };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; ++i)
        if (piece(&r, wrong[i], 2048)) {
            printf("taken: \"%s\"\n", wrong[i]);
            ++test_failures;
        }
    CHECK(!piece(&r, "id=snake&token=7&offset=0", 0));
    CHECK(!piece(&r, "id=snake&token=7&offset=0", 2049));
    CHECK(!piece(&r, "id=snake&token=7&offset=0", SIZE_MAX));
    CHECK(!portal_store_piece(&r, NULL, 0, 1));
    /* Cut at any byte it is another number or nothing, and never read past its end. */
    static const char whole[] = "id=snake&token=71&offset=20";
    for (size_t n = 0; n < sizeof whole - 1; ++n) {
        char *cut = malloc(n + 1); /* Exact, for the sanitizer. */
        memcpy(cut, whole, n);
        bool taken = portal_store_piece(&r, n ? cut : NULL, n, 1);
        CHECK(taken == (n == sizeof whole - 2) && (!taken || r.offset == 2));
        free(cut);
    }
}

int main(void)
{
    commands();
    pieces();
    TEST_END();
}
