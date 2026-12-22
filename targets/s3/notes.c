/* os_notes. The app says which notes are down, and the voices of voices.h go into the same blocks
 * as every other sound.
 *
 * The queue is always full, so a note that only went into the next block would come 58 ms late.
 * Instead the blocks that the DMA has not come near are rendered again with the new notes: it
 * starts one to two blocks after the call, at most 11.6 ms. s3_tx_again in i2s.c says which blocks
 * those are. When a tone or music is in one of them, that one and all before it stay as they are,
 * and this one time the note is up to 58 ms late.
 *
 * Eight blocks of eight voices can take 3 ms. So a call renders four, the nearest first, and the
 * next turns of the speaker the rest. These four last 23 ms, and before them come the one or two
 * that stay, so a turn is in time even after a picture. */
#include "notes.h"
#include "i2s.h"
#include "pcm.h"
#include "playback.h"
#include "voice.h"
#include "voices.h"
#include "sumios/devices.h"

_Static_assert((int)VOICES == (int)OS_NOTES_MAX && OS_SAW == 3, "the notes of the SDK");
_Static_assert(S3_FRAMES % NOTE_RUN == 0, "whole runs");

enum { TURN = 4 };

static struct {
    voices_t now;  /* At the start of the block `left` from the end, or of the next one for 0. */
    voices_t before[S3_BUFFERS]; /* At the start of what is in each slot. While something is left,
                                    the slot of the next block has where the old sound would end. */
    uint8_t left;  /* So many blocks at the end of the queue still have the notes of before. */
} notes;

/* `notes` is read and written only while `live` is set: from the first call of an app until the app
 * is closed and the last note has faded, which takes up to 120 ms more. After that nothing refers
 * to it, also no block in the queue, and the next first call starts it from zero. */
static bool open, live;

static void note_rest(void) { live = open || notes.left || voices_sound(&notes.now); }

bool s3_notes_open(void) { return open; }
bool s3_notes_sound(void) { return live && voices_sound(&notes.now); }

/* What needs the sound for itself. As with os_voice, music on its way counts. */
static bool note_taken(void)
{
    return s3_play_pending() || s3_pcm_active() || s3_voice()->state != VOICE_CLOSED;
}

/* The notes that are down in `now`, but in the old sound at the start of block `back`. */
static void note_restart(unsigned back)
{
    const voices_t want = notes.now;
    uint8_t down[VOICES];
    unsigned count = 0;
    for (unsigned i = 0; i < VOICES; ++i)
        if (want.v[i].down)
            down[count++] = want.v[i].note;
    notes.now = notes.before[s3_tx_slot(back)];
    voices_set(&notes.now, down, count, want.wave);
    notes.now.cut = want.cut;
}

/* Goes on with at most `turns` blocks. Each is rendered aside, and copied if the DMA is still far
 * from it. One that it has come near stays, with its state, and the notes start in the block after
 * it from the state that one has. */
static void note_work(unsigned turns)
{
    int16_t samples[S3_FRAMES];
    while (notes.left && turns--) {
        voices_t next = notes.now;
        voices_fill(&next, samples, S3_FRAMES);
        unsigned back = notes.left--;
        if (s3_tx_rewrite(back, samples)) {
            notes.before[s3_tx_slot(back)] = notes.now;
            notes.now = next;
        } else {
            note_restart(notes.left);
        }
    }
}

static void note_change(const uint8_t *down, unsigned count, unsigned wave, bool cut)
{
    voices_t next = notes.now;
    voices_set(&next, down, count, wave);
    next.cut = cut;
    if (!memcmp(&next, &notes.now, sizeof next))
        return;
    unsigned again = s3_tx_again();
    if (!notes.left)
        notes.before[s3_tx_slot(0)] = notes.now;
    if (again != notes.left)
        notes.now = notes.before[s3_tx_slot(again)];
    notes.left = (uint8_t)again;
    voices_set(&notes.now, down, count, wave);
    notes.now.cut = cut;
    note_work(TURN);
}

bool os_notes(const uint8_t *down, int count, os_wave_t wave)
{
    if (count < 0 || count > OS_NOTES_MAX || (count && !down) || (unsigned)wave > OS_SAW)
        return false;
    for (int i = 0; i < count; ++i)
        if (down[i] > 127 || memchr(down, down[i], (size_t)i))
            return false;
#ifdef S3_CARD
    if (note_taken())
        return false;
    if (!live) {
        memset(&notes, 0, sizeof notes);
        s3_tx_keep(); /* What is in the queue has no state here. */
    }
    live = true;
    note_change(down, (unsigned)count, wave, false);
#endif
    open = true; /* The start test has no speaker, and plays nothing. */
    return true;
}

void s3_notes_start(void)
{
    if (!live)
        return;
    for (unsigned i = 0; i < S3_BUFFERS; ++i)
        notes.before[i] = notes.now;
    notes.left = s3_notes_sound() ? (uint8_t)s3_tx_again() : 0;
}

void s3_notes_step(void)
{
    if (!live)
        return;
    if (note_taken()) {
        if (s3_notes_sound() && !notes.now.cut)
            note_change(NULL, 0, notes.now.wave, true);
        open = false;
    }
    note_work(TURN);
    note_rest();
}

void s3_notes_output(int16_t *samples)
{
    if (!live) {
        memset(samples, 0, S3_FRAMES * sizeof *samples);
        return;
    }
    note_work(S3_BUFFERS);
    notes.before[s3_tx_slot(0)] = notes.now;
    voices_fill(&notes.now, samples, S3_FRAMES);
    note_rest();
}

void s3_notes_close(void)
{
#ifdef S3_CARD
    if (!live)
        return;
    if (open)
        note_change(NULL, 0, notes.now.wave, false);
#endif
    open = false;
    note_rest();
}

void s3_notes_clear(void)
{
    open = live = false;
}
