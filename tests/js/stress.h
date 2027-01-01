/* What a build with JS_STRESS needs: everything moves at every step, free memory gets filled, and
 * now and then there is no room. A place that a step kept in a variable over a collection shows at
 * once. */
#pragma once
#ifdef JS_STRESS
#include "js_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t stress_every = 1, stress_seed = 1, stress_odds = 16;
static const char *stress_sure; /* A step that asked for much can take it in parts. */

static uint32_t stress_random(void)
{
    stress_seed ^= stress_seed << 13;
    stress_seed ^= stress_seed >> 17;
    return stress_seed ^= stress_seed << 5;
}

static void stress_check(const js_vm_t *vm, const char *when)
{
    if (js_check(vm))
        return;
    printf("! the block is broken %s\n", when);
    fflush(stdout);
    abort();
}

void js_stress(js_vm_t *vm)
{
    static uint32_t turn;
    if (!stress_every || ++turn % stress_every)
        return;
    uint32_t collections = vm->collections, most = vm->most;
    stress_check(vm, "before");
    stress_sure = NULL;
    js_collect(vm, stress_random() % 8 == 0);
    memset(vm->free, 0xaa, (size_t)(vm->limit - vm->free));
    stress_check(vm, "after");
    vm->collections = collections;
    vm->most = most;
}

bool js_stress_room(const js_vm_t *vm, uint32_t bytes)
{
    if (vm->free + bytes <= stress_sure)
        return false;
    /* A step that asks for hundreds of pieces has to come to an end as well. */
    bool no = vm->fp && stress_odds && vm->failed < 4 && (char *)vm->sp - vm->limit < 4096 &&
              stress_random() % stress_odds == 0;
    stress_sure = no ? NULL : vm->free + bytes;
    return no;
}
#endif
