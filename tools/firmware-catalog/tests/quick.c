#include "quick.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    int checks = 0;
    for (int facts = 0; facts < 256; facts++) {
        for (int state = Q_LOGO; state <= Q_ARMED; state++)
            for (int key = Q_NONE; key <= Q_TIMEOUT; key++) {
                int next = quick_step(state, key, facts);
                ++checks;
                if ((facts & (Q_TRIAL | Q_SETUP)) || !(facts & Q_KEYBOARD)) {
                    assert(next == Q_HOME);
                    continue;
                }
                if (facts & Q_CRASH) {
                    assert(next == Q_RECOVERY);
                    continue;
                }
                if (state == Q_LOGO && key == Q_ESC)
                    assert(next == ((facts & Q_LOCKED) ? Q_UNLOCK : Q_MAIN));
                if (facts & Q_LOCKED)
                    assert(next == Q_LOGO || next == Q_UNLOCK || next == Q_HOME);
                if (state == Q_LOGO && key == Q_TIMEOUT)
                    assert(next == Q_HOME);
                if (next == Q_GUEST) {
                    assert(facts & Q_HAS_GUEST);
                    assert(!(facts & (Q_LOCKED | Q_SLOT_B)));
                    assert(state == Q_ARMED && key == Q_TIMEOUT);
                }
                if (next == Q_ARMED)
                    assert((facts & Q_HAS_GUEST) && !(facts & Q_SLOT_B));
                if (next == Q_FILES || next == Q_SETTINGS)
                    assert(key == Q_ENTER);
                if (key == Q_ESC)
                    assert(next != Q_GUEST && next != Q_FILES && next != Q_SETTINGS);
            }
    }
    const int yes = Q_KEYBOARD | Q_HAS_GUEST;
    assert(quick_step(Q_LOGO, Q_ENTER, Q_KEYBOARD) == Q_HOME);
    assert(quick_step(Q_LOGO, Q_ENTER, yes) == Q_MAIN);
    assert(quick_step(Q_MAIN, Q_DOWN, yes) == Q_SECOND);
    assert(quick_step(Q_SECOND, Q_ENTER, yes) == Q_ARMED);
    assert(quick_step(Q_ARMED, Q_ENTER, yes) == Q_ARMED);
    assert(quick_step(Q_ARMED, Q_ESC, yes) == Q_SECOND);
    assert(quick_step(Q_ARMED, Q_TIMEOUT, yes) == Q_GUEST);
    assert(quick_step(Q_THIRD, Q_ENTER, yes) == Q_FILES);
    assert(quick_step(Q_FOURTH, Q_ENTER, yes) == Q_SETTINGS);
    assert(quick_step(Q_SECOND, Q_ENTER, Q_KEYBOARD) == Q_FILES);
    assert(quick_step(Q_THIRD, Q_ENTER, Q_KEYBOARD) == Q_SETTINGS);
    assert(quick_step(Q_ARMED, Q_TIMEOUT, Q_KEYBOARD) == Q_HOME);
    assert(quick_step(Q_ARMED, Q_TIMEOUT, yes | Q_LOCKED) == Q_UNLOCK);
    assert(quick_step(98, Q_DOWN, yes) == Q_HOME);
    assert(quick_step(Q_LOGO, Q_DOWN, -1) == Q_HOME);
    printf("%d combinations OK\n", checks);
}
