#include "test.h"
#include "../common/ui.h"
#include "otp.h"
#include "stage/stage.h"
extern const os_app_t app_passwords;
/* The app again, with a key that takes as long as on a device. */
static int slow_derived(uint8_t key[32])
{
    (void)key;
    return 0;
}
#define app_passwords app_slow
#define os_derived    slow_derived
#include "app.c"
#undef app_passwords
#undef os_derived
static const char seed[] = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ";
static const char phrase[] = "sample passphrase";
static void press(unsigned code)
{
    stage_press(code, 0);
}
static bool contains_bytes(const uint8_t *bytes, size_t n, const char *pattern)
{
    for (size_t i = 0; i + strlen(pattern) <= n; i++)
        if (!memcmp(bytes + i, pattern, strlen(pattern)))
            return true;
    return false;
}
/* The search takes Cyrillic as it takes Latin, without case, and ё as е. */
static void searching(void)
{
    CHECK(contains("Почта Ёлки", "ПОЧ") && contains("Почта Ёлки", "елк"));
    CHECK(contains("Мой Счет", "счёт") && contains("Mail", "AI") && contains("x", ""));
    CHECK(!contains("Почта", "почты") && !contains("", "а") && !contains("Р", "Рр"));
}
static void shows(const char *what, const char *language)
{
    char name[32];
    snprintf(name, sizeof name, "%s-%s", what, language);
    CHECK(stage_picture(name));
}
static void troubles(const char *l)
{
    stage_language(l);
    stage_card_in(false);
    stage_open(&app_passwords);
    shows("no-card", l);
    stage_card_in(true);
    press('r');
    CHECK(stage_typing());
    stage_type(phrase);
    press(OS_KEY_ENTER);
    stage_type(phrase);
    press(OS_KEY_ENTER);
    shows("empty", l);
    stage_close();
    stage_open(&app_slow);
    stage_type(phrase);
    press(OS_KEY_ENTER);
    shows("unlocking", l);
    stage_wait(2000);
    shows("unlocking", l);
    stage_close();
    stage_bytes("/passwords/vault.bin", "short", 5);
    stage_open(&app_passwords);
    shows("damaged", l);
    stage_close();
    os_remove("/passwords/vault.bin");
    stage_file("/passwords/vault.tmp", "left behind");
    stage_open(&app_passwords);
    shows("card", l);
    stage_close();
    os_remove("/passwords/vault.tmp");
    /* No room for the new vault. */
    stage_card_space(0);
    stage_open(&app_passwords);
    stage_type(phrase);
    press(OS_KEY_ENTER);
    stage_type(phrase);
    press(OS_KEY_ENTER);
    shows("not-saved", l);
    stage_close();
    stage_card_space(1u << 20);
}
int main(void)
{
    searching();
    CHECK(totp(seed, 59) == 287082);
    CHECK(totp(seed, 1111111109) == 81804);
    CHECK(totp(seed, 20000000000LL) == 353130);
    CHECK(epoch(&(os_time_t){1970, 1, 1, 3, 1, 0, 59, 60}) == 59);
    CHECK(epoch(&(os_time_t){2000, 3, 1, 2, 0, 0, 0, 0}) == 951868800);
    uint8_t buf[64];
    CHECK(decode_secret("invalid!", buf) < 0);
    uint8_t key[32] = {0}, iv[12] = {0}, plain[16] = {0}, cipher[32];
    CHECK(os_seal(key, iv, plain, 16, cipher));
    const uint8_t vector[] = {0xce, 0xa7, 0x40, 0x3d, 0x4d, 0x60, 0x6b, 0x6e,
                              0x07, 0x4e, 0xc5, 0xd3, 0xba, 0xf3, 0x9d, 0x18};
    CHECK(!memcmp(cipher, vector, 16));
    cipher[28] ^= 1;
    CHECK(!os_unseal(key, iv, cipher, 16, buf));
    stage_language("pl");
    stage_open(&app_passwords);
    stage_type(phrase);
    press(OS_KEY_ENTER);
    stage_type(phrase);
    press(OS_KEY_ENTER);
    stage_press('n', OS_CTRL);
    stage_type("Poczta\nada@example.com\ntest secret\n");
    stage_type(seed);
    press(OS_KEY_ENTER);
    size_t n = 0;
    const uint8_t *bytes = stage_file_bytes("/passwords/vault.bin", &n);
    CHECK(bytes && n > 10000 && !contains_bytes(bytes, n, "test secret") &&
          !contains_bytes(bytes, n, seed));
    stage_type("po");
    CHECK(stage_picture("list"));
    press(OS_KEY_ENTER);
    CHECK(!stage_typing());
    CHECK(stage_picture("entry"));
    press(OS_KEY_ENTER);
    stage_wait(61000);
    CHECK(stage_typing());
    stage_type(phrase);
    CHECK(stage_picture("lock"));
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    CHECK(!stage_typing());
    stage_close();
    stage_open(&app_passwords);
    stage_type("wrong passphrase\n");
    press(OS_KEY_ENTER);
    CHECK(stage_typing());
    stage_close();
    uint8_t bad[16000];
    if (bytes && n && n <= sizeof bad) {
        memcpy(bad, bytes, n);
        bad[n - 1] ^= 1;
        stage_bytes("/passwords/vault.bin", bad, n);
        stage_open(&app_passwords);
        stage_type(phrase);
        press(OS_KEY_ENTER);
        press(OS_KEY_ENTER);
        CHECK(stage_typing());
        stage_close();
        CHECK(stage_file_bytes("/passwords/vault.bin", &n) && n > 10000);
    }
    os_remove("/passwords/vault.bin");
    troubles("pl");
    troubles("ru");
    TEST_END();
}
