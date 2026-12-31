#include "quick.h"

#ifdef __wasm__
__attribute__((export_name("quick_step")))
#endif
int quick_step(int state, int key, int flags)
{
    if ((unsigned)flags > 255 || (flags & (Q_TRIAL | Q_SETUP)) || !(flags & Q_KEYBOARD))
        return Q_HOME;
    if (flags & Q_CRASH)
        return Q_RECOVERY;
    if ((unsigned)key > Q_TIMEOUT)
        return Q_HOME;
    int guest = (flags & Q_HAS_GUEST) && !(flags & Q_SLOT_B);
    int last = guest ? Q_FOURTH : Q_THIRD;
    if (state == Q_LOGO) {
        if (key == Q_TIMEOUT)
            return Q_HOME;
        if (key == Q_ENTER && !guest && !(flags & Q_SAW_FILE))
            return Q_HOME;
        if (key != Q_ESC && key != Q_ENTER)
            return Q_LOGO;
        return flags & Q_LOCKED ? Q_UNLOCK : Q_MAIN;
    }
    if (flags & Q_LOCKED)
        return Q_UNLOCK;
    if (state == Q_ARMED) {
        if (!guest)
            return Q_HOME;
        if (key == Q_ESC)
            return Q_SECOND;
        return key == Q_TIMEOUT ? Q_GUEST : Q_ARMED;
    }
    if (state < Q_MAIN || state > last || key == Q_ESC || key == Q_TIMEOUT)
        return Q_HOME;
    if (key == Q_UP && state > Q_MAIN)
        return state - 1;
    if (key == Q_DOWN && state < last)
        return state + 1;
    if (key != Q_ENTER)
        return state;
    if (state == Q_MAIN)
        return Q_HOME;
    if (state == last)
        return Q_SETTINGS;
    if (state == last - 1)
        return Q_FILES;
    return guest ? Q_ARMED : Q_HOME;
}
