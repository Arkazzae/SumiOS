#pragma once
#include "card_model.h"

#if defined(S3_VOICE_SESSION) || defined(S3_PORTAL_SESSION)
enum { TEST_CLUSTERS = 40 };
#elif defined(S3_VAULT_SESSION)
enum { TEST_CLUSTERS = 56 };
#else
enum { TEST_CLUSTERS = 80 };
#endif
typedef struct {
    uint8_t boot[512], info[512], fat[2][512], root[2][512];
    uint8_t cluster[TEST_CLUSTERS][512];
    uint32_t start, sectors, reserved, fat_size, data;
    bool wide;
} files_disk_t;
extern files_disk_t files_disk;
void files_fixture(bool wide);
