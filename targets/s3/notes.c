/* os_notes. The app says which notes are down, and the voices of voices.h go into the same blocks
 * as every other sound.
 *
 * The queue is always full, so a note that only went into the next block would come 58 ms late.
 * Instead the blocks that the DMA has not come near are rendered again with the new notes: it
 * starts one to two blocks after the call, at most 11.6 ms. s3_tx_again in i2s.c says which blocks
 * those are. When a tone or music is in one of them, that one and all before it stay as they are,
 * and this one time the note is up to 58 ms late.
 *
 * All of them are rendered in the call, the nearest first, which takes about 3 ms for eight
 * voices. The app draws its picture right after it, and until that is on the panel nothing else
 * runs: whatever was left for later could meet the DMA with the notes of before in it. */
#include "notes.h"
#include "i2s.h"
#include "pcm.h"
#include "playback.h"
#include "voice.h"
#include "voices.h"
#include "sumios/devices.h"

_Static_assert((int)VOICES == (int)OS_NOTES_MAX && OS_SAW == 3, "the notes of the SDK");
_Static_assert(S3_FRAMES % NOTE_RUN == 0, "whole runs");

static struct {
    voices_t now;                /* At the start of the next block. */
    voices_t before[S3_BUFFERS]; /* At the start of what is in each slot. */
} notes;

/* `notes` is read and written only while `live` is set: from the first call of an app until the app
 * is closed and the last note has faded, which takes up to 120 ms more. After that nothing refers
 * to it, also no block in the queue, and the next first call starts it from zero. */
static bool open, live;

static void note_rest(void) { live = open || voices_sound(&notes.now); }

bool s3_notes_open(void) { return open; }
bool s3_notes_sound(void) { return live && voices_sound(&notes.now); }

/* What needs the sound for itself. As with os_voice, music on its way counts. */
static bool note_taken(void)
{
    return s3_play_pending() || s3_pcm_active() || s3_voice()->state != VOICE_CLOSED;
}

/* From now on the notes of `want`. */
static void note_follow(voices_t *s, const voices_t *want)
{
    uint8_t down[VOICES];
    unsigned count = 0;
    for (unsigned i = 0; i < VOICES; ++i)
        if (want->v[i].down)
            down[count++] = want->v[i].note;
    voices_set(s, down, count, want->wave);
    s->cut = want->cut;
}

/* Puts the notes of `want` into every block that may still change. Each is rendered aside, and
 * copied if the DMA is still far from it. One that it has come near stays, with its state, and the
 * notes start in the block after it from the state that one has. */
static void note_again(const voices_t *want)
{
    int16_t samples[S3_FRAMES];
    unsigned back = s3_tx_again();
    notes.before[s3_tx_slot(0)] = notes.now; /* Where the old sound ends. */
    voices_t now = notes.before[s3_tx_slot(back)];
    note_follow(&now, want);
    for (; back; --back) {
        voices_t next = now;
        voices_fill(&next, samples, S3_FRAMES);
        if (s3_tx_rewrite(back, samples)) {
            notes.before[s3_tx_slot(back)] = now;
            now = next;
        } else {
            now = notes.before[s3_tx_slot(back - 1)];
            note_follow(&now, want);
        }
    }
    notes.now = now;
}

static void note_change(const uint8_t *down, unsigned count, unsigned wave, bool cut)
{
    voices_t want = notes.now;
    voices_set(&want, down, count, wave);
    want.cut = cut;
    if (memcmp(&want, &notes.now, sizeof want))
        note_again(&want);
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
    if (s3_notes_sound()) {
        voices_t want = notes.now;
        note_again(&want);
    }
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
    note_rest();
}

void s3_notes_output(int16_t *samples)
{
    if (!live) {
        memset(samples, 0, S3_FRAMES * sizeof *samples);
        return;
    }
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
