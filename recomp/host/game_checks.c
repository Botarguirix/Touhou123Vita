/* Checks around game functions that failed under the recompiled host, to find out
 * why before changing anything. Each wrapper inspects the guest state, logs what is
 * unexpected and then runs the translated original (with a logged fallback where
 * noted).
 *
 * 0x465370  an object sets its current action: it looks the action number
 *           ([this+0x13c], int16) up in its pattern map ([this+0x160], an MSVC
 *           std::map<int, ...>) and dereferences the result. In some fights on PC (about 1
 *           run in 5, timing dependent) the key was missing and the checked iterator stopped the game with
 *           "invalid parameter" (0x81ff70). */
#include "win32.h"

#include <stdlib.h>

#include <stdio.h>
#include <string.h>

static GuestFn set_action_original;

/* MSVC 2008 std::map: +4 head node, +8 size; node: +0 left, +4 parent, +8 right,
   +0xc key, +0x15 isnil. */
static int map_has(uint32_t map, int32_t key) {
    uint32_t head = rd32(map + 4), node = rd32(head + 4);
    for (unsigned depth = 0; depth < 64 && node && !rd8(node + 0x15); depth++) {
        int32_t k = (int32_t)rd32(node + 0xc);
        if (k == key) return 1;
        node = key < k ? rd32(node) : rd32(node + 8);
    }
    return 0;
}

/* Largest key below key, or the smallest key if there is none (-1 if empty). */
static int32_t map_key_below(uint32_t map, int32_t key) {
    uint32_t head = rd32(map + 4), node = rd32(head + 4);
    int32_t below = -1, smallest = -1;
    for (unsigned depth = 0; depth < 64 && node && !rd8(node + 0x15); depth++) {
        int32_t k = (int32_t)rd32(node + 0xc);
        if (k < key) { below = k; node = rd32(node + 8); }
        else { smallest = k; node = rd32(node); }
    }
    return below >= 0 ? below : smallest;
}

static void list_keys(uint32_t node, int32_t from, char *out, size_t size, unsigned *n) {
    if (!node || rd8(node + 0x15) || *n >= 60) return;
    list_keys(rd32(node), from, out, size, n);
    size_t len = strlen(out);
    if (*n < 60 && len + 12 < size && (int32_t)rd32(node + 0xc) >= from) {
        snprintf(out + len, size - len, " %d", (int32_t)rd32(node + 0xc));
        (*n)++;
    }
    list_keys(rd32(node + 8), from, out, size, n);
}

static void set_action_checked(Cpu *c) {
    uint32_t self = c->ecx.d, map = rd32(self + 0x160);
    int32_t action = (int16_t)rd16(self + 0x13c);
    /* first sight of each object type: its map size, to compare PC and Vita */
    static uint32_t seen[64];
    static unsigned seen_count;
    uint32_t vtable = rd32(self);
    unsigned k = 0;
    while (k < seen_count && seen[k] != vtable) k++;
    if (k == seen_count && seen_count < 64 && map) {
        seen[seen_count++] = vtable;
        trace("# set-action: first object with vtable %08x has %u patterns", vtable, rd32(map + 8));
    }
    if (map && !map_has(map, action)) {
        static unsigned reported;
        if (reported++ < 10) {
            char keys[700] = "";
            unsigned n = 0;
            list_keys(rd32(rd32(map + 4) + 4), 500, keys, sizeof keys, &n);
            /* [esp] returns into set_action (0x438ca0), [esp+4] into whoever asked */
            trace("# set-action 0x465370: object %08x (vtable %08x) action %d not in its map %08x "
                  "(%u entries; keys from 500:%s) - requested from %08x via %08x, thread %08x", self,
                  vtable, action, map, rd32(map + 8), keys, rd32(c->esp.d + 4), rd32(c->esp.d + 0x10),
                  rd32(c->fs_base + 0x24));
        }
        /* Fallback chosen by the user over a closed game: run the nearest existing action
           below (a wrong effect for a moment instead of the checked iterator stopping the
           process). The root cause (a card effect the CPU spawns, 0x74c9ca) is still open. */
        int32_t fallback = map_key_below(map, action);
        if (fallback >= 0) {
            static unsigned substituted;
            if (substituted++ < 10)
                trace("# set-action: using action %d instead of %d", fallback, action);
            wr16(self + 0x13c, (uint16_t)fallback);
        }
    }
    set_action_original(c);
}

/* 0x489610 (thiscall, action as its only argument) looks an action up in the same
   pattern map ([this+0x160]) and returns a field of the pattern. On PC (Sanae's story,
   after beating Reimu) the CPU's card effect at 0x74cae0 asked it for action 807, which
   the object does not have, and the checked iterator stopped the game. Same fallback
   as set_action_checked: the nearest action below. */
static GuestFn pattern_field_original;

