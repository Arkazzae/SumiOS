#pragma once
#include "desktop.h"
#include "shell/shell.h"

void s3_home_app(int index, const char *language, shell_app_t *out);
const uint8_t *s3_home_cover(int index, uint8_t *room);

void s3_home_start(desktop_t *d, bool requested);
bool s3_home_key(desktop_t *d, os_key_t key);
void s3_home_refuse(unsigned view);
void s3_home_played(void);
bool s3_home_typing(void);
bool s3_home_editing(void);
void s3_home_render(desktop_t *d);
bool s3_home_idle(const desktop_t *d);
int64_t s3_home_clock(int64_t now);
