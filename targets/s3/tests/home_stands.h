/* What home.c asks of the rest of the system and a test of one part does not
 * look at: a finished first start in the store, no apps, no card, no notices.
 * Include it after home.c. A test that has its own apps defines HOME_APPS, and
 * one with its own records and card HOME_RECORDS. */
#pragma once
#include "../lock.h"

#ifndef HOME_RECORDS
static uint8_t record[FIELDS] = {[ENABLED] = 1, [DONE] = 1, [CLOCK_24] = 1};
size_t s3_app_load(const char *id, const char *key, void *out, size_t size)
{
    (void)id;
    if (strcmp(key, S3_HOME_KEY) || size != sizeof record)
        return 0;
    memcpy(out, record, size);
    return size;
}
bool s3_app_save(const char *id, const char *key, const void *data, size_t size)
{
    (void)id, (void)key, (void)data, (void)size;
    return true;
}
void guest_note_card(void) {}
void s3_files_release(void) {}
void s3_files_release_named(void) {}
#endif
enum s3_storage s3_storage(void) { return S3_RAM; }
size_t s3_store_free(void) { return 0; }

static s3_home_frame_t frame;
s3_home_frame_t *s3_home_frame(void) { return &frame; }
void s3_prepare_scene(const gfx_scene_t *s) { (void)s; }
#ifndef HOME_APPS
uint8_t *s3_app_buffer(unsigned size) { (void)size; return NULL; }
void s3_home_app(int index, const char *language, shell_app_t *out)
{
    (void)index, (void)language;
    *out = (shell_app_t){0};
}
int s3_apps_count(void) { return 0; }
int s3_apps_find(const char *id) { (void)id; return -1; }
uint32_t s3_apps_generation(void) { return 1; }
bool s3_apps_look(uint8_t *work, bool offer) { (void)work, (void)offer; return false; }
void s3_select(desktop_t *desktop, unsigned selection) { (void)desktop, (void)selection; }
#endif
const uint8_t *s3_home_cover(int index, uint8_t *room) { (void)index, (void)room; return NULL; }
library_app_t s3_apps_app(int k, const char *language)
{
    (void)k, (void)language;
    return (library_app_t){0};
}
bool s3_card_foreign(void) { return false; }
bool os_space(uint32_t *a, uint32_t *b) { (void)a, (void)b; return false; }
bool s3_consent_list(desktop_t *desktop) { (void)desktop; return false; }
bool s3_consent_listed(void) { return false; }
bool s3_account_list(desktop_t *desktop) { (void)desktop; return false; }
bool s3_account_listed(void) { return false; }
static unsigned outside_lists; /* Settings asked for the apps from outside. */
bool s3_sideload_list(desktop_t *desktop) { desktop->view = ALLOWING; ++outside_lists; return true; }
bool s3_sideload_listed(void) { return true; }
bool s3_crash_last(s3_crash_t *c) { (void)c; return false; }
void s3_crash_text(const s3_crash_t *c, char out[S3_CRASH_TEXT]) { (void)c, (void)out; }
uint32_t s3_played_seconds(const char *id) { (void)id; return 0; }
static const s3_notice_t quiet;
const s3_notice_t *s3_notice_at(unsigned i) { (void)i; return &quiet; }
const char *s3_notice_owner(unsigned i) { (void)i; return ""; }
void s3_notice_dismiss(unsigned i) { (void)i; }
/* lock.c, without a PIN. */
#ifndef HOME_LOCK
bool s3_locked(void) { return false; }
#endif
bool s3_lock_set(void) { return false; }
enum s3_lock_when s3_lock_when(void) { return S3_LOCK_DARK; }
bool s3_lock_choose(unsigned when) { (void)when; return false; }
void s3_lock_ask(enum s3_lock_ask what, int64_t now) { (void)what, (void)now; }
bool s3_wall_local(unsigned city, os_time_t *out) { (void)city, (void)out; return false; }
inbox_t *s3_notify_inbox(void) { return NULL; }
void s3_notify(s3_notify_t kind, const char *detail) { (void)kind, (void)detail; }