static void pattern_field_checked(Cpu *c) {
    uint32_t self = c->ecx.d, map = rd32(self + 0x160), arg = c->esp.d + 4;
    int32_t action = (int16_t)rd16(arg);
    if (map && !map_has(map, action)) {
        int32_t fallback = map_key_below(map, action);
        static unsigned reported;
        if (reported++ < 10)
            trace("# pattern 0x489610: object %08x (vtable %08x) action %d not in its map, using %d"
                  " - requested from %08x", self, rd32(self), action, fallback, rd32(c->esp.d));
        if (fallback >= 0)
            wr16(arg, (uint16_t)fallback);
    }
    pattern_field_original(c);
}

/* 0x444620 pops the front of the std::list at 0x89a884 (head node [0x89a888], size
   [0x89a88c]) until its size comes down to the byte at 0x89a456. On the Vita, after a
   few fights, the size said there were nodes left in an empty list and the checked
   iterator stopped the game (dump: f_00444620 -> 0x81ff70). The size is set to the real
   node count before the original runs; why they disagree is still open. */
static GuestFn trim_list_original;

static void trim_list_checked(Cpu *c) {
    uint32_t head = rd32(0x89a888u), size = rd32(0x89a88cu), n = 0;
    if (head) {
        for (uint32_t node = rd32(head + 4); node && node != head && n < 100000; node = rd32(node + 4))
            n++;
        if (n != size) {
            static unsigned reported;
            if (reported++ < 10)
                trace("# list 0x89a884: size %u but %u nodes, thread %08x", size, n, rd32(c->fs_base + 0x24));
            wr32(0x89a88cu, n);
        }
    }
    trim_list_original(c);
}

/* State trace (threads.c): the battle manager's update is entry 3 of its vtable, called
   once per logic step for the whole battle, round intro included (measured on PC in
   story mode: vtable 0x858934, entry 0x480e00; 0x8588EC is the base class and is never
   called). Each mode may have its own subclass, so the entry is hooked from the live
   object's vtable, for up to four different ones. The state is sampled after the
   update returns. */
enum { BM_HOOKS = 4 };
static uint32_t bm_addr[BM_HOOKS];
static GuestFn bm_orig[BM_HOOKS];
void state_trace_sample(uint32_t mgr);
void state_trace_before(uint32_t mgr);
#define BM(i) static void bm_w##i(Cpu *c) { uint32_t self = c->ecx.d; state_trace_before(self); bm_orig[i](c); state_trace_sample(self); }
BM(0) BM(1) BM(2) BM(3)
static void (*const bm_w[BM_HOOKS])(Cpu *) = {bm_w0, bm_w1, bm_w2, bm_w3};
void battle_update_hook(uint32_t mgr) {
    uint32_t a = rd32(rd32(mgr) + 12);
    for (unsigned i = 0; i < BM_HOOKS; i++) {
        if (bm_addr[i] == a) return;
        if (!bm_addr[i]) {
            if (!(bm_orig[i] = guest_lifted(a))) return;
            bm_addr[i] = a;
            guest_intercept(a, bm_w[i]);
            trace("# state trace: battle update %08x (vtable %08x) hooked", a, rd32(mgr));
            return;
        }
    }
}

/* T123_BOXDUMP (threads.c): the boxes as the battle's hit check finds them: 0x482820 (called through a vtable, so it can be intercepted; it calls 0x47D0D0 directly) */
static GuestFn hit_check_original;
void state_trace_boxdump(void);
void state_trace_listdump(uint32_t mgr);
static void hit_check_dump(Cpu *c) {
    state_trace_boxdump();
    state_trace_listdump(c->ecx.d);
    hit_check_original(c);
}

/* T123_SELOG (threads.c): every sound the game plays, 0x43E1E0 playSEWaveBuffer(int id) (cdecl) */
static GuestFn se_original;
void state_trace_note_se(uint32_t id);
static void se_logged(Cpu *c) {
    state_trace_note_se(rd32(c->esp.d + 4));
    se_original(c);
}

void game_checks_init(void) {
    if (getenv("T123_SELOG") && (se_original = guest_lifted(0x0043E1E0u)))
        guest_intercept(0x0043E1E0u, se_logged);
    if ((getenv("T123_BOXDUMP") || getenv("T123_LISTDUMP")) && (hit_check_original = guest_lifted(0x00482820u)))
        guest_intercept(0x00482820u, hit_check_dump);
    pattern_field_original = guest_lifted(0x00489610u);
    if (pattern_field_original)
        guest_intercept(0x00489610u, pattern_field_checked);
    trim_list_original = guest_lifted(0x00444620u);
    if (trim_list_original)
        guest_intercept(0x00444620u, trim_list_checked);
    set_action_original = guest_lifted(0x00465370u);
    if (set_action_original)
        guest_intercept(0x00465370u, set_action_checked);
}
