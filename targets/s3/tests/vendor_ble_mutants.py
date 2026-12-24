"""Breaks one rule at a time in the parts around the closed Bluetooth controller:
the rings between the CPUs, the adapter from our host to HCI, the table of
functions, the start, and what the system's task does with it. A test has to fail for each. The rings also run under
the thread sanitizer, which sees an order of memory accesses that is missing
even where this computer's CPU keeps it by itself.

    python3 targets/s3/tests/vendor_ble_mutants.py [text in the mutant's name or file]
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get("CC", "cc")
JOBS = 3
FLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-O1", "-g", "-w"]
MEMORY = ["-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
# On macOS the thread sanitizer does not see what memcpy() does. Loops it sees.
THREADS = ["-fsanitize=thread", "-fno-builtin", "-include", "bytes.h"]
BYTES = """#pragma once
#include <string.h>
#undef memcpy
#undef memset
#define memcpy copy_bytes
#define memset set_bytes
static inline void copy_bytes(void *to, const void *from, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        ((unsigned char *)to)[i] = ((const unsigned char *)from)[i];
}
static inline void set_bytes(void *to, int value, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        ((unsigned char *)to)[i] = (unsigned char)value;
}
"""

MUTANTS = [
    # The rings
    ("the head is read without order", "ring.c", "if (LOAD(&r->head) == tail)",
     "if (__atomic_load_n(&r->head, __ATOMIC_RELAXED) == tail)"),
    ("the head is written without order", "ring.c", "STORE(&r->head, head);",
     "__atomic_store_n(&r->head, head, __ATOMIC_RELAXED);"),
    ("the tail is read without order", "ring.c", "LOAD(&r->tail)",
     "__atomic_load_n(&r->tail, __ATOMIC_RELAXED)"),
    ("the tail is written without order", "ring.c", "STORE(&r->tail, tail);",
     "__atomic_store_n(&r->tail, tail, __ATOMIC_RELAXED);"),
    ("the size's bytes are not counted", "ring.c", "< VH_OVERHEAD + n)", "< n)"),
    ("one byte is never used", "ring.c", "< VH_OVERHEAD + n)", "<= VH_OVERHEAD + n)"),
    ("a refusal is not counted", "ring.c", "        STORE(&r->refused, r->refused + 1);\n", ""),
    ("packets of any size", "ring.c", "!n || n > VH_PACKET || ", "!n || "),
    ("empty packets", "ring.c", "!n || n > VH_PACKET || ", "n > VH_PACKET || "),
    ("a spoilt size is believed", "ring.c", "        n = VH_PACKET;", "        ;"),
    ("keys stay in the ring", "ring.c", "    memset(r->data + i, 0, first);\n", ""),
    ("keys stay at its beginning", "ring.c", "    memset(r->data, 0, n - first);\n", ""),
    ("no wrapping when writing", "ring.c", "    if (n > first)\n        memcpy(r->data, ", "    if (0)\n        memcpy(r->data, "),
    # Commands and credits
    ("a command without a credit", "hci.c", "!h->queued || !h->credits || ", "!h->queued || "),
    ("two commands at once", "hci.c", "if (h->asked || !h->queued ||", "if (!h->queued ||"),
    ("credits add up", "hci.c", "h->credits = p[at];", "h->credits += p[at];"),
    ("the credits of a status are not read", "hci.c", "h->credits = p[at];", "if (!at) h->credits = p[at];"),
    ("no first credit", "hci.c", "    h->credits = 1; ", "    h->credits = 0; "),
    ("nobody is woken for a command", "hci.c", "    ++h->facts.commands;\n    h->kick();", "    ++h->facts.commands;"),
    ("the queue runs over", "hci.c", "if (h->queued + 3 + n > sizeof h->queue)", "if (0)"),
    ("a full queue goes unseen", "hci.c", "        broken(h, VH_FULL, opcode, 0);\n", ""),
    ("commands before the start is over", "hci.c", "return h->facts.state == VH_READY && queue(",
     "return alive(h) && queue("),
    ("keys stay in the queue", "hci.c", "    memset(h->queue + h->queued, 0, n);\n", ""),
    ("keys stay after a failure", "hci.c", "    memset(h->queue, 0, sizeof h->queue); ", "    ;"),
    ("keys stay in the last packet", "hci.c", "    memset(h->packet, 0, sizeof h->packet);\n", ""),
    ("the answer to another command", "hci.c", "!h->asked || opcode != get16(h->queue)", "!h->asked"),
    ("an answer to nothing", "hci.c", "!h->asked || opcode != get16(h->queue)", "opcode != get16(h->queue)"),
    ("a refusal goes unseen", "hci.c", "        else\n            broken(h, VH_REFUSED, opcode, p[0]);", ""),
    ("every refusal is the end", "hci.c", "        if (forgive(opcode, on, p[0]))", "        if (0)"),
    ("a refused enable is forgiven", "hci.c", "return !on && status == DISALLOWED;", "return status == DISALLOWED;"),
    ("a refused update is not told", "hci.c",
     "        ble_event_t e = {.type = BLE_EVENT_UPDATED, .status = p[0], .handle = handle & 0x0fff};\n"
     "        ++h->facts.forgiven;\n        ble_controller_event(h->host, &e);",
     "        ++h->facts.forgiven;"),
    # The parameters
    ("data over 31 bytes", "hci.c", "    if (size >= sizeof p)\n        return false;\n", ""),
    ("the channels in the wrong place", "hci.c", "p[13] = a->channel_map;", "p[12] = a->channel_map;"),
    ("latency and timeout swapped", "hci.c", "put16(p + 6, q->latency);\n    put16(p + 8, q->timeout);",
     "put16(p + 8, q->latency);\n    put16(p + 6, q->timeout);"),
    ("the two keys swapped", "hci.c", "memcpy(p + 7, peer_irk, 16);\n    memcpy(p + 23, local_irk, 16);",
     "memcpy(p + 23, peer_irk, 16);\n    memcpy(p + 7, local_irk, 16);"),
    ("no key is a key of zeros", "hci.c", "    if (!ltk)\n        return command(context, LE_NO_KEY, p, 2);\n",
     "    static const uint8_t none[16];\n    if (!ltk)\n        ltk = none;\n"),
    # The start
    ("nothing is reset", "hci.c", "{RESET, 1}, {READ_VERSION, 9}", "{READ_VERSION, 9}"),
    ("the events are not chosen", "hci.c", "{SET_EVENT_MASK, 1},\n    ", ""),
    ("our buffers are not told", "hci.c", "{HOST_BUFFERS, 1}, {SET_HOST_FLOW, 1}", "{SET_HOST_FLOW, 1}"),
    ("our data has no limit", "hci.c", "{HOST_BUFFERS, 1}, {SET_HOST_FLOW, 1}", "{HOST_BUFFERS, 1}"),
    ("more buffers than the ring holds", "hci.c", "(h->from->size - ROOM_FROM) /", "(h->from->size) /"),
    ("more packets than the ring holds", "hci.c", "(uint8_t)(count < room ? count : room)", "(uint8_t)count"),
    ("tiny buffers are taken", "hci.c", "if (size < 27 || !count)", "if (0)"),
    ("a longer buffer than the ring's packets", "hci.c",
     "        if (size > VH_PACKET - HEADER)\n            size = VH_PACKET - HEADER;\n", ""),
    ("an answer cut short", "hci.c", "(!p[0] && n < START[h->step].answer)", "0"),
    ("a controller without pacing is refused", "hci.c", "if (p[0] && !pacing)", "if (p[0])"),
    ("features it lacks are offered", "hci.c", "has(p, 33, 6) ? set_data_length : NULL", "set_data_length"),
    ("the wrong feature is looked at", "hci.c", "has(p, 27, 2)", "has(p, 27, 3)"),
    ("packets from before the start", "hci.c", "    while (vh_pop(from, h->packet)) {}\n", ""),
    ("events from before the reset", "hci.c",
     "    if (!h->step && h->facts.state == VH_STARTING)\n        return true;            /* from before the reset */\n", ""),
    ("too much power goes unseen", "hci.c", "if (h->facts.power > VENDOR_BLE_DBM)", "if (0)"),
    ("another power is asked for", "bluetooth.c", "BA_POWER_0_DBM + VENDOR_BLE_DBM / BA_POWER_STEP", "BA_POWER_0_DBM + 3"),
    # Links
    ("a link that failed", "hci.c", "if (e->status || h->up ||", "if (h->up ||"),
    ("a link that we would lead", "hci.c", " || e->connected.role != 1)", ")"),
    ("advertising goes on beside the link", "hci.c", "        if (get16(q) == LE_ADVERTISE && q[3])",
     "        if (0)"),
    ("the command under way is dropped", "hci.c", "unsigned at = h->asked ? length(h->queue) : 0;", "unsigned at = 0;"),
    ("a resolved address is the peer's own", "hci.c", "            if (p[5] >= 2) {", "            if (0) {"),
    ("the end of a link leaves its packets", "hci.c",
     "            h->up = h->closing = false;\n            h->in_flight = h->owed = 0;",
     "            h->up = h->closing = false;"),
    ("the end of another link", "hci.c", "if (h->up && e.handle == h->handle) {\n            if (e.status)",
     "if (h->up) {\n            if (e.status)"),
    ("an end that failed", "hci.c", "            if (e.status) {\n                broken(h, VH_REFUSED, DISCONNECT, e.status);\n                return true;\n            }\n", ""),
    ("encryption that ended goes on", "hci.c", "e.encryption.enabled = code == 0x30 || p[3];", "e.encryption.enabled = true;"),
    ("a refreshed key is a new one", "hci.c", "e.encryption.refresh = code == 0x30;", ""),
    ("the new timeout is not kept", "hci.c", "            h->timeout = e.updated.timeout * 10u;", "            ;"),
    # Data
    ("no limit on packets", "hci.c", " || h->in_flight >= h->controller.acl_count)", ")"),
    ("packets of any length", "hci.c", "        size > h->controller.acl_size || ", "        "),
    ("empty packets are sent", "hci.c", "handle != h->handle || !size ||", "handle != h->handle ||"),
    ("packets for a link that is gone", "hci.c", "h->facts.state != VH_READY || !h->up || ", "h->facts.state != VH_READY || "),
    ("the boundary is lost", "hci.c", "handle | (unsigned)boundary << 12", "handle"),
    ("completed packets of another link", "hci.c", "if (!h->up || (get16(p) & 0x0fff) != h->handle)", "if (!h->up)"),
    ("more completed than sent", "hci.c", "            count = h->in_flight;\n", ""),
    ("a count of zero is progress", "hci.c", "        if (!count)\n            continue;\n", ""),
    ("completed packets are not given back", "hci.c",
     "        e.completed.count = count;\n        ble_controller_event(h->host, &e);", ""),
    ("our buffers are never free again", "hci.c", "    pay(h);\n", ""),
    ("our buffers are free twice", "hci.c", "        return;                 /* the next time then */\n    h->owed = 0;",
     "        return;"),
    ("a list longer than its packet", "hci.c", "if (!n || n < 1 + 4u * p[0])", "if (!n)"),
    ("lengths are not compared", "hci.c", "return n >= 3 && n == 3u + p[2] && event(", "return n >= 3 && event("),
    ("a length of data is believed", "hci.c", "n < HEADER || n != HEADER + (unsigned)get16(p + 3)", "n < HEADER"),
    ("an event cut short", "hci.c", "        if (n < 13)\n            return false;\n", ""),
    ("an unknown event is an error", "hci.c", "    default:\n        ++h->facts.unknown;\n        return true;\n    }\n    ble_controller_event(h->host, &e);\n    return true;\n}\n\nstatic bool take",
     "    default:\n        return false;\n    }\n    ble_controller_event(h->host, &e);\n    return true;\n}\n\nstatic bool take"),
    # Time and trouble
    ("no limit for an answer", "hci.c", "        if (!left(h->clock, h->turn, VH_ANSWER_MS))", "        if (0)"),
    ("no answer and no credit are one", "hci.c", "h->asked ? VH_NO_ANSWER : VH_NO_CREDIT", "VH_NO_ANSWER"),
    ("a pause is the controller's fault", "hci.c", "gap < PAUSE ? gap : PAUSE;", "gap;"),
    ("a link that never ends", "hci.c", "            broken(h, VH_NO_END, DISCONNECT, 0);", "            ;"),
    ("a peer that takes nothing keeps the link", "hci.c",
     "            disconnect(h, h->handle, 0x13);     /* Remote User Terminated Connection */\n", ""),
    ("a silent controller is not asked", "hci.c", "            command(h, READ_VERSION, NULL, 0);\n", ""),
    ("lost packets go unseen", "hci.c", "    if (vh_refused(h->from) != h->lost)", "    if (0)"),
    ("a hardware error goes unseen", "hci.c", "        broken(h, VH_HARDWARE, 0, n ? p[0] : 0);\n", ""),
    ("an overflow goes unseen", "hci.c",
     "    case 0x1a:                  /* Data Buffer Overflow, 7.7.26 */\n        broken(h, VH_LOST, 0, 0);",
     "    case 0x1a:"),
    ("the first reason is lost", "hci.c", "    if (!alive(h))\n        return;\n    h->facts.state = VH_BROKEN;",
     "    h->facts.state = VH_BROKEN;"),
    # The table
    ("another version of the table", "ble_osi.c", ".version = BA_OSI_VERSION,", ".version = 9,"),
    ("a hole in the table", "ble_osi.c", "    .coex_phase = coex_phase,\n", ""),
    ("one line for two interrupts", "ble_osi.c", "        taken[i] = true;\n", ""),
    ("a line is not given back", "ble_osi.c", "    taken[(const uint8_t *)handle - LINE] = false;\n", ""),
    ("no line left goes unseen", "ble_osi.c", "    ++vb_osi_facts.interrupts;\n", ""),
    ("a freed interrupt still comes", "ble_osi.c", "    interrupt_disable(handle);\n", ""),
    ("masked is not told as an interrupt", "ble_osi.c", "return !vk_may_wait();", "return false;"),
    ("a semaphore starts empty", "ble_osi.c", "        q->count = init;", "        ;"),
    ("a semaphore starts over its limit", "ble_osi.c", "init <= max ? queue_create(max, 0) : NULL", "queue_create(max, 0)"),
    ("a queue's size wraps", "ble_osi.c", "__builtin_mul_overflow((size_t)room, (size_t)item, &data)",
     "(data = (uint32_t)(room * item), 0)"),
    ("a deleted queue keeps its waiters", "ble_osi.c", "    vk_drop(q);\n", ""),
    ("a deleted mutex stays with its owner", "ble_osi.c", "    vk_mutex_drop(m);\n", ""),
    ("the interrupt's send waits", "ble_osi.c",
     "        *(int32_t *)woken = 0;\n    return vk_send(q, item, VK_BACK, 0);",
     "        *(int32_t *)woken = 0;\n    return vk_send(q, item, VK_BACK, 5);"),
    ("the address of Wi-Fi", "ble_osi.c", "    mac[5] = (uint8_t)(mac[5] + 2);", "    ;"),
    ("whole microseconds for halves", "ble_osi.c", "return 2 * cycles;", "return cycles;"),
    ("sleep goes unseen", "ble_osi.c", "{ ++vb_osi_facts.asleep; }", "{}"),
    ("a failure goes unseen", "ble_osi.c", "    ++vb_osi_facts.failed;\n", ""),
    # The modem for Bluetooth
    ("Bluetooth's clocks stay closed", "radio.c", "        set(CLOCKS, MODEM_CLOCKS_ALL);\n", ""),
    ("Wi-Fi's part of the PHY starts too", "radio.c",
     "        if (!vr_bluetooth)\n            phy_wifi_enable_set(1);", "        phy_wifi_enable_set(1);"),
    ("Wi-Fi's part of the PHY stops too", "radio.c",
     "        if (!vr_bluetooth)\n            phy_wifi_enable_set(0);", "        phy_wifi_enable_set(0);"),
    ("the temperature is followed for Wi-Fi", "radio.c", "phy_param_track_tot(!vr_bluetooth, vr_bluetooth);",
     "phy_param_track_tot(true, false);"),
    # CPU0 takes the modem away
    ("the modem keeps its supply", "radio.c", "    set(DIG_ISO, MODEM_ISOLATED);\n    set(DIG_PWC, MODEM_OFF);\n", ""),
    ("the lock on the transmitter outlives the PHY", "radio.c", "    vr_facts.held = false;\n    set(DIG_ISO", "    set(DIG_ISO"),
    ("the temperature sensor stays on", "radio.c", "    no_supply();\n    sensor(false);\n", "    no_supply();\n"),
    ("the converter keeps its supply", "radio.c", "    if (adc_on)\n        sar_power(false);\n", ""),
    ("the detector keeps its supply", "radio.c", "    if (detector_on)\n        sar_power(false);\n", ""),
    ("the converter's users are forgotten", "radio.c", "        adc_on = detector_on = sensor_on = false;\n", ""),
    ("Bluetooth's turn does not end", "radio.c", "    vr_bluetooth = false;\n    vr_facts.at", "    vr_facts.at"),
    # Start and stop
    ("too little heap is tried", "bluetooth.c", "vk_heap_free() < VB_HEAP ? VB_NO_HEAP : 0", "0"),
    ("the parts are started as they were left", "bluetooth.c", "    reset();\n", ""),
    ("the parts stay in reset", "bluetooth.c", "    REG(RESETS) &= ~(uint32_t)BLUETOOTH_RESETS;\n", ""),
    ("the supply stays on", "bluetooth.c", "    vr_supply(false);\n", ""),
    ("the PHY serves Wi-Fi", "bluetooth.c", "    vr_bluetooth = true;\n", ""),
    ("the PHY goes on serving Bluetooth", "bluetooth.c", "    vr_bluetooth = false;\n", ""),
    ("a failed calibration goes unseen", "bluetooth.c", "step(VB_ENABLE, vr_facts.failed)", "step(VB_ENABLE, 0)"),
    ("the library's sleep is on", "bluetooth.c", "    .hw_target_code = BA_TARGET_S3,",
     "    .hw_target_code = BA_TARGET_S3,\n    .sleep_mode = 1,"),
    ("no stop after a failure", "bluetooth.c", "    int32_t error = vb_facts.error;\n    stop();",
     "    int32_t error = vb_facts.error;\n    if (good)\n        stop();"),
    ("a failure looks like an end", "bluetooth.c", "    if (good) {\n        vb_facts.state = VB_OFF;", "    if (1) {\n        vb_facts.state = VB_OFF;"),
    ("the enabled controller is not disabled", "bluetooth.c", "    if (reached >= VB_CALLS)", "    if (reached > VB_CALLS)"),
    ("the one that did not start is disabled", "bluetooth.c", "    if (reached >= VB_CALLS)", "    if (reached >= VB_ENABLE)"),
    ("its memory stays", "bluetooth.c", "        btdm_controller_deinit();", "        ;"),
    ("packets wait for the next bell", "bluetooth.c", "for (unsigned n; !closing && (n = vh_pop(&vb_to, packet));)",
     "for (unsigned n = !closing ? vh_pop(&vb_to, packet) : 0; n; n = 0)"),
    ("the bell rings on", "bluetooth.c", "    REG(BELL) = 0;\n", ""),
    ("the bell wakes nobody", "bluetooth.c", "    vk_send(&work, NULL, VK_BACK, 0);\n", ""),
    ("the bell stays on after the end", "bluetooth.c", "    vo_port_interrupts(0, 1u << BELL_LINE);\n", ""),
    ("the last start's interrupts are still taken", "bluetooth.c", "    vb_osi_clear();                     /* the", "    /* the"),
    ("the waiting task's stack counts", "bluetooth.c", "if (t.priority && t.free", "if (t.free"),
    # CPU0's limits
    ("no limit for the start and the stop", "watch.c", "    } else if (now - s.since > VW_LIMIT_MS) {\n        end(VW_LATE);\n", "    }\n    if (0) {\n"),
    ("the time counts before the state", "watch.c", "    if (vp_fault.kind) {", "    if (vw_facts.state != VW_ON && now - s.since > VW_LIMIT_MS) {\n        end(VW_LATE);\n    } else if (vp_fault.kind) {"),
    ("a fault goes unseen", "watch.c", "    if (vp_fault.kind) {", "    if (0) {"),
    ("a refusal goes unseen", "watch.c", "    } else if (vb_facts.state == VB_FAILED) {\n        end(VW_FAILED);\n", "\n    "),
    ("an adapter that gave up goes on", "watch.c", "    if (s.adapter->facts.state == VH_BROKEN)\n        end(VW_BROKEN);\n    else if", "    if"),
    ("no memory for the task", "watch.c", "        vb_facts.state = VB_FAILED;\n", ""),
    ("CPU1 goes on", "watch.c", "    vp_stop();\n", ""),
    ("the modem goes on", "watch.c", "    vr_cut();  ", "    ;  "),
    ("the modem goes before CPU1", "watch.c", "    vp_stop();\n    vr_cut();  ", "    vr_cut();\n    vp_stop();  "),
    ("the memory is wiped while the core writes", "watch.c", "    vp_stop();\n", "    vp_stop();\n    memset(s.memory, 0, s.size);\n    s.size = 0;\n"),
    ("the memory comes back with its keys", "watch.c", "    memset(s.memory, 0, s.size);\n", ""),
    ("the adapter keeps its keys", "watch.c", "    vh_end(s.adapter);\n", "    s.adapter->facts.state = VH_OFF;\n"),
    ("the library's data stay as they were", "watch.c", "    vd_load();\n    vw_facts.state = VW_OFF;", "    vw_facts.state = VW_OFF;"),
    ("a start takes the data as they are", "watch.c", "    vd_load();                  /* not", "    /* not"),
    ("the ROM's delays stay too short", "watch.c", "    esp_rom_set_cpu_ticks_per_us(s.mhz); ", "    "),
    ("the heap begins in the rings", "watch.c", "s.memory + s.taken, s.size - s.taken", "s.memory, s.size"),
    ("a second start takes over", "watch.c", "    if (vw_facts.state != VW_OFF)\n        return;\n    vh_end", "    vh_end"),
    ("asking again gives more time", "watch.c", "    if (vw_facts.state != VW_STARTING && vw_facts.state != VW_ON)\n        return;\n", ""),
    ("the time counts from the start", "watch.c", "    vw_facts.state = VW_STOPPING;\n    s.since = now;\n", "    vw_facts.state = VW_STOPPING;\n"),
    ("nobody asks CPU1 any more", "watch.c", "    if (vw_last_look)\n        vw_last_look();\n    vp_stop();\n", "    vp_stop();\n    if (vw_last_look)\n        vw_last_look();\n"),
    ("an orderly stop counts as a cut", "watch.c", "vw_facts.cuts += why != VW_FINE;", "++vw_facts.cuts;"),
    ("the state from before the end is lost", "watch.c", "    vw_facts.step = vb_facts.step;\n    vw_facts.error = vb_facts.error;\n", ""),
    ("nobody looks for what came", "watch.c", "return wait < VW_LOOK_MS ? wait : VW_LOOK_MS;", "return wait;"),
    ("a key stays in the adapter's queue", "hci.c", "    h->asked = h->up = false;\n    memset(h->queue, 0, sizeof h->queue);\n", "    h->asked = h->up = false;\n"),
    ("the closed adapter still takes calls", "hci.c", "    h->facts.state = VH_OFF;\n    h->queued = 0;", "    h->queued = 0;"),
    ("the ROM's pointers stay", "data.c", "    {0x3fcefa14, 0x3fceffac, 0},            /* .bss.interface.bluetooth */\n", ""),
    ("the ROM's older variables stay", "data.c", "    {0x3fcef180, 0x3fcef1a4, 0},            /* .bss_btdm */\n", ""),
    ("the ROM's options stay", "data.c", "    {0x3fcef958, 0x3fcefa14, 0x400577a8},   /* .data.interface.bluetooth */\n", ""),
    ("the ROM's options become zeros", "data.c", "rom[i].from ? WORD(rom[i].from + at) : 0", "0"),
    ("the ROM's last variable stays", "data.c", "at < rom[i].end - rom[i].to;", "at + 4 < rom[i].end - rom[i].to;"),
    ("the ROM's variables go into USB's", "data.c", "0x3fceffac, 0}", "0x3fceffb8, 0}"),
    ("closing waits for a packet", "bluetooth.c", "    closing = true;\n    vb_kick();", "    closing = true;"),
    # Under the system's task
    ("a gap of old bytes behind the adapter", "ble_radio.c", "memset(memory, 0, head);  ", "memset(memory, 0, sizeof *r.adapter);  "),
    ("the adapter's keys come back with the memory", "ble_radio.c", "    vault_wipe(r.adapter, sizeof *r.adapter);\n", ""),
    ("a failed start is asked again for ever", "ble_radio.c", "        ended();\n        return -1;\n", "        ended();\n        return 0;\n"),
    ("no word about a cut", "ble_radio.c", "        note(VL_CUT, vw_facts.reason, vw_facts.during, vw_facts.step);\n", ""),
    ("a broken controller goes unseen", "ble_radio.c", "return r.m && r.running && vw_facts.state == VW_OFF;", "return false;"),
    ("nobody asks for the orderly stop", "ble_radio.c", "        vw_stop(now);\n", ""),
    ("the cut is left out", "ble_radio.c", "        vw_cut();\n", ""),
    ("what came waits for the next look", "ble_radio.c", "return r.m && vw_waits();", "return false;"),
    ("the rest ends before the event", "ble_radio.c", ".interval * 5u / 4 + S3_BLE_REST", ".interval"),
    ("a rest without a link", "ble_radio.c", " || !r.m->host.link.up)", ")"),
    ("a rest as long as the other side likes", "ble_radio.c", "    if (ms > S3_BLE_REST_MOST)\n        ms = S3_BLE_REST_MOST;\n", ""),
    ("nobody rests between two sectors", "../ble/system.c", "    s3_library_rest = s3_ble_radio_rest;\n", ""),
    ("every end is a cut", "../ble/system.c", "    return s3_ble_radio_end(s.now);", "    return true;"),
    ("the PHY is not given back", "../ble/system.c", "    s3_phy_give(S3_PHY_BLUETOOTH);\n", ""),
    ("Wi-Fi in use is pushed out", "../ble/system.c", "    if (wifi_wanted())\n        return -1;\n", ""),
]

KERNEL = ["kernel.c", "heap.c"]
# The system's task over all of it, but for CPU1, as the Makefile builds it.
SYSTEM = ["ble_radio.c", "watch.c", "log.c", "tell.c", "hci.c", "ring.c", "../radio/owner.c", "../scheduler.c", "../wifi/crypto.c",
          *(f"../ble/{n}.c" for n in ("system", "host", "l2cap", "att", "gatt", "smp", "crypto", "p256")),
          *(f"../crypto/{n}.c" for n in ("ec", "bn", "bn_soft"))]
HOST = ["vendor_host.c"]
# The test, the sources beside it, those it includes itself, and other files of the tests.
TESTS = [("test_vendor_ring.c", ["ring.c"], [], [], MEMORY),
         ("test_vendor_ring.c", ["ring.c"], [], [], THREADS),
         ("test_vendor_hci.c", ["hci.c", "ring.c"], [], ["hci_model.c"], MEMORY),
         ("test_vendor_ble_osi.c", ["ble_osi.c", *KERNEL], [], HOST, MEMORY),
         ("test_vendor_watch.c", ["watch.c", "hci.c", "ring.c"], [], ["hci_model.c"], MEMORY),
         ("test_vendor_radio.c", KERNEL, ["radio.c"], HOST, MEMORY),
         ("test_vendor_data.c", [], ["data.c"], [], MEMORY),
         ("test_vendor_bluetooth.c", ["ring.c", *KERNEL], ["bluetooth.c"], HOST, MEMORY),
         ("test_vendor_ble.c", SYSTEM, [], ["hci_model.c"], MEMORY)]


def switches(tree):
    """What sources.sh gives the files of a product with Bluetooth."""
    return ["-DS3_VENDOR_ON=1", "-DS3_VENDOR_BLE=1", "-DWIFI_SCAN_MAX=4", "-include", str(tree / "targets/s3/ble/on.h"),
            *(f"-I{ROOT / p}" for p in ("sdk/include", "components/shell/include", "components/gfx/include",
                                        "components/ui/include", "components/board/include"))]


def failure(tree, changed=None):
    """The first test that fails, or None."""
    for i, (test, sources, inside, others, sanitizer) in enumerate(TESTS):
        if changed and changed not in sources + inside:
            continue
        name = test + (" with threads" if sanitizer is THREADS else "")
        out = tree / f"t{i}"
        built = subprocess.run(
            [CC, *FLAGS, *sanitizer, "-I", str(tree), *(switches(tree) if sources is SYSTEM else []), "-o", str(out),
             *(str(tree / "targets/s3/tests" / s) for s in [test, *others]),
             *(str(tree / "targets/s3/vendor" / s) for s in sources), "-lpthread"],
            capture_output=True, text=True)
        if built.returncode:
            sys.exit(f"{test} does not compile:\n{built.stderr[:2000]}")
        try:
            run = subprocess.run([str(out)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                 timeout=60, env=os.environ | {"TSAN_OPTIONS": "halt_on_error=1"})
        except subprocess.TimeoutExpired:
            return f"{name} did not end"
        if run.returncode:
            return name
    return None


def copy(tree):
    (tree / "tests").mkdir(parents=True)
    shutil.copy(ROOT / "tests/test.h", tree / "tests")
    (tree / "bytes.h").write_text(BYTES)
    whole = ("vendor", "ble", "radio", "crypto")
    for folder in (".", "tests", "wifi", "usb", "radio/phy", "boot/catalog", *whole):
        (tree / "targets/s3" / folder).mkdir(parents=True, exist_ok=True)
        for path in (ROOT / "targets/s3" / folder).glob("*"):
            if path.suffix == ".h" or path.suffix == ".c" and (folder in whole or "vendor" in path.name or path.name in
                                                              ("hci_model.c", "scheduler.c", "crypto.c")):
                shutil.copy(path, tree / "targets/s3" / folder)


def attempt(top, number, mutant):
    what, name, old, new = mutant
    tree = top / str(number)
    copy(tree)
    path = tree / "targets/s3/vendor" / name
    text = path.read_text()
    if text.count(old) != 1:
        return f"BROKEN {name}: {what}: {text.count(old)} places"
    path.write_text(text.replace(old, new))
    try:
        how = failure(tree, name)
    except SystemExit as e:
        how = None
        what += f": {e}"
    shutil.rmtree(tree)
    return f"{'ok   ' if how else 'ALIVE'} {name}: {what}{f' ({how})' if how else ''}"


def main():
    word = sys.argv[1] if len(sys.argv) > 1 else ""
    chosen = [m for m in MUTANTS if word in m[0] or word == m[1]]
    alive = 0
    with tempfile.TemporaryDirectory() as tmp:
        top = Path(tmp)
        copy(top / "whole")
        bad = failure(top / "whole")
        if bad:
            sys.exit(f"without a change: {bad}")
        with ThreadPoolExecutor(JOBS) as pool:
            for line in pool.map(lambda n: attempt(top, n, chosen[n]), range(len(chosen))):
                print(line, flush=True)
                alive += not line.startswith("ok")
    sys.exit(f"{alive} not noticed" if alive else 0)


if __name__ == "__main__":
    main()
