/* Parts of the app interface that the device does not have yet. They fail the way the real ones do
 * when there is no card and no sensor. */
#include "cardos/files.h"
#include "cardos/system.h"
#include "system/services.h"

os_error_t os_error(void)
{
    return OS_NO_CARD;
}

os_file_t *os_open(const char *path, os_mode_t mode)
{
    return NULL;
}

size_t os_read(os_file_t *file, void *data, size_t size)
{
    return 0;
}

bool os_write(os_file_t *file, const void *data, size_t size)
{
    return false;
}

bool os_seek(os_file_t *file, uint32_t position)
{
    return false;
}

bool os_close(os_file_t *file)
{
    return false;
}

os_folder_t *os_folder_open(const char *path)
{
    return NULL;
}

bool os_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    return false;
}

void os_folder_close(os_folder_t *folder)
{
}

bool os_look(const char *path, os_entry_t *entry)
{
    return false;
}

bool os_make_folder(const char *path)
{
    return false;
}

bool os_rename(const char *from, const char *to)
{
    return false;
}

bool os_remove(const char *path)
{
    return false;
}

bool os_space(uint32_t *free_kb, uint32_t *total_kb)
{
    return false;
}

void files_end(void)
{
}

void os_tone(unsigned hz, unsigned ms)
{
}

void tone_end(void)
{
}

bool os_tilt(os_tilt_t *out)
{
    return false;
}

void tilt_end(void)
{
}
