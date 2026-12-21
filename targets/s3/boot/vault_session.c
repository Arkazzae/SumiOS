/* Script the actual package and scheduler against a disposable FAT32 card.
 * The two complete SV01 hashes come from the OpenSSL simulator backend. */
#include "app.h"
#include "keys.h"
#include "vault.h"
#include "tests/files_disk.h"
#include "card/files.h"
#include "boot/loader/sha256.h"
#include "sumios/vault.h"
#include "uart.h"
#include <string.h>

static unsigned step, polls, cursor;

bool s3_keys_init(void)
{
    files_fixture(true);
    return true;
}

bool s3_button(void) { return false; }

/* An all-public test vector. This object cannot be part of a board build. */
bool __wrap_vault_random(uint8_t *out, size_t size)
{
    static uint8_t next;
    while (size--)
        *out++ = next++;
    return true;
}

static bool check(const char *hash)
{
    os_entry_t e;
    if (model.fault || !os_look("/passwords/vault.bin", &e) || e.size != 10609)
        return false;
    os_file_t *f = os_open("/passwords/vault.bin", OS_READ);
    if (!f)
        return false;
    s3_sha256_t h;
    uint8_t part[256], digest[32];
    s3_sha256_begin(&h);
    size_t n;
    while ((n = os_read(f, part, sizeof part)))
        s3_sha256_add(&h, part, n);
    s3_sha256_end(&h, digest);
    return os_close(f) && !memcmp(digest, hash, 32);
}

static int type(const char *text)
{
    int c = text[cursor++];
    if (!text[cursor]) {
        ++step;
        cursor = 0;
    }
    return c == '\n' ? S3_KEY_ENTER : c;
}

int s3_key_typing(bool typing)
{
    if (++polls < 6)
        return 0;
    switch (step) {
    case 0:
        /* Begin on QR. Pass Stopwatch and Timer before wrapping. */
        if (cursor++ < S3_APP_COUNT - S3_APP_PASSWORDS + 2)
            return S3_KEY_LEFT;
        cursor = 0;
        step = 4;
        return S3_KEY_ENTER;
    case 4:
        if (!typing || strcmp(s3_app_id(), "passwords")) {
            /* No app: the launch was refused. Another app: a key was lost.
             * Passwords without typing: it could not use the card. */
            emit("!vault-launch ");
            emit(*s3_app_id() ? s3_app_id() : "none");
            emit(typing ? " typing" : " silent");
            emit(model.fault ? " fault\n" : "\n");
            return 0;
        }
        return type("sample passphrase\nsample passphrase\n");
    case 5: case 11:
        if (!s3_vault_pending()) {
            emit("!vault-job\n");
            return 0;
        }
        emit("@vault-working\n");
        polls = 0;
        ++step;
        return 0;
    case 6:
        if (!typing)
            return 0;
        if (polls < 10 || s3_vault_pending() ||
            !check("\x8e\xad\xf6\x2c\xf0\xa7\x9a\x1e\xd0\xd2\xdb\xa0\x8c\x99\x05\xdd"
                   "\x16\x7c\xc3\x1d\xda\x9d\x24\x0d\x89\xc7\x23\x37\x4e\x05\xcc\x7a")) {
            emit("!vault-empty\n");
            return 0;
        }
        emit("@vault-empty\n");
        ++step;
        return S3_KEY_ENTER;
    case 7:
        return type("Work\nexample\ntest digits\nGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ\n");
    case 8:
        if (!typing || !check("\xf3\x44\x96\x9e\xe0\x8a\x9c\x85\x42\x11\x08\x1a\xb7\x78\x19\x33"
                              "\xf0\x30\xf4\x74\x8d\xd1\x7a\xf2\xf3\x6c\xb0\x17\x17\x84\x1b\x7f")) {
            emit("!vault-record\n");
            return 0;
        }
        emit("@vault-saved\n");
        ++step;
        return 0xffff;
    case 9:
        if (*s3_app_id() || model.started || model.fault) {
            emit("!vault-close\n");
            return 0;
        }
        ++step;
        return S3_KEY_ENTER;
    case 10: return type("sample passphrase\n");
    case 12:
        if (!typing)
            return 0;
        ++step;
        return S3_KEY_ENTER;
    case 13: {
        /* Only a nonempty unlocked list opens detail on Enter. */
        const uint8_t tick[8] = {[7] = 1};
        uint8_t mac[20];
        if (typing || polls < 10 || !os_totp_mac((const uint8_t *)"12345678901234567890",
                                                20, tick, mac) ||
            memcmp(mac, "\x75\xa4\x8a\x19\xd4\xcb\xe1\x00\x64\x4e"
                        "\x8a\xc1\x39\x7e\xea\x74\x7a\x2d\x33\xab", 20)) {
            emit("!vault-reopen\n");
            return 0;
        }
        emit("@vault-open\n");
        ++step;
        return 0xffff;
    }
    case 14:
        emit(!*s3_app_id() && !model.started && !model.fault ? "@vault-ok\n" : "!vault-exit\n");
        ++step;
        return 0;
    default: return 0;
    }
}
