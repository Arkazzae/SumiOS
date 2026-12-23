"""Breaks one rule at a time in the kernel, the heap and the table under the closed
Wi-Fi library, and expects a test to fail for each. The sources are copied to a
temporary folder, so the working tree is never changed.

    python3 targets/s3/tests/vendor_mutants.py [text in the mutant's name or file]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get("CC", "cc")
FLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-O1", "-g", "-w", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=undefined"]

MUTANTS = [
    # Tasks
    ("priorities ignored", "kernel.c", "return !b || a->priority > b->priority ||", "return !b ||"),
    ("equals in any order", "kernel.c",
     "(a->priority == b->priority && (int32_t)(a->turn - b->turn) < 0);",
     "(a->priority == b->priority);"),
    ("no preemption", "kernel.c", "if (k.started && best() != k.running)\n        vk_port_pend();", ""),
    ("the interrupted task goes to the end", "kernel.c", "    if (t != old) {\n",
     "    if (t != old) {\n        if (old) old->turn = ++k.turn;\n"),
    ("yield does nothing", "kernel.c", "        k.running->turn = ++k.turn;\n        changed();", ""),
    ("an ended task's memory is kept", "kernel.c", "if (old && old->state == ENDED)", "if (0)"),
    ("a task ended by another stays", "kernel.c", "    t->state = ENDED;\n    forget(t);",
     "    t->state = ENDED;"),
    ("the smallest stack is not checked", "kernel.c",
     "    if (!fn || size < VK_STACK_LEAST || priority >= VK_PRIORITIES)\n        return NULL;",
     "    if (!fn || priority >= VK_PRIORITIES)\n        return NULL;"),
    ("priority 0 is given away", "kernel.c",
     "return start(NULL, fn, name, size, arg, priority ? priority : 1);",
     "return start(NULL, fn, name, size, arg, priority);"),
    ("the handle comes after the task ran", "kernel.c",
     "    if (handle)\n        *handle = t;\n    vk_port_prepare(t);", "    vk_port_prepare(t);"),
    ("the stack's guard is not looked at", "kernel.c", "if (!intact(old)) {", "if (0) {"),
    ("a missing stack crashes", "kernel.c", "    if (!block)\n        return NULL;", ""),
    # Masks
    ("an inner leave opens the mask", "kernel.c", "if (!--k.nested)", "if (--k.nested, 1)"),
    ("waiting inside an interrupt", "kernel.c", "k.nested == 1 && !vk_port_inside()", "k.nested == 1"),
    ("waiting while masked", "kernel.c", "k.started && k.nested == 1 &&", "k.started &&"),
    ("locking inside an interrupt", "kernel.c", "if (vk_port_inside() || !self) {", "if (!self) {"),
    ("a mask is not told", "kernel.c", "!*(volatile unsigned *)&k.nested && ", ""),
    # Semaphores and queues
    ("no largest count", "kernel.c", "} else if (q->count < q->room) {", "} else if (1) {"),
    ("a waiter is not handed the item", "kernel.c",
     "    if (w) {\n        copy(w->item, item, q->item);\n        wake(w, true);\n        changed();\n    } else if",
     "    if (0) {\n    } else if"),
    ("the item does not reach the waiter", "kernel.c", "        copy(w->item, item, q->item);\n", ""),
    ("the front is the back", "kernel.c", "put(q, item, where == VK_FRONT);", "put(q, item, false);"),
    ("the ring does not wrap", "kernel.c", "(at >= q->room ? at - q->room : at)", "at"),
    ("the head does not wrap", "kernel.c",
     "if (++q->head == q->room)\n                q->head = 0;", "++q->head;"),
    ("a full queue forgets who waits", "kernel.c",
     "            put(q, w->item, w->front);\n            wake(w, true);\n            changed();", ""),
    ("overwriting adds", "kernel.c", "        q->count = q->head = 0;\n", "        q->head = 0;\n"),
    ("a timeout looks like success", "kernel.c", "        wake(first, false);\n", "        wake(first, true);\n"),
    ("times are cut short", "kernel.c", "(uint64_t)ms * 1000;", "(uint64_t)ms * 999;"),
    ("forever ends", "kernel.c", "self->timed = ms != VK_FOREVER;", "self->timed = true;"),
    ("a time that ended wakes late", "kernel.c", "t->wake <= at &&", "t->wake < at &&"),
    ("those whose time ends together in any order", "kernel.c",
     "(t->wake == first->wake && (int32_t)(t->turn - first->turn) < 0)", "t->wake == first->wake"),
    ("waiters stay when the object goes", "kernel.c",
     "        if (t->state == WAITING && t->object == object)\n            wake(t, false);", ""),
    # Mutexes
    ("the owner cannot lock again", "kernel.c", "    } else if (m->owner == self) {\n        ++m->depth;\n", ""),
    ("one unlock opens all", "kernel.c", "} else if (!--m->depth) {", "} else if (1) {"),
    ("anybody unlocks", "kernel.c", "self && m->owner == self;", "self && m->owner;"),
    ("no inherited priority", "kernel.c", "if (w && w->priority > priority)", "if (0)"),
    ("inheritance ends after one", "kernel.c", "chain < 8", "chain < 1"),
    ("the priority stays after unlocking", "kernel.c", "        release(m);\n        settle(self);\n",
     "        release(m);\n"),
    ("the priority stays after a timeout", "kernel.c",
     "        if (m && m->owner)\n            settle(m->owner);   /*", "        if (0)\n            settle(m->owner);   /*"),
    ("the priority stays after the waiter ended", "kernel.c",
     "    if (m && m->owner)\n        settle(m->owner);\n    changed();", "    changed();"),
    ("unlocking frees it for anybody", "kernel.c",
     "    if (w) {\n        own(m, w);\n        wake(w, true);\n    }\n}", "    if (w)\n        wake(w, true);\n}"),
    ("an ended task keeps its mutexes", "kernel.c", "    while (t->held)\n        release(t->held);\n", ""),
    ("a dropped mutex stays with its owner", "kernel.c",
     "        release(m);\n        settle(owner);\n        changed();", ""),
    # Event groups
    ("all bits are any bit", "kernel.c", "return all ? (bits & want) == want : (bits & want) != 0;",
     "return (bits & want) != 0;"),
    ("bits are not cleared", "kernel.c", "    e->bits &= ~clear;\n", ""),
    ("the first waiter clears for the rest", "kernel.c",
     "            clear |= w->bits;\n", "            before_clear &= ~w->bits;\n"),
    # Timers
    ("no order among timers", "kernel.c",
     "(int32_t)((*slot)->expire - at) <= (int32_t)us", "0"),
    ("arming adds a second time", "kernel.c",
     "{\n    vk_enter();\n    unlink_timer(t);\n    if (t->fn) {", "{\n    vk_enter();\n    if (t->fn) {"),
    ("setting leaves it armed", "kernel.c", "    unlink_timer(t);\n    *t = (vk_timer_t)", "    *t = (vk_timer_t)"),
    ("stopping does nothing", "kernel.c",
     "void vk_timer_stop(vk_timer_t *t)\n{\n    vk_enter();\n    unlink_timer(t);",
     "void vk_timer_stop(vk_timer_t *t)\n{\n    vk_enter();"),
    ("a sooner timer does not wake the task", "kernel.c", "        if (k.timers == t)\n            retime();", ""),
    ("no repetition", "kernel.c", "        if (t->period) {", "        if (0) {"),
    ("the period drifts from the call", "kernel.c", "uint32_t due = t->expire + t->period;",
     "uint32_t due = at + t->period + 1;"),
    ("a late one makes up for all", "kernel.c", "                link_timer(t, at, t->period);",
     "                link_timer(t, at, 0), t->expire = due;"),
    ("long times lose their steps", "kernel.c", "if (t->period & STEPS) {\n            uint32_t left",
     "if (0) {\n            uint32_t left"),
    ("timers run masked", "kernel.c", "        vk_leave();\n        fn(arg);\n        vk_enter();", "        fn(arg);"),
    ("the clock wraps", "kernel.c", "ALARM_MOST = 4000000,", "ALARM_MOST = 400000000,"),
    ("the clock loses parts", "kernel.c", "    k.cycles += us * k.mhz;", "    k.cycles = vk_port_cycles() + 1;"),
    # The heap
    ("the first hole instead of the best", "heap.c", "(!best || size_of(b) < size_of(best))", "!best"),
    ("holes do not grow together ahead", "heap.c",
     "        if (!(next->size & TAKEN)) {\n            unlink_block(next);\n            size += size_of(next);",
     "        if (0) {\n            unlink_block(next);\n            size += size_of(next);"),
    ("holes do not grow together behind", "heap.c", "if (!(b->size & BEFORE_TAKEN)) {", "if (0) {"),
    ("the rest of a hole is lost", "heap.c", "    if (rest < LEAST)\n        return;", "    if (1)\n        return;"),
    ("freed twice", "heap.c", " &&\n            (after(b)->size & BEFORE_TAKEN))\n            return b;",
     ")\n            return b;"),
    ("calloc overflows", "heap.c", "        all = SIZE_MAX;", "        all = 16;"),
    ("calloc leaves what was there", "heap.c", "        memset(p, 0, all);", "        ;"),
    ("realloc loses the bytes", "heap.c", "        memcpy(q, p, old - WORD);\n", ""),
    ("realloc frees what it could not move", "heap.c", "    if (q) {\n        memcpy(q, p, old - WORD);\n",
     "    if (!q)\n        vk_free(p);\n    if (q) {\n        memcpy(q, p, old - WORD);\n"),
    ("refusals are not counted", "heap.c", "        ++h.facts.refused;\n", ""),
    ("the peak is not kept", "heap.c", "        h.facts.peak = h.facts.used;", "        ;"),
    ("huge requests wrap", "heap.c", "size < INT32_MAX ? needs(size) : UINT32_MAX;", "needs(size);"),
    # The library's table
    ("another version of the table", "osi.c", ".version = WA_OSI_VERSION,", ".version = 8,"),
    ("a hole in the table", "osi.c", "    .coex_schm_get_phase_by_idx = coex_phase_at,\n", ""),
    ("masked is not told as an interrupt", "osi.c", "return !vk_may_wait();", "return vk_port_inside();"),
    ("a semaphore starts empty", "osi.c", "        q->count = init;", "        ;"),
    ("a semaphore starts over its limit", "osi.c", "init <= max ? queue_create(max, 0) : NULL",
     "queue_create(max, 0)"),
    ("a queue's size wraps", "osi.c",
     "__builtin_mul_overflow((size_t)room, (size_t)item, &data)", "(data = (uint32_t)(room * item), 0)"),
    ("half a queue stays behind", "osi.c", "    if (!q->queue) {\n        vk_free(q);", "    if (!q->queue) {"),
    ("the box holds no queue", "osi.c", "    q->queue = queue_create((uint32_t)room, (uint32_t)item);",
     "    q->storage = queue_create((uint32_t)room, (uint32_t)item);\n    q->queue = q->storage;"),
    ("the interrupt's send waits", "osi.c",
     "        *(int32_t *)woken = 0;\n    return vk_send(q, item, VK_BACK, 0);",
     "        *(int32_t *)woken = 0;\n    return vk_send(q, item, VK_BACK, 5);"),
    ("the front goes to the back", "osi.c", "vk_send(q, item, VK_FRONT, ticks)", "vk_send(q, item, VK_BACK, ticks)"),
    ("a deleted mutex stays with its owner", "osi.c", "    vk_mutex_drop(m);\n", ""),
    ("ticks of ten ms", "osi.c", "return (int32_t)ms; }", "return (int32_t)(ms / 10); }"),
    ("ms taken for us", "osi.c", "(uint64_t)ms * 1000, repeat", "(uint64_t)ms, repeat"),
    ("a finished timer can be armed", "osi.c", "vk_timer_set(t, NULL, NULL);", "vk_timer_stop(t);"),
    ("an interrupt the CPU cannot give goes unseen", "osi.c",
     "    if (!vo_port_route(source, number))\n        ++vo_facts.interrupts;", "    vo_port_route(source, number);"),
    ("the wrong address", "osi.c", "mac[5] = (uint8_t)(mac[5] + type);", ""),
    ("storage that seems to work", "osi.c", "    *h = 0;\n    return WA_NVS_CLOSED;", "    *h = 0;\n    return 0;"),
    ("random bytes past the end", "osi.c", "n < sizeof word ? n : sizeof word", "sizeof word"),
    ("events get lost", "osi.c", "    if (heard)\n        heard(id, data, size);", ""),
    # The modem's clocks and the lock on the transmitter
    ("the MAC has no clock", "radio.c", "        set(CLOCKS, MODEM_CLOCKS_ALL);\n", ""),
    ("only the clocks that the drivers name", "radio.c", "MODEM_CLOCKS_ALL = 0xfb9fcf", "MODEM_CLOCKS_ALL = 0xf88f8f"),
    ("the PHY's clock goes after its start", "radio.c", "        active = calibrated;\n",
     "        clear(CLOCKS, 1 << 22);\n        active = calibrated;\n"),
    ("the clocks stay on", "radio.c", "        clear(CLOCKS, CLOSED_BY_RESET);\n", ""),
    ("the transmitter is free after the PHY's start", "radio.c",
     "            vr_hold();\n            vr_facts.held = true;", "            vr_facts.held = true;"),
    ("a reset of the MAC frees it", "radio.c", "    if (vr_receive_only)\n        vr_hold();\n    vk_leave();",
     "    vk_leave();"),
    ("a change of the channel frees it", "radio.c", "    if (off || !vr_facts.held) {", "    if (1) {"),
]

TESTS = [("test_vendor_kernel.c", ["kernel.c", "heap.c"]),
         ("test_vendor_osi.c", ["osi.c", "kernel.c", "heap.c"]),
         ("test_vendor_radio.c", ["kernel.c", "heap.c"])]         # it includes radio.c


def failure(tree):
    """The first test that fails, or None."""
    for i, (test, sources) in enumerate(TESTS):
        out = tree / f"t{i}"
        built = subprocess.run(
            [CC, *FLAGS, "-o", str(out), str(tree / "targets/s3/tests" / test),
             str(tree / "targets/s3/tests/vendor_host.c"),
             *(str(tree / "targets/s3/vendor" / s) for s in sources), "-lpthread"],
            capture_output=True, text=True)
        if built.returncode:
            sys.exit(f"{test} does not compile:\n{built.stderr[:2000]}")
        try:
            run = subprocess.run([str(out)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                 timeout=20)
        except subprocess.TimeoutExpired:
            return f"{test} did not end"
        if run.returncode:
            return test
    return None


def main():
    word = sys.argv[1] if len(sys.argv) > 1 else ""
    alive = 0
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp)
        (tree / "targets/s3").mkdir(parents=True)
        (tree / "tests").mkdir()
        shutil.copy(ROOT / "tests/test.h", tree / "tests")
        for folder in ("vendor", "tests"):
            (tree / "targets/s3" / folder).mkdir()
            for path in (ROOT / "targets/s3" / folder).glob("*vendor*" if folder == "tests" else "*"):
                if path.suffix in (".c", ".h"):
                    shutil.copy(path, tree / "targets/s3" / folder)
        bad = failure(tree)
        if bad:
            sys.exit(f"without a change: {bad}")
        for what, name, old, new in MUTANTS:
            if word and word not in what and word != name:
                continue
            path = tree / "targets/s3/vendor" / name
            text = path.read_text()
            if text.count(old) != 1:
                sys.exit(f"{what}: {text.count(old)} places in {name}")
            path.write_text(text.replace(old, new))
            how = failure(tree)
            path.write_text(text)
            print(f"{'ok   ' if how else 'ALIVE'} {name}: {what}{f' ({how})' if how else ''}", flush=True)
            alive += not how
    sys.exit(f"{alive} not noticed" if alive else 0)


if __name__ == "__main__":
    main()
