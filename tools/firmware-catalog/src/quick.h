#pragma once
/* Small, stateless decision for a trusted early entry point. The caller
 * supplies verified slot, setup, crash and lock facts. It handles PIN and
 * the hand-off. These results are intentions only, never permission to boot. */
enum quick_state {
    Q_LOGO,
    Q_MAIN,
    Q_SECOND,
    Q_THIRD,
    Q_FOURTH,
    Q_ARMED,
    Q_HOME = 10,
    Q_GUEST,
    Q_FILES,
    Q_SETTINGS,
    Q_UNLOCK,
    Q_RECOVERY
};
enum quick_key { Q_NONE, Q_ESC, Q_ENTER, Q_UP, Q_DOWN, Q_TIMEOUT };
enum quick_flags {
    Q_HAS_GUEST = 1,
    Q_KEYBOARD = 2,
    Q_TRIAL = 4,
    Q_LOCKED = 8,
    Q_SETUP = 16,
    Q_CRASH = 32,
    Q_SLOT_B = 64,
    Q_SAW_FILE = 128
};
int quick_step(int state, int key, int flags);
