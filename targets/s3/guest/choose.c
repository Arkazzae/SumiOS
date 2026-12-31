#include "choose.h"
#include "../keys.h"
#include "../store.h"
#include "sumios/files.h"
#include <string.h>

s3_next_t s3_start_next(const s3_start_t *f)
{
    if (f->trial || f->setup || !f->keyboard)
        return START_SYSTEM;
    /* A system on trial or in slot B does not start a guest and says so
     * where it is asked. That is no news of the guest. */
    if (f->guest && f->back && f->back != GUEST_BACK_TRIAL)
        return START_BACK;
    /* Esc also finds firmware copied since the last look at the card.
     * Keep Enter and G0 as shortcuts when there was something to choose. */
    if (f->key == S3_KEY_ESC)
        return START_CHOICE;
    if (f->key == S3_KEY_ENTER)
        return f->guest || f->files ? START_CHOICE : START_SYSTEM;
    return START_WINDOW;
}

void guest_note_load(guest_note_t *note)
{
    *note = (guest_note_t){0};
    size_t size = s3_app_load(S3_SYSTEM_ID, S3_GUEST_KEY, note, sizeof *note);
    if (!size || size > sizeof *note || note->name[sizeof note->name - 1])
        *note = (guest_note_t){0};
}

bool guest_note_save(const guest_note_t *note)
{
    size_t size = note->flags || note->name[0] ? 1 + strlen(note->name) : 0;
    return s3_app_save(S3_SYSTEM_ID, S3_GUEST_KEY, size ? note : NULL, size);
}

bool guest_note_set(uint8_t flags, bool on)
{
    guest_note_t note;
    guest_note_load(&note);
    note.flags = on ? note.flags | flags : note.flags & ~flags;
    if (!(note.flags & (GUEST_NOTE_COPY | GUEST_NOTE_MOVE)))
        memset(note.name, 0, sizeof note.name);
    return guest_note_save(&note);
}

bool guest_file_listed(const char *name)
{
    size_t n = strlen(name);
    if (n < 5 || n >= GUEST_NAME || (name[0] == '.' && name[1] == '_'))
        return false;
    if (strchr(name, '/') || strchr(name, '\\'))
        return false;
    const char *end = name + n - 4;
    return end[0] == '.' && (end[1] | 32) == 'b' && (end[2] | 32) == 'i' && (end[3] | 32) == 'n';
}

void guest_note_card(void)
{
    bool found = false;
    os_folder_t *folder = os_folder_open(GUEST_FOLDER);
    if (folder) {
        os_entry_t entry;
        while (!found && os_folder_next(folder, &entry))
            found = !entry.folder && guest_file_listed(entry.name);
        os_folder_close(folder);
    } else if (os_error() != OS_NOT_FOUND) {
        return;
    }
    guest_note_set(GUEST_NOTE_FILES, found);
}
