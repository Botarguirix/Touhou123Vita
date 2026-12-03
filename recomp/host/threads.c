/* Real threads for the recompiled game (F2.1): every guest thread is a host thread
 * with its own Cpu, guest stack, TIB (fs:) and TLS slots. Critical sections, events
 * and waits map to pthread primitives. Portable: pthreads exist on the PC toolchain
 * (winpthreads) and in VitaSDK. */
#include "win32.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif

/* Guest layout for secondary threads: TIBs after the main TIB/PEB, stacks in the free
   range below the heap. */
enum { MAX_THREADS = 24, THREAD_TIB_BASE = 0x00902000u, THREAD_STACK_BASE = 0x00A00000u,
       THREAD_STACK_SIZE = 0x00040000u };
_Static_assert(THREAD_STACK_BASE + MAX_THREADS * THREAD_STACK_SIZE <= GUEST_HEAP_BASE, "thread stacks");

#define API(name) static void name(Cpu *c)

typedef struct {
    pthread_mutex_t m;
    pthread_cond_t cv;
    int manual, signaled;
    uint64_t set_at;     /* when SetEvent last ran (wake-up latency probe, prof.txt only) */
} Event;

/* Wake-up latency: time from SetEvent to the waiter running again, per waiting thread.
   Only measured while the sampling profiler is on. */
/* NOTE: VitaSDK's __thread is one address for all threads, so wake_tag is only right on
   PC; the per-thread labels of "# wake-ups" are unreliable on the Vita (the totals are
   fine). The game thread is identified by its Cpu instead. */
static __thread uint32_t wake_tag;
static Cpu *game_cpu;
static pthread_mutex_t table_lock_wake = PTHREAD_MUTEX_INITIALIZER;
static struct { uint32_t tag; uint64_t n, sum, max, over1, over4, over8; } wake[16];
static uint64_t wake_report_at;
static void wake_record(uint64_t lat) {
    pthread_mutex_lock(&table_lock_wake);
    unsigned i = 0;
    while (i < 15 && wake[i].tag && wake[i].tag != wake_tag) i++;
    wake[i].tag = wake_tag;
    wake[i].n++; wake[i].sum += lat;
    if (lat > wake[i].max) wake[i].max = lat;
    wake[i].over1 += lat > 1000; wake[i].over4 += lat > 4000; wake[i].over8 += lat > 8000;
    uint64_t now = platform_ticks_us();
    if (!wake_report_at) wake_report_at = now + 10000000;
    if (now >= wake_report_at) {
        wake_report_at = now + 10000000;
        for (unsigned k = 0; k < 16; k++)
            if (wake[k].n > 50)
                trace("# wake-ups: thread %08x: %llu, %llu us avg, worst %llu us, >1 ms %llu, >4 ms %llu, >8 ms %llu",
                      wake[k].tag, (unsigned long long)wake[k].n, (unsigned long long)(wake[k].sum / wake[k].n),
                      (unsigned long long)wake[k].max, (unsigned long long)wake[k].over1,
                      (unsigned long long)wake[k].over4, (unsigned long long)wake[k].over8);
        memset(wake, 0, sizeof wake);
    }
    pthread_mutex_unlock(&table_lock_wake);
}

typedef struct {
    Event done;          /* signaled when the guest thread returns */
    uint32_t start, param, exit_code, tib;
    unsigned index;
    pthread_t host;
    int uid, priority;   /* Vita thread and its pending Win32 priority (SetThreadPriority) */
    Cpu cpu;            /* not _Thread_local: shared by all threads on the Vita */
} Thread;

static pthread_mutex_t table_lock = PTHREAD_MUTEX_INITIALIZER;
static Thread *threads[MAX_THREADS];

static void event_init(Event *e, int manual, int signaled) {
    pthread_mutex_init(&e->m, NULL);
    pthread_cond_init(&e->cv, NULL);
    e->manual = manual;
    e->signaled = signaled;
}

static void event_set(Event *e) {
    pthread_mutex_lock(&e->m);
    if (vprof_active()) e->set_at = platform_ticks_us();
    e->signaled = 1;
    pthread_cond_broadcast(&e->cv);
    pthread_mutex_unlock(&e->m);
}

/* The game's frame clock is a thread that waits 16 or 17 ms on an event, forever (0x4192a0),
   and wakes the game's threads each time: a timed wait that ends a few tenths of a
   millisecond late costs the game its 60 Hz (the traces showed 59.0 steps per second even
   in idle menus). Timed waits of 8 ms or more therefore sleep to ~1.5 ms before the
   deadline and spin the rest. The lateness of those waits is reported every 10 s. */
enum { SPIN_US = 1500, PRECISE_MIN_MS = 8 };
static uint64_t tw_count, tw_late_sum, tw_late_max, tw_report_at;
static void timed_wait_report(uint64_t now) {
    if (!tw_report_at) tw_report_at = now + 10000000;
    if (now < tw_report_at || !tw_count) return;
    tw_report_at = now + 10000000;
    trace("# timed waits (>= %d ms): %llu, ended %llu us late on average, worst %llu us", PRECISE_MIN_MS,
          (unsigned long long)tw_count, (unsigned long long)(tw_late_sum / tw_count), (unsigned long long)tw_late_max);
    tw_count = tw_late_sum = tw_late_max = 0;
}

/* 0 = signaled (WAIT_OBJECT_0), 0x102 = WAIT_TIMEOUT */
static uint32_t event_wait(Event *e, uint32_t ms) {
    pthread_mutex_lock(&e->m);
    int blocked = !e->signaled && ms != 0; /* had to wait for a SetEvent */
    if (!e->signaled && ms != 0xFFFFFFFFu) {
        uint64_t start = platform_ticks_us(), deadline = start + (uint64_t)ms * 1000u;
        int precise = ms >= PRECISE_MIN_MS;
        uint64_t coarse_us = precise ? (uint64_t)ms * 1000u - SPIN_US : (uint64_t)ms * 1000u;
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += (time_t)(coarse_us / 1000000u);
        until.tv_nsec += (long)(coarse_us % 1000000u) * 1000L;
        if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
        while (!e->signaled)
            if (pthread_cond_timedwait(&e->cv, &e->m, &until) == ETIMEDOUT)
                break;
        if (precise && !e->signaled) {
            /* fine part: poll with the lock released so SetEvent can still get in */
            while (!e->signaled && platform_ticks_us() < deadline) {
                pthread_mutex_unlock(&e->m);
                pthread_mutex_lock(&e->m);
            }
            if (!e->signaled) {
                uint64_t end = platform_ticks_us(), late = end > deadline ? end - deadline : 0;
                tw_count++; tw_late_sum += late;
                if (late > tw_late_max) tw_late_max = late;
                timed_wait_report(end);
            }
        }
    } else {
        while (!e->signaled)
            pthread_cond_wait(&e->cv, &e->m);
    }
    uint32_t r = e->signaled ? 0 : 0x102;
    uint64_t lat = 0;
    if (e->signaled && blocked && e->set_at && vprof_active()) {
        uint64_t now = platform_ticks_us();
        lat = now > e->set_at ? now - e->set_at : 0;
    }
    if (e->signaled && !e->manual)
        e->signaled = 0;
    pthread_mutex_unlock(&e->m);
    if (lat || (blocked && r == 0 && vprof_active() && e->set_at)) wake_record(lat);
    return r;
}

/* -- critical sections, keyed by the guest CRITICAL_SECTION address --------------- */
enum { CS_SLOTS = 4096 };
static struct { uint32_t address; pthread_mutex_t m; } sections[CS_SLOTS];

static pthread_mutex_t *section(uint32_t address) {
    unsigned h = (address >> 2) % CS_SLOTS;
    pthread_mutex_lock(&table_lock);
    for (unsigned k = 0; k < CS_SLOTS; k++, h = (h + 1) % CS_SLOTS) {
        if (sections[h].address == address) break;
        if (!sections[h].address) {
            pthread_mutexattr_t attr;
            pthread_mutexattr_init(&attr);
            pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
            pthread_mutex_init(&sections[h].m, &attr);
            sections[h].address = address;
            break;
        }
    }
    pthread_mutex_unlock(&table_lock);
    return &sections[h].m;
}

API(InitializeCriticalSection) { (void)section(ARG(c, 0)); ret_stdcall(c, 0, 1); }
API(InitializeCriticalSectionAndSpinCount) { (void)section(ARG(c, 0)); ret_stdcall(c, 1, 2); }
API(DeleteCriticalSection) { ret_stdcall(c, 0, 1); }
API(EnterCriticalSection) { pthread_mutex_lock(section(ARG(c, 0))); ret_stdcall(c, 0, 1); }
API(LeaveCriticalSection) { pthread_mutex_unlock(section(ARG(c, 0))); ret_stdcall(c, 0, 1); }
API(TryEnterCriticalSection) { ret_stdcall(c, pthread_mutex_trylock(section(ARG(c, 0))) == 0, 1); }

/* -- events and waits --------------------------------------------------------------- */
API(CreateEventA) {
    Event *e = malloc(sizeof *e);
    event_init(e, (int)ARG(c, 1), (int)ARG(c, 2));
    uint32_t h = handle_new(H_EVENT, e, 0);
    trace("CreateEventA(manual=%u, initial=%u) = %08x", ARG(c, 1), ARG(c, 2), h);
    ret_stdcall(c, h, 4);
}
API(SetEvent) {
    Event *e = handle_get(ARG(c, 0), H_EVENT);
    if (e) event_set(e);
    ret_stdcall(c, e != NULL, 1);
}
__thread uint64_t host_wait_us, host_sleep_us, host_wait_calls;

/* State trace for the native engine's oracle (docs/NATIVE_F1.md): once per logic step
   (the game thread's frame wait), both characters' state as TSV, read by
   native/tools/trace_diff.py. statetrace.txt in the data directory (Vita) or
   T123_STATE_TRACE=<file> (PC) turns it on.
   Layout of 1.10a, as the modding community documents it (SokuLib) and checked here
   by the values it gives (HP 10000 at the start, spirit 0..1000):
     *(0x008985E4)        battle manager; +0x0C / +0x10 left / right character
     character +0xEC/+0xF0 position x/y, +0xF4/+0xF8 speed x/y (floats),
               +0x13C action, +0x13E sequence, +0x140 pose (u16),
               +0x184 HP (s16), +0x49E spirit (s16) */
static uint32_t guest_u32(uint32_t a) { return a >= GUEST_STACK_BASE && a + 4 <= GUEST_WINDOW ? rd32(a) : 0; }
static FILE *trace_out;
static unsigned long long trace_frame;
static int trace_battle;
static void state_trace_step(void) {
    static FILE *out;
    static int state = -1;
#define frame trace_frame
    if (state < 0) {
#ifdef __vita__
        char p[1100];
        snprintf(p, sizeof p, "%s/statetrace.txt", host_data_dir);
        FILE *on = fopen(p, "rb");
        state = on != NULL;
        if (on) {
            fclose(on);
            snprintf(p, sizeof p, "%s/state-trace.tsv", host_data_dir);
            out = fopen(p, "w");
        }
#else
        const char *p = getenv("T123_STATE_TRACE");
        state = p && *p;
        if (state) out = fopen(p, "w");
#endif
        if (state && !out) state = 0;
        if (state) {
            fprintf(out, "# th123-trace 1\nframe");
            static const char *f[] = {"x", "y", "vx", "vy", "action", "seq", "pose", "hp", "spirit", "keys", "objs", "cards"};
            for (int pl = 1; pl <= 2; pl++)
                for (unsigned k = 0; k < 12; k++) fprintf(out, "\tp%d.%s", pl, f[k]);
            fputs("\tweather\n", out);
            trace("# state trace: on");
        }
    }
    if (!state) return;
    /* the frame wait only finds the battle manager and hooks its update: the wait does
       not happen exactly once per logic step (two PC runs of one replay gave 10 160 and
       10 085 lines, the pose one step apart), the update does */
    uint32_t mgr = guest_u32(0x008985E4u);
    if (mgr && guest_u32(mgr)) {
        extern void battle_update_hook(uint32_t mgr);
        battle_update_hook(mgr);
    } else if (frame) {
        fflush(out); /* out of a battle: the next one starts at 0 */
        frame = 0;
    }
    trace_battle = mgr && guest_u32(mgr);
    trace_out = out;
}

/* T123_KEYS_FROM=<trace.tsv>: replays a recorded trace's p1.keys step by step instead
   of T123_PRESS's presented frames (whose timing moves the inputs between runs). Called
   for each keyboard poll; while a battle runs it gives the keys of the row of the next
   update (horizontal/vertical sign, buttons A B C D change card held when > 0) and 1, or
   0 outside a battle, after the trace's last row or without the variable. */
int state_trace_replay_keys(int keys[8]) {
    static int loaded;
    static int (*rows)[8];
    static size_t count;
    if (!loaded) {
        loaded = 1;
        const char *path = getenv("T123_KEYS_FROM");
        FILE *f = path ? fopen(path, "r") : NULL;
        if (!f) return 0;
        static char line[16384];
        int col = -1;
        size_t cap = 0;
        while (fgets(line, sizeof line, f)) {
            if (line[0] == '#') continue;
            char *field[64];
            int n = 0;
            for (char *t = strtok(line, "\t\r\n"); t && n < 64; t = strtok(NULL, "\t\r\n")) field[n++] = t;
            if (col < 0) {
                for (int i = 0; i < n; i++) if (!strcmp(field[i], "p1.keys")) col = i;
                if (col < 0) break;
                continue;
            }
            if (col >= n) continue;
            if (count == cap) { cap = cap ? cap * 2 : 4096; rows = realloc(rows, cap * sizeof *rows); }
            int *k = rows[count++];
            memset(k, 0, sizeof rows[0]);
            sscanf(field[col], "%d,%d,%d,%d,%d,%d,%d,%d", &k[0], &k[1], &k[2], &k[3], &k[4], &k[5], &k[6], &k[7]);
        }
        fclose(f);
        trace("# state trace: %zu rows of keys from %s", count, path);
    }
    if (!rows || !trace_battle || trace_frame >= count) return 0;
    /* a counter is held only while it grows: the game can keep it unchanged after the key
       went up (the card key stays at 3 while B is held, reimu_505corto 3741-3742) */
    for (int i = 0; i < 8; i++) {
        int now = rows[trace_frame][i], before = trace_frame ? rows[trace_frame - 1][i] : 0;
        keys[i] = now && (now > 0 ? now > before || before <= 0 : now < before || before >= 0) ? now : 0;
    }
    return 1;
}

/* T123_OBJ_PROBE: look for the character's list of live objects. An MSVC std::list is
   {head node, size} with nodes {next, prev, value}; its values here must be objects
   whose x (+0xEC) and y (+0xF0) look like stage coordinates. Checks the character
   itself and every object it points to, offsets 0..0x1000. */
#ifdef _WIN32
typedef struct { void *base, *alloc_base; unsigned long alloc_protect; uintptr_t size; unsigned long state, protect, type; } MemInfo;
__declspec(dllimport) uintptr_t __stdcall VirtualQuery(const void *p, MemInfo *m, uintptr_t n);
#endif
/* inside the guest heap and committed: the heap is committed as it grows, and a read
   past that faults (the guest's fault handler sees it before any host check could) */
static int heap_ptr(uint32_t p, uint32_t n) {
    if (p < GUEST_HEAP_BASE || (uint64_t)p + n > (uint64_t)GUEST_HEAP_BASE + GUEST_HEAP_SIZE) return 0; /* no wrap-around */
#ifdef _WIN32
    static uint32_t ok_lo, ok_hi;
    if (p >= ok_lo && (uint64_t)p + n <= ok_hi) return 1;
    MemInfo m;
    if (!VirtualQuery(G(p), &m, sizeof m) || m.state != 0x1000 /* MEM_COMMIT */) return 0;
    uint32_t lo = (uint32_t)((uint8_t *)m.base - (uint8_t *)G(0)), hi = lo + (uint32_t)m.size;
    if (p + n > hi) return 0;
    ok_lo = lo; ok_hi = hi;
#endif
    return 1;
}
static int plausible_obj(uint32_t p) {
    if (!heap_ptr(p, 0x144)) return 0;
    uint32_t vt = rd32(p);
    if (vt < 0x00840000u || vt >= 0x00882000u) return 0; /* a C++ object: vtable in .rdata */
    float x, y;
    memcpy(&x, G(p + 0xEC), 4);
    memcpy(&y, G(p + 0xF0), 4);
    return x == x && y == y && x > -500 && x < 1800 && y > -500 && y < 1500 && (x != 0 || y != 0);
}
/* the same check with a wide range, for the box dumps: rays of the 607 sit at y -600 */
static int plausible_obj_wide(uint32_t p) {
    if (!heap_ptr(p, 0x144)) return 0;
    uint32_t vt = rd32(p);
    if (vt < 0x00840000u || vt >= 0x00882000u) return 0;
    float x, y;
    memcpy(&x, G(p + 0xEC), 4);
    memcpy(&y, G(p + 0xF0), 4);
    return x == x && y == y && x > -5000 && x < 6000 && y > -5000 && y < 6000;
}
/* The character's live objects (bullets and effects it spawned): a std::list at
   [character+0x6F8]+0x5C, nodes {next, prev, object} (found on PC with a probe over
   Reimu's 5B/5C in Practice: up to 9 objects; SokuLib calls +0x6F8 the object list
   manager). Written as action:seq:pose:x:y:vx:vy per object, ';' between them. */
static void write_objects(FILE *out, uint32_t chr) {
    fputc('\t', out);
    uint32_t mgr = rd32(chr + 0x6F8);
    if (!heap_ptr(mgr, 0x64)) return;
    uint32_t head = rd32(mgr + 0x5C), node, n = 0, written = 0;
    if (!heap_ptr(head, 12)) return;
    for (node = rd32(head); node != head && n < 256; node = rd32(node), n++) {
        if (!heap_ptr(node, 12)) return;
        uint32_t o = rd32(node + 8);
        if (!plausible_obj(o)) continue;
        float v[4];
        memcpy(v, G(o + 0xEC), sizeof v);
        fprintf(out, "%s%u:%u:%u:%.6g:%.6g:%.6g:%.6g", written++ ? ";" : "", (unsigned)rd16(o + 0x13C), (unsigned)rd16(o + 0x13E),
                (unsigned)rd16(o + 0x140), v[0], v[1], v[2], v[3]);
    }
}


/* T123_SELOG: every call of the game's sound player (0x43E1E0, playSEWaveBuffer(id), game_checks.c)
   as "# se frame F id N", so the sound ids can be lined up with what happens in the step. */
void state_trace_note_se(uint32_t id) {
    if (trace_out && trace_battle) fprintf(trace_out, "# se frame %llu id %u\n", trace_frame, id);
}

/* T123_SELOG, from the audio layer (media.c DSB_Play): every buffer the game starts, as
   "# play frame F bytes N" with the buffer's length. A sound effect id NNN is the file
   data/se/NNN.cv3 (WAVEFORMATEX, 18 bytes, then a u32 data size and the PCM), so bytes
   identify the id (tools/dat_extract.py unpacks them). */
void state_trace_note_play(unsigned bytes) {
    static int on = -1;
    if (on < 0) on = getenv("T123_SELOG") != NULL;
    if (on && trace_out && trace_battle) fprintf(trace_out, "# play frame %llu bytes %u\n", trace_frame, bytes);
}

/* T123_BOXDUMP="first-last:action" (game_checks.c calls this on entering the battle's
   hit check 0x482820, once per step): for each of P1's objects with that action, its
   runtime attack boxes as "# boxes frame F obj <addr> a:s:p x y n=<+0x1cb> [l,t,r,b@rot]...",
   then P2's hurt boxes "# boxes frame F p2 n=<+0x1cc> [l,t,r,b]...". Boxes found by the
   native session in f_0047a5b0: attacker count +0x1CB (byte), 16-byte boxes at +0x220,
   optional rotation pointers at +0x320; defender count +0x1CC, boxes at +0x1D0. */
void state_trace_boxdump_at(int at);
void state_trace_boxdump(void) { state_trace_boxdump_at(1); }
/* at: 0 before the battle update, 1 at the hit check (lines say "pre" or "hit") */
void state_trace_boxdump_at(int at) {
    static int parsed;
    static unsigned long long first = 1, last = 0, done[2] = {~0ull, ~0ull};
    static unsigned action;
    static int side; /* 0: P1's objects against P2; 1 ("p2:" prefix): P2's against P1 */
    FILE *out = trace_out;
    if (!parsed) {
        parsed = 1;
        const char *e = getenv("T123_BOXDUMP");
        if (e && (e[0] == 'p' || e[0] == 'P') && e[1] == '2' && e[2] == ':') { side = 1; e += 3; }
        else if (e && (e[0] == 'p' || e[0] == 'P') && e[1] == '1' && e[2] == ':') e += 3;
        if (e) sscanf(e, "%llu-%llu:%u", &first, &last, &action);
    }
    if (!out || trace_frame < first || trace_frame > last || done[at] == trace_frame) return;
    done[at] = trace_frame;
    static int sines;
    if (!sines++) { /* the sine table f_004643c0 reads (0x89C020, floats) */
        static const unsigned at[] = {0, 1, 450, 900, 1800, 2700};
        fputs("# sintab 0x89c020", out);
        for (unsigned i = 0; i < 6; i++) {
            uint32_t v = guest_u32(0x89C020u + 4 * at[i]);
            float f;
            memcpy(&f, &v, 4);
            fprintf(out, " [%u]=%08x/%.9g", at[i], v, f);
        }
        fputc(10, out);
    }
    uint32_t mgr = guest_u32(0x008985E4u);
    uint32_t p1 = mgr ? guest_u32(mgr + 0x0C) : 0, p2 = mgr ? guest_u32(mgr + 0x10) : 0;
    if (!heap_ptr(p1, 0x774) || !heap_ptr(p2, 0x774)) return;
    if (side) { uint32_t t = p1; p1 = p2; p2 = t; } /* p1: attacker, p2: defender */
    uint32_t om = rd32(p1 + 0x6F8);
    if (heap_ptr(om, 0x64)) {
        uint32_t head = rd32(om + 0x5C), node, n = 0;
        if (heap_ptr(head, 12))
            for (node = rd32(head); node != head && n < 256 && heap_ptr(node, 12); node = rd32(node), n++) {
                uint32_t o = rd32(node + 8);
                if (!plausible_obj_wide(o) || !heap_ptr(o, 0x360) || (action && rd16(o + 0x13C) != action)) continue; /* action 0: all */
                float x, y;
                memcpy(&x, G(o + 0xEC), 4);
                memcpy(&y, G(o + 0xF0), 4);
                unsigned cnt = rd8(o + 0x1CB);
                fprintf(out, "# boxes frame %llu %s obj %08x %u:%u:%u %.6g %.6g fd=%08x,%08x,%08x 190=%d 194=%u 196=%u n=%u", trace_frame,
                        at ? "hit" : "pre", o, (unsigned)rd16(o + 0x13C),
                        (unsigned)rd16(o + 0x13E), (unsigned)rd16(o + 0x140), x, y, rd32(o + 0x1BC), rd32(o + 0x1C0),
                        rd32(o + 0x1C4), (int)rd32(o + 0x190), (unsigned)rd16(o + 0x194), (unsigned)rd16(o + 0x196), cnt);
                for (unsigned i = 0; i < cnt && i < 16; i++)
                    fprintf(out, " [%d,%d,%d,%d@%08x]", (int)rd32(o + 0x220 + 16 * i), (int)rd32(o + 0x224 + 16 * i),
                            (int)rd32(o + 0x228 + 16 * i), (int)rd32(o + 0x22C + 16 * i), rd32(o + 0x320 + 4 * i));
                /* f_0047c860: with +0x180 set, the object walks a list of victims at
                   +0x178/+0x17C; raw words, and up to 8 words of the list if they look like
                   a heap range (begin, end), else the 4 words of a node */
                uint32_t l0 = rd32(o + 0x178), l1 = rd32(o + 0x17C);
                fprintf(out, " 180=%08x 178=%08x 17c=%08x", rd32(o + 0x180), l0, l1);
                if (heap_ptr(l0, 4) && l1 > l0 && l1 - l0 <= 256 && heap_ptr(l0, l1 - l0)) {
                    fputs(" list=", out);
                    for (uint32_t q = l0; q < l1 && q < l0 + 32; q += 4) fprintf(out, "%s%08x", q > l0 ? "," : "", rd32(q));
                } else if (heap_ptr(l0, 16)) {
                    fputs(" node=", out);
                    for (unsigned w = 0; w < 4; w++) fprintf(out, "%s%08x", w ? "," : "", rd32(l0 + 4 * w));
                }
                fputc('\n', out);
                /* the extra box's source (f_00466440: a non-null +0x1B0 adds one box to the
                   PAT's): "# boxext frame F obj <addr> ec= f0= f4= f8= 100= dir=<+0x104 s8>/<s32>
                   1b0=<ptr> words=<hex>/<int>/<float> x12 rot<i>=<ptr>:<4 x hex/float>" */
                float fv[8];
                memcpy(&fv[0], G(o + 0xEC), 16);
                memcpy(&fv[4], G(o + 0x100), 4);
                memcpy(&fv[5], G(o + 0x108), 8);
                memcpy(&fv[7], G(o + 0x12C), 4);
                fprintf(out, "# boxext frame %llu %s obj %08x ec=%.9g f0=%.9g f4=%.9g f8=%.9g 100=%.9g 108=%.9g 10c=%.9g 12c=%.9g"
                        " dir=%d/%d 1b0=%08x", trace_frame, at ? "hit" : "pre", o, fv[0], fv[1], fv[2], fv[3], fv[4], fv[5], fv[6], fv[7],
                        (int)(int8_t)rd8(o + 0x104), (int)rd32(o + 0x104), rd32(o + 0x1B0));
                /* raw words that may hold the object's own counters and links: +0x1A0..+0x1AC
                   and +0x700..+0x77C (if the object is that large) */
                fputs(" r1a0=", out);
                for (unsigned w = 0; w < 4; w++) fprintf(out, "%s%08x", w ? "," : "", rd32(o + 0x1A0 + 4 * w));
                if (heap_ptr(o, 0x780)) {
                    fputs(" r700=", out);
                    for (unsigned w = 0; w < 32; w++) fprintf(out, "%s%08x", w ? "," : "", rd32(o + 0x700 + 4 * w));
                }
                uint32_t ext = rd32(o + 0x1B0);
                if (heap_ptr(ext, 0x30) || (ext >= 0x401000u && ext < 0x900000u)) {
                    fputs(" words=", out);
                    for (unsigned w = 0; w < 12; w++) {
                        uint32_t v = rd32(ext + 4 * w);
                        float f;
                        memcpy(&f, &v, 4);
                        fprintf(out, "%s%08x/%d/%.9g", w ? "," : "", v, (int)v, f);
                    }
                }
                for (unsigned i = 0; i < cnt && i < 16; i++) {
                    uint32_t r = rd32(o + 0x320 + 4 * i);
                    fprintf(out, " rot%u=%08x", i, r);
                    if (heap_ptr(r, 16) || (r >= 0x401000u && r < 0x900000u))
                        for (unsigned w = 0; w < 4; w++) {
                            uint32_t v = rd32(r + 4 * w);
                            float f;
                            memcpy(&f, &v, 4);
                            fprintf(out, "%c%08x/%d/%.9g", w ? ',' : ':', v, (int)v, f);
                        }
                }
                fputc('\n', out);
            }
    }
    unsigned cnt = rd8(p2 + 0x1CC);
    fprintf(out, "# boxes frame %llu %s n=%u 4be=%d 196=%u", trace_frame, side ? "p1" : "p2", cnt, (int)(int16_t)rd16(p2 + 0x4BE),
            (unsigned)rd16(p2 + 0x196));
    for (unsigned i = 0; i < cnt && i < 16; i++)
        fprintf(out, " [%d,%d,%d,%d]", (int)rd32(p2 + 0x1D0 + 16 * i), (int)rd32(p2 + 0x1D4 + 16 * i),
                (int)rd32(p2 + 0x1D8 + 16 * i), (int)rd32(p2 + 0x1DC + 16 * i));
    /* the defender's pose, position and the rotation of each hurt box (SokuLib:
       hurtBoxesRotation[5] at +0x334, RotationBox* each), plus the floats +0x100..+0x13C
       where the render angle and scale live */
    float px, py;
    memcpy(&px, G(p2 + 0xEC), 4);
    memcpy(&py, G(p2 + 0xF0), 4);
    fprintf(out, " pos=%.6g,%.6g act=%u:%u:%u dir=%d", px, py, (unsigned)rd16(p2 + 0x13C), (unsigned)rd16(p2 + 0x13E),
            (unsigned)rd16(p2 + 0x140), (int)(int8_t)rd8(p2 + 0x104));
    for (unsigned i = 0; i < cnt && i < 5; i++) {
        uint32_t r = rd32(p2 + 0x334 + 4 * i);
        fprintf(out, " hrot%u=%08x", i, r);
        if (heap_ptr(r, 16) || (r >= 0x401000u && r < 0x900000u))
            fprintf(out, ":%d,%d,%d,%d", (int)rd32(r), (int)rd32(r + 4), (int)rd32(r + 8), (int)rd32(r + 12));
    }
    fputs(" f100=", out);
    for (unsigned w = 0; w < 16; w++) {
        float f;
        memcpy(&f, G(p2 + 0x100 + 4 * w), 4);
        fprintf(out, "%s%.6g", w ? "," : "", f);
    }
    fputc('\n', out);
}

/* The character's cards, as g=<card gauge>;h=<hand ids, oldest first>;d=<cards left in
   the deck>. Found on PC replaying Meiling vs Yuyuko: +0x5E4 the gauge (0..500, back to 0
   when a card is drawn), +0x5C0 the deck (20 down to 15), the low byte of +0x5E6 the hand
   count, and the hand a std::deque at +0x5EC {map, mapsize, off, size} with one element
   per block, each starting with u16 id and u16 cost (Meiling: 202 cost 3, 103, 101). */
static void write_cards(FILE *out, uint32_t chr) {
    fprintf(out, "	g=%u;h=", (unsigned)rd16(chr + 0x5E4));
    uint32_t map = rd32(chr + 0x5EC), mapsize = rd32(chr + 0x5F0), off = rd32(chr + 0x5F4), size = rd32(chr + 0x5F8);
    if (size && size <= 32 && mapsize && mapsize < 256 && heap_ptr(map, mapsize * 4))
        for (uint32_t i = 0; i < size; i++) {
            uint32_t blk = rd32(map + 4 * ((off + i) % mapsize));
            fprintf(out, "%s%u", i ? "," : "", heap_ptr(blk, 4) ? (unsigned)rd16(blk) : 65535u);
        }
    fprintf(out, ";d=%u", (unsigned)rd16(chr + 0x5C0));
}

/* The deck queue, as a comment line whenever it changes: "# deck pN frame F mt=I n=S:
   ids". Assumed to follow the hand's layout one deque earlier: map +0x5B4, mapsize +0x5B8,
   off +0x5BC, size +0x5C0 (the deck count), u16 elements, 8 per block (MSVC _DEQUESIZ).
   I is the Mersenne Twister index at 0x896B20. */
static void write_deck(FILE *out, int pl, uint32_t chr) {
    static uint32_t last_hash[2] = {1, 1};
    char buf[512];
    int len = 0;
    uint32_t map = rd32(chr + 0x5B4), mapsize = rd32(chr + 0x5B8), off = rd32(chr + 0x5BC), size = rd32(chr + 0x5C0);
    uint32_t h = 2166136261u ^ size;
    if (size <= 64 && mapsize && mapsize < 256 && heap_ptr(map, mapsize * 4))
        for (uint32_t i = 0; i < size && len < 480; i++) {
            uint32_t blk = rd32(map + 4 * (((off + i) / 8) % mapsize));
            unsigned id = heap_ptr(blk, 16) ? (unsigned)rd16(blk + 2 * ((off + i) % 8)) : 65535u;
            h = (h ^ id) * 16777619u;
            len += snprintf(buf + len, sizeof buf - len, "%s%u", i ? "," : "", id);
        }
    buf[len] = 0;
    if (h == last_hash[pl]) return;
    last_hash[pl] = h;
    fprintf(out, "# deck p%d frame %llu mt=%u n=%u: %s\n", pl + 1, trace_frame, guest_u32(0x00896B20u), size, buf);
}

#ifdef T123_WATCH
/* build_host.py --watch, T123_WATCH="first-last:off+len,off+len": during the updates
   of trace steps first..last, report every store into P2's character at those offsets
   (hex) as "# watch frame F pc=<host address> P2+<off> size=<n> v=<hex> f=<float>".
   tools map pc back to the guest instruction (addr2line, then the L_ label above). */
uint32_t guest_watch_lo[2], guest_watch_n[2];
static uint32_t watch_obj;
static uint32_t watch_abs;
static int watch_side = 1; /* 0: P1, 1: P2 (default; "p1:" prefix) */
void guest_watch_at(uint32_t a, unsigned size, uint32_t v, const void *pc) {
    static int anchored;
    float f;
    memcpy(&f, &v, 4);
    if (!trace_out) return;
    if (!anchored++) /* ASLR: tools subtract this from pc and add the symbol's address */
        fprintf(trace_out, "# watch anchor guest_watch_at=%p\n", (void *)guest_watch_at);
    fprintf(trace_out, "# watch frame %llu pc=%p %c%d+%x size=%u v=%08x f=%.9g", trace_frame, pc, watch_abs ? 'A' : 'P', watch_abs ? 0 : watch_side + 1,
            a - watch_obj, size, v, size == 4 ? f : 0.0f);
    /* the guest's callers: stack words from esp that point just after a call in .text
       (e8 rel32, or ff /2 with a 2, 3 or 6 byte encoding); the first ones can be stale */
    if (game_cpu) {
        fprintf(trace_out, " regs=%08x,%08x,%08x,%08x,%08x,%08x,%08x calls=", game_cpu->eax.d, game_cpu->ecx.d, game_cpu->edx.d, game_cpu->ebx.d, game_cpu->ebp.d, game_cpu->esi.d, game_cpu->edi.d);
        unsigned found = 0;
        for (uint32_t sp = game_cpu->esp.d, n = 0; n < 512 && found < 8; sp += 4, n++) {
            if (sp < GUEST_STACK_BASE || sp + 4 > GUEST_WINDOW) break;
            uint32_t r = rd32(sp);
            if (r < 0x401006u || r >= 0x858000u) continue;
            if (rd8(r - 5) == 0xE8 || (rd8(r - 2) == 0xFF && (rd8(r - 1) & 0x38) == 0x10) ||
                (rd8(r - 3) == 0xFF && (rd8(r - 2) & 0x38) == 0x10) ||
                (rd8(r - 6) == 0xFF && (rd8(r - 5) & 0x38) == 0x10))
                fprintf(trace_out, "%s%08x", found++ ? "," : "", r);
        }
    }
    /* a character being watched: its state at the moment of the store (action, sequence,
       pose, pose frame +0x142, +0x100/+0x10c/+0x12c, hurt box rotations +0x334[0..2]) */
    if (!watch_abs && heap_ptr(watch_obj, 0x350)) {
        uint32_t o = watch_obj;
        float f100, f10c, f12c;
        memcpy(&f100, G(o + 0x100), 4);
        memcpy(&f10c, G(o + 0x10C), 4);
        memcpy(&f12c, G(o + 0x12C), 4);
        fprintf(trace_out, " state=%u:%u:%u:%u 100=%.6g 10c=%.6g 12c=%.6g", (unsigned)rd16(o + 0x13C), (unsigned)rd16(o + 0x13E),
                (unsigned)rd16(o + 0x140), (unsigned)rd16(o + 0x142), f100, f10c, f12c);
        for (unsigned i = 0; i < 3; i++) {
            uint32_t r = rd32(o + 0x334 + 4 * i);
            if (heap_ptr(r, 16))
                fprintf(trace_out, " hrot%u=%d,%d,%d,%d", i, (int)rd32(r), (int)rd32(r + 4), (int)rd32(r + 8), (int)rd32(r + 12));
        }
    }
    fputc('\n', trace_out);
}
__attribute__((noinline)) void guest_watch_hit(uint32_t a, unsigned size, uint32_t v) {
    guest_watch_at(a, size, v, __builtin_return_address(0));
}
static void watch_arm(uint32_t p1, uint32_t p2) {
    static int parsed;
    static unsigned long long first = 1, last = 0;
    static uint32_t off[2], len[2];
    if (!parsed) {
        parsed = 1;
        const char *e = getenv("T123_WATCH");
        if (e && (e[0] == 'p' || e[0] == 'P') && (e[1] == '1' || e[1] == '2') && e[2] == ':') { watch_side = e[1] - '1'; e += 3; }
        else if (e && e[0] == 'a') { /* "a<hex address>:" any guest object (stable across replays) */
            char *end;
            watch_abs = (uint32_t)strtoul(e + 1, &end, 16);
            e = *end == ':' ? end + 1 : end;
        }
        if (e) sscanf(e, "%llu-%llu:%x+%x,%x+%x", &first, &last, &off[0], &len[0], &off[1], &len[1]);
    }
    int on = trace_frame >= first && trace_frame <= last;
    watch_obj = watch_abs ? watch_abs : watch_side ? p2 : p1;
    for (int i = 0; i < 2; i++) {
        guest_watch_lo[i] = watch_obj + off[i];
        guest_watch_n[i] = on ? len[i] : 0;
    }
}
#endif

/* Before a battle's first update: the game's Mersenne Twister (state 0x89B660, 624
   words; index 0x896B20) as "# mt0 <index> <624 hex words>", so a replay can start from
   it. With T123_KEYS_FROM, the reverse: that file's mt0 line and frame-0 "# deck" lines
   are written back (the menus' timing moves the generator, and with it the shuffle). */
static char *replay_mt0, *replay_deck[2];
static void replay_load_header(void) {
    static int done;
    if (done++) return;
    const char *path = getenv("T123_KEYS_FROM");
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return;
    static char line[16384];
    while (fgets(line, sizeof line, f)) {
        if (line[0] != '#') { if (strncmp(line, "frame", 5)) break; continue; }
        if (!strncmp(line, "# mt0 ", 6) && !replay_mt0) replay_mt0 = strdup(line + 6);
        for (int pl = 0; pl < 2; pl++) {
            char want[32];
            snprintf(want, sizeof want, "# deck p%d frame 0 ", pl + 1);
            if (!strncmp(line, want, strlen(want)) && !replay_deck[pl] && strchr(line, ':'))
                replay_deck[pl] = strdup(strchr(line, ':') + 1);
        }
    }
    fclose(f);
}
void state_trace_before(uint32_t mgr) {
    FILE *out = trace_out;
    if (out && getenv("T123_BOXDUMP") && mgr == guest_u32(0x008985E4u)) state_trace_boxdump_at(0);
    /* T123_GRAZESCAN=1: before each step's update, every object of either player whose collision
       type (+0x190, SokuLib CollisionType) is 6 = GRAZED, i.e. the previous hit check marked it as
       grazed by the other character, and each character's grazeTimer (+0x522, short; from the layout
       of SokuLib Player.hpp: weatherId is +0x52C) and projectileInvulTimer (+0x520). */
    if (out && getenv("T123_GRAZESCAN") && mgr == guest_u32(0x008985E4u)) {
        for (int pl = 0; pl < 2; pl++) {
            uint32_t ch = guest_u32(mgr + 0x0C + 4 * pl), om = heap_ptr(ch, 0x700) ? rd32(ch + 0x6F8) : 0;
            if (!heap_ptr(om, 0x64)) continue;
            uint32_t head = rd32(om + 0x5C), node, n = 0;
            if (!heap_ptr(head, 12)) continue;
            for (node = rd32(head); node != head && n < 512 && heap_ptr(node, 12); node = rd32(node), n++) {
                uint32_t o = rd32(node + 8);
                if (!plausible_obj_wide(o) || !heap_ptr(o, 0x3A0) || rd32(o + 0x190) != 6) continue;
                float x, y;
                memcpy(&x, G(o + 0xEC), 4);
                memcpy(&y, G(o + 0xF0), 4);
                uint32_t oth = guest_u32(mgr + 0x0C + 4 * (1 - pl));
                fprintf(out, "# graze frame %llu owner p%d obj %08x %u:%u:%u pos %.6g,%.6g 194=%u other: act=%u:%u:%u grazeTimer=%d projInvul=%d spirit=%d gauge=%u\n",
                        trace_frame, pl + 1, o, (unsigned)rd16(o + 0x13C), (unsigned)rd16(o + 0x13E), (unsigned)rd16(o + 0x140), x, y,
                        (unsigned)rd8(o + 0x194), (unsigned)rd16(oth + 0x13C), (unsigned)rd16(oth + 0x13E), (unsigned)rd16(oth + 0x140),
                        (int)(int16_t)rd16(oth + 0x522), (int)(int16_t)rd16(oth + 0x520), (int)(int16_t)rd16(oth + 0x49E),
                        (unsigned)rd16(oth + 0x5E4));
            }
        }
    }
    /* T123_NEWOBJ=1: the objects (either player's list) that were not there at the start of the
       previous step: "# newobj frame F owner pN obj <addr> a:s:p x y (rel dx,dy to the character)" */
    if (out && getenv("T123_NEWOBJ") && mgr == guest_u32(0x008985E4u)) {
        static uint32_t seen[2][1024];
        static unsigned seen_n[2];
        for (int pl = 0; pl < 2; pl++) {
            uint32_t ch = guest_u32(mgr + 0x0C + 4 * pl), om = heap_ptr(ch, 0x700) ? rd32(ch + 0x6F8) : 0;
            if (!heap_ptr(om, 0x64)) continue;
            uint32_t head = rd32(om + 0x5C), node, n = 0, cur[1024], cn = 0;
            if (!heap_ptr(head, 12)) continue;
            for (node = rd32(head); node != head && n < 1000 && heap_ptr(node, 12); node = rd32(node), n++) {
                uint32_t o = rd32(node + 8);
                if (!plausible_obj_wide(o) || !heap_ptr(o, 0x3A0)) continue;
                cur[cn++] = o;
                unsigned k = 0;
                while (k < seen_n[pl] && seen[pl][k] != o) k++;
                if (k < seen_n[pl] || trace_frame == 0) continue;
                float x, y, cx, cy;
                memcpy(&x, G(o + 0xEC), 4); memcpy(&y, G(o + 0xF0), 4);
                memcpy(&cx, G(ch + 0xEC), 4); memcpy(&cy, G(ch + 0xF0), 4);
                fprintf(out, "# newobj frame %llu owner p%d obj %08x %u:%u:%u pos %.6g,%.6g rel %.6g,%.6g dir=%d\n", trace_frame, pl + 1, o,
                        (unsigned)rd16(o + 0x13C), (unsigned)rd16(o + 0x13E), (unsigned)rd16(o + 0x140), x, y, x - cx, y - cy,
                        (int)(int8_t)rd8(o + 0x104));
            }
            memcpy(seen[pl], cur, cn * sizeof cur[0]);
            seen_n[pl] = cn;
        }
    }
    /* T123_VTDUMP="F1,F2,...": at those steps, each character's vtable (first 64 entries) and, for every
       object of either player, its vtable and action ("# vt frame F ..."), to find a character's
       per-object update functions. */
    {
        static const char *vtenv;
        static int vtinit;
        if (!vtinit) { vtinit = 1; vtenv = getenv("T123_VTDUMP"); }
        if (out && vtenv && mgr == guest_u32(0x008985E4u)) {
            for (const char *q = vtenv; *q;) {
                char *end;
                unsigned long long f = strtoull(q, &end, 10);
                if (end == q) break;
                if (f == trace_frame)
                    for (int pl = 0; pl < 2; pl++) {
                        uint32_t ch = guest_u32(mgr + 0x0C + 4 * pl), vt = heap_ptr(ch, 0x700) ? rd32(ch) : 0;
                        fprintf(out, "# vt frame %llu char p%d vtable %08x entries", trace_frame, pl + 1, vt);
                        for (unsigned i = 0; i < 64 && vt; i++) fprintf(out, " %08x", rd32(vt + 4 * i));
                        fputc(10, out);
                        uint32_t om = heap_ptr(ch, 0x700) ? rd32(ch + 0x6F8) : 0;
                        if (!heap_ptr(om, 0x64)) continue;
                        uint32_t head = rd32(om + 0x5C), node, n = 0;
                        if (!heap_ptr(head, 12)) continue;
                        for (node = rd32(head); node != head && n < 512 && heap_ptr(node, 12); node = rd32(node), n++) {
                            uint32_t o = rd32(node + 8);
                            if (!plausible_obj_wide(o)) continue;
                            fprintf(out, "# vt frame %llu obj p%d %08x act=%u vtable %08x\n", trace_frame, pl + 1, o, (unsigned)rd16(o + 0x13C), rd32(o));
                        }
                    }
                q = *end == ',' ? end + 1 : end;
            }
        }
    }
    /* T123_SNAP="F1,F2,...": before the update of those steps, the first 0x900 bytes of
       both characters in hex ("# snap frame F p1|p2 <hex>"), to diff whole states */
    const char *snap = getenv("T123_SNAP");
    if (out && snap && mgr == guest_u32(0x008985E4u)) {
        for (const char *p = snap; *p;) {
            char *end;
            unsigned long long f = strtoull(p, &end, 10);
            if (end == p) break;
            if (f == trace_frame)
                for (int pl = 0; pl < 2; pl++) {
                    uint32_t ch = guest_u32(mgr + 0x0C + 4 * pl);
                    if (!heap_ptr(ch, 0x900)) continue;
                    fprintf(out, "# snap frame %llu p%d ", trace_frame, pl + 1);
                    for (unsigned i = 0; i < 0x900; i++) fprintf(out, "%02x", rd8(ch + i));
                    fputc('\n', out);
                }
            p = *end == ',' ? end + 1 : end;
        }
    }
    if (!out || trace_frame || mgr != guest_u32(0x008985E4u)) return;
    replay_load_header();
    if (getenv("T123_KEYS_FROM")) {
        if (replay_mt0) {
            char *p = replay_mt0;
            wr32(0x896B20u, (uint32_t)strtoul(p, &p, 10));
            for (unsigned i = 0; i < 624; i++) wr32(0x89B660u + 4 * i, (uint32_t)strtoul(p, &p, 16));
        }
        uint32_t ch[2] = {guest_u32(mgr + 0x0C), guest_u32(mgr + 0x10)};
        for (int pl = 0; pl < 2; pl++) {
            uint32_t chr = ch[pl];
            if (!replay_deck[pl] || chr < GUEST_STACK_BASE) continue;
            uint32_t map = rd32(chr + 0x5B4), mapsize = rd32(chr + 0x5B8), off = rd32(chr + 0x5BC), size = rd32(chr + 0x5C0);
            char *p = replay_deck[pl];
            for (uint32_t i = 0; i < size && mapsize && heap_ptr(map, mapsize * 4); i++) {
                uint32_t blk = rd32(map + 4 * (((off + i) / 8) % mapsize));
                unsigned long id = strtoul(p, &p, 10);
                if (*p == ',') p++;
                if (heap_ptr(blk, 16)) wr16(blk + 2 * ((off + i) % 8), (uint16_t)id);
            }
        }
        fprintf(out, "# replay: mt0 %s, decks %s/%s restored\n", replay_mt0 ? "yes" : "no",
                replay_deck[0] ? "p1" : "-", replay_deck[1] ? "p2" : "-");
    }
    fprintf(out, "# mt0 %u", guest_u32(0x896B20u));
    for (unsigned i = 0; i < 624; i++) fprintf(out, " %08x", guest_u32(0x89B660u + 4 * i));
    fputc('\n', out);
}

/* from the battle manager's update (game_checks.c), after it ran */
void state_trace_sample(uint32_t mgr) {
    FILE *out = trace_out;
    if (!out || mgr != guest_u32(0x008985E4u)) return;
    uint32_t ch[2] = {guest_u32(mgr + 0x0C), guest_u32(mgr + 0x10)};
    if (!ch[0] || !ch[1] || ch[0] < GUEST_STACK_BASE || ch[1] < GUEST_STACK_BASE || ch[0] + 0x774 > GUEST_WINDOW ||
        ch[1] + 0x774 > GUEST_WINDOW)
        return;
    write_deck(out, 0, ch[0]);
    write_deck(out, 1, ch[1]);
    fprintf(out, "%llu", trace_frame++);
    for (int pl = 0; pl < 2; pl++) {
        uint32_t o = ch[pl];
        float v[4];
        memcpy(v, G(o + 0xEC), sizeof v);
        fprintf(out, "\t%.6g\t%.6g\t%.6g\t%.6g\t%u\t%u\t%u\t%d\t%d", v[0], v[1], v[2], v[3], (unsigned)rd16(o + 0x13C),
                (unsigned)rd16(o + 0x13E), (unsigned)rd16(o + 0x140), (int)(int16_t)rd16(o + 0x184),
                (int)(int16_t)rd16(o + 0x49E));
        /* +0x754: the input the character read this step (SokuLib KeyInput: horizontal,
           vertical, A, B, C, D, card change, spell card; held-frame counters) */
        for (unsigned k = 0; k < 8; k++)
            fprintf(out, "%c%d", k ? ',' : '\t', (int)rd32(o + 0x754 + 4 * k));
        write_objects(out, o);
        write_cards(out, o);
    }
    /* weather column, "<0x8971C0>/<0x8971C4>/<low u16 of 0x8971CC>/<high u16>;<p1 +0x52C>;<p2 +0x52C>":
       SokuLib names 0x8971C0 the active weather and 0x8971C4 the displayed one (deck_vs:
       21 = none, 12 shown from step 182, 15 active around 1091); 0x8971CC's low half counts
       each step. The lying-down handler 0x4852A0 compares +0x52C with 0xF. */
    uint32_t wc = guest_u32(0x8971CCu);
    fprintf(out, "\t%d/%d/%u/%u;%d;%d", (int)guest_u32(0x8971C0u), (int)guest_u32(0x8971C4u), wc & 0xFFFFu, wc >> 16,
            (int)guest_u32(ch[0] + 0x52C), (int)guest_u32(ch[1] + 0x52C));
    fputc('\n', out);
    if (trace_frame % 600 == 0) fflush(out);
#ifdef T123_WATCH
    watch_arm(ch[0], ch[1]); /* for the next update, step trace_frame */
#endif
}
#undef frame

API(WaitForSingleObject) {
    uint32_t h = ARG(c, 0), ms = ARG(c, 1), r = 0;
    Event *e = handle_get(h, H_EVENT);
    Thread *t = handle_get(h, H_THREAD);
    uint64_t t0 = platform_ticks_us();
    if (e) r = event_wait(e, ms);
    else if (t) {
        r = event_wait(&t->done, ms);
        if (!r) event_set(&t->done); /* a finished thread stays signaled */
    }
    uint64_t dur = platform_ticks_us() - t0;
    host_wait_us += dur;
    host_wait_calls++;
    if (c == game_cpu && e && ms == 0xFFFFFFFFu)
        state_trace_step(); /* the frame wait: once per logic step */
    if (c == game_cpu && vprof_active()) { /* long steps: what ran between two waits */
        static uint64_t last_end, window_at;
        static unsigned dumped;
        char draws[320];
        render_draw_stats(draws, sizeof draws, 1); /* drawing done in this step, then reset */
        if (t0 >= window_at) { /* one ordinary step every 10 s, for comparison */
            window_at = t0 + 10000000; dumped = 0;
            trace("# step (reference): %llu us of work, drew %s",
                  (unsigned long long)(last_end ? t0 - last_end : 0), draws);
        }
        if (last_end && t0 - last_end > 20000 && dumped < 25) {
            dumped++;
            vprof_window(last_end, t0, t0 - last_end);
            trace("#   that step drew %s", draws);
        }
        /* after the trace writes: their SD card time is the profiler's, not the game's
           (v19 charged ~12 ms of it to the next step, which chained long steps) */
        last_end = platform_ticks_us();
    }
    if (c == game_cpu && vprof_active()) { /* the game thread's waits, by kind */
        static struct { uint32_t h, ms, r; uint64_t n, sum, max; } w[8];
        static uint64_t at;
        unsigned i = 0;
        while (i < 7 && w[i].n && !(w[i].h == h && w[i].ms == ms && w[i].r == r)) i++;
        w[i].h = h; w[i].ms = ms; w[i].r = r; w[i].n++; w[i].sum += dur;
        if (dur > w[i].max) w[i].max = dur;
        uint64_t now = t0 + dur;
        if (!at) at = now + 10000000;
        if (now >= at) {
            at = now + 10000000;
            for (unsigned k = 0; k < 8; k++)
                if (w[k].n)
                    trace("# game waits: handle %08x (%s) ms %d -> %s: %llu, %llu us avg, worst %llu us", w[k].h,
                          handle_get(w[k].h, H_EVENT) ? "event" : handle_get(w[k].h, H_THREAD) ? "thread" : "other",
                          (int)w[k].ms, w[k].r ? "timeout" : "signaled", (unsigned long long)w[k].n,
                          (unsigned long long)(w[k].sum / w[k].n), (unsigned long long)w[k].max);
            memset(w, 0, sizeof w);
        }
    }
    ret_stdcall(c, r, 2);
}
API(CreateMutexA) {
    trace("CreateMutexA(%s)", ARG(c, 2) ? STR(ARG(c, 2)) : "NULL");
    last_error = 0;
    ret_stdcall(c, handle_new(H_MUTEX, NULL, 0), 3);
}

/* -- threads ------------------------------------------------------------------------- */
#ifdef __vita__
/* The game raises its music streaming threads to TIME_CRITICAL (15) and drops the
   loaders to IDLE (-15). The Vita scheduler is strictly by priority, so ignoring that
   let the loading threads starve the music refill, and the looping stream buffer
   replayed stale chunks (robotic first music). Lower Vita numbers run first. */
static int host_file_exists(const char *name) {
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", host_data_dir, name);
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static void apply_priority(Thread *t) {
    int win = t->priority, delta = win >= 15 ? -40 : win <= -15 ? 24 : -4 * win;
    int p = 160 + delta; /* 160: the user default (SCE_KERNEL_DEFAULT_PRIORITY_USER) */
    /* The frame clock (0x4192a0) is TIME_CRITICAL like the music threads, and at the same
       Vita priority a music decode kept it off the CPU: its 16/17 ms waits ended up to
       13 ms late (v15 trace), the game thread then waited 17-26 ms for a tick and steps
       were lost. It now runs above them (the audio output stays at 96). */
    if (t->start == 0x004192a0u && !host_file_exists("oldclock.txt")) p = 100;
    p = p < 64 ? 64 : p > 191 ? 191 : p;
    /* 120 came back 0x80028021 (illegal priority) on hardware: the application's
       range is narrower than 64..191, so step towards the default until one is taken */
    int r;
    while ((r = sceKernelChangeThreadPriority(t->uid, p)) == (int)0x80028021 && p != 160)
        p += p < 160 ? 4 : -4;
    trace("# thread %u: Win32 priority %d -> Vita %d (%08x)", t->index, win, p, (unsigned)r);
}
#endif

static void *thread_main(void *arg) {
    Thread *t = arg;
    Cpu *c = &t->cpu;
#ifdef __vita__
    pthread_mutex_lock(&table_lock);
    t->uid = sceKernelGetThreadId();
    if (t->priority) apply_priority(t);
    pthread_mutex_unlock(&table_lock);
    /* The on-Vita profile (v9) showed the game thread (0x4083d0, logic + drawing) idle
       30-50 % of a fight in its frame wait, yet with 25-34 ms steps: it was being delayed,
       not overloaded. It gets user core 1 to itself; every other guest thread runs on
       cores 0 and 2. Measured in v10: no better, so it is now opt-in with cores.txt. */
    {
        static int off = -1;
        if (off < 0) {
            FILE *f = fopen("ux0:data/touhou123vita/cores.txt", "rb");
            off = f == NULL;
            if (f) fclose(f);
        }
        if (!off) {
            int game = t->start == 0x004083d0u;
            int mask = game ? 0x20000 : 0x10000 | 0x40000; /* SCE_KERNEL_CPU_MASK_USER_1 / _0|_2 */
            int r = sceKernelChangeThreadCpuAffinityMask(t->uid, mask);
            trace("# thread %u (start %08x): cores %s (%08x)", t->index, t->start, game ? "1" : "0+2", (unsigned)r);
        }
    }
#else
    profile_register_thread(0x1004 + 4 * t->index);
#endif
    memset(c, 0, sizeof *c);
    x87_reset(c);
    x87_set_cw(c, 0x027F);
    c->fs_base = t->tib;
    vprof_register(c, t->start);
    wake_tag = t->start;
    if (t->start == 0x004083d0u) { game_cpu = c; vprof_set_game(c); }
    uint32_t stack = THREAD_STACK_BASE + t->index * THREAD_STACK_SIZE;
    c->esp.d = stack + THREAD_STACK_SIZE - 16;
    jmp_buf trap;
    guest_fault_trap = &trap;
    if (setjmp(trap) == 0) {
        uint32_t param = t->param;
        t->exit_code = guest_invoke(c, t->start, 1, &param);
        trace("# thread %u (start %08x) returned %u", t->index, t->start, t->exit_code);
    } else {
        trace("# thread %u (start %08x): %s", t->index, t->start, guest_fault_text);
        t->exit_code = 0xFA17;
    }
    event_set(&t->done);
    pthread_mutex_lock(&table_lock);
    threads[t->index] = NULL; /* the slot (stack, TIB) can be reused */
    pthread_mutex_unlock(&table_lock);
    return NULL;
}

API(CreateThread) {
    uint32_t start = ARG(c, 2), param = ARG(c, 3), flags = ARG(c, 4);
    pthread_mutex_lock(&table_lock);
    unsigned index = 1;
    while (index < MAX_THREADS && threads[index]) index++;
    Thread *t = index < MAX_THREADS && !(flags & 4) ? calloc(1, sizeof *t) : NULL;
    if (t) threads[index] = t;
    pthread_mutex_unlock(&table_lock);
    if (index == MAX_THREADS || (flags & 4 /* CREATE_SUSPENDED */)) {
        trace("CreateThread(start=%08x, flags=%08x): not supported", start, flags);
        ret_stdcall(c, 0, 6);
        return;
    }
    event_init(&t->done, 1, 0);
    t->start = start;
    t->param = param;
    t->index = index;
    t->tib = THREAD_TIB_BASE + (index - 1) * 0x1000u;
    uint32_t stack = THREAD_STACK_BASE + index * THREAD_STACK_SIZE;
    guest_map(stack, THREAD_STACK_SIZE);
    guest_map(t->tib, 0x1000);
    memset(G(t->tib), 0, 0x1000);
    wr32(t->tib + 0x00, 0xFFFFFFFFu);
    wr32(t->tib + 0x04, stack + THREAD_STACK_SIZE);
    wr32(t->tib + 0x08, stack);
    wr32(t->tib + 0x18, t->tib);
    wr32(t->tib + 0x20, 0x1000);
    wr32(t->tib + 0x24, 0x1004 + 4 * index);
    wr32(t->tib + 0x2C, t->tib + 0xE10);
    wr32(t->tib + 0x30, GUEST_PEB);
    uint32_t h = handle_new(H_THREAD, t, 0);
    if (ARG(c, 5))
        wr32(ARG(c, 5), 0x1004 + 4 * index);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
#ifdef __vita__
    /* host stack for nested guest calls; 2 MiB each left too little for the 11th thread
       after vitaGL took its pools (EAGAIN on hardware) */
    pthread_attr_setstacksize(&attr, 1u << 20);
#else
    pthread_attr_setstacksize(&attr, 8u << 20);
#endif
    /* nobody joins a guest thread (waits use t->done): a joinable one kept its 1 MiB
       stack after returning, and the loading threads of each fight used up the Vita's
       memory until CreateThread failed (black screen after a few fights) */
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int err = pthread_create(&t->host, &attr, thread_main, t);
    pthread_attr_destroy(&attr);
    if (err) {
        trace("CreateThread(start=%08x): pthread_create failed (%d)", start, err);
        pthread_mutex_lock(&table_lock);
        threads[index] = NULL;
        pthread_mutex_unlock(&table_lock);
        ret_stdcall(c, 0, 6);
        return;
    }
    trace("CreateThread(start=%08x, param=%08x) = %08x (guest thread %u)", start, param, h, index);
    ret_stdcall(c, h, 6);
}
API(GetExitCodeThread) {
    Thread *t = handle_get(ARG(c, 0), H_THREAD);
    uint32_t code = 259; /* STILL_ACTIVE */
    if (t && event_wait(&t->done, 0) == 0) { code = t->exit_code; event_set(&t->done); }
    wr32(ARG(c, 1), code);
    ret_stdcall(c, t != NULL, 2);
}
API(SetThreadPriority) {
    trace("SetThreadPriority(%08x, %d) from thread %08x", ARG(c, 0), (int32_t)ARG(c, 1), rd32(c->fs_base + 0x24));
#ifdef __vita__
    Thread *t = handle_get(ARG(c, 0), H_THREAD);
    if (t) {
        pthread_mutex_lock(&table_lock);
        t->priority = (int32_t)ARG(c, 1);
        if (t->uid) apply_priority(t);
        pthread_mutex_unlock(&table_lock);
    }
#endif
    ret_stdcall(c, 1, 2);
}
API(GetCurrentThreadId) { ret_stdcall(c, rd32(c->fs_base + 0x24), 0); }
API(Sleep) {
    uint64_t t0 = platform_ticks_us();
    platform_sleep_ms(ARG(c, 0));
    host_sleep_us += platform_ticks_us() - t0;
    ret_stdcall(c, 0, 1);
}

#define E(name) {#name, name}
const ApiEntry win32_threads[] = {
    E(InitializeCriticalSection), E(InitializeCriticalSectionAndSpinCount), E(DeleteCriticalSection),
    E(EnterCriticalSection), E(LeaveCriticalSection), E(TryEnterCriticalSection),
    E(CreateEventA), E(SetEvent), E(WaitForSingleObject), E(CreateMutexA),
    E(CreateThread), E(GetExitCodeThread), E(SetThreadPriority), E(GetCurrentThreadId), E(Sleep),
    {NULL, NULL},
};

/* T123_LISTDUMP="first-last" (game_checks.c, entry of 0x482820, before the hit check
   0x47D0D0): the battle manager's per-player lists, as read by the native session in
   f_0047ce20: for player i, "victims" std::list at mgr + 12i + 0x44 (head [mgr+12i+0x48])
   and "attackers" at mgr + 12i + 0x5C (head [mgr+12i+0x60]); node {next, prev, object}.
   One line per element: "# list frame F p<i> vic|atk <obj> a:s:p x y 1ac= fl4c= 180= 1cb= 1cc= def[..] atk[..] (P1|P2)". */
void state_trace_listdump(uint32_t mgr) {
    static int parsed;
    static unsigned long long first = 1, last = 0, done = ~0ull;
    FILE *out = trace_out;
    if (!parsed) {
        parsed = 1;
        const char *e = getenv("T123_LISTDUMP");
        if (e) sscanf(e, "%llu-%llu", &first, &last);
    }
    if (!out || trace_frame < first || trace_frame > last || done == trace_frame || !heap_ptr(mgr, 0x80)) return;
    done = trace_frame;
    uint32_t bm = guest_u32(0x008985E4u);
    uint32_t p1 = bm ? guest_u32(bm + 0x0C) : 0, p2 = bm ? guest_u32(bm + 0x10) : 0;
    for (unsigned i = 0; i < 2; i++)
        for (unsigned kind = 0; kind < 2; kind++) {
            uint32_t head = rd32(mgr + 12 * i + (kind ? 0x60 : 0x48)), node, n = 0;
            if (!heap_ptr(head, 12)) continue;
            for (node = rd32(head); node != head && n < 256 && heap_ptr(node, 12); node = rd32(node), n++) {
                uint32_t o = rd32(node + 8);
                if (!heap_ptr(o, 0x360)) { fprintf(out, "# list frame %llu p%u %s %08x ?\n", trace_frame, i + 1, kind ? "atk" : "vic", o); continue; }
                float x, y;
                memcpy(&x, G(o + 0xEC), 4);
                memcpy(&y, G(o + 0xF0), 4);
                uint32_t fd = rd32(o + 0x158);
                fprintf(out, "# list frame %llu p%u %s %08x %u:%u:%u %.6g %.6g 1ac=%u fl4c=%08x 180=%08x 1cb=%u 1cc=%u def", trace_frame,
                        i + 1, kind ? "atk" : "vic", o, (unsigned)rd16(o + 0x13C), (unsigned)rd16(o + 0x13E), (unsigned)rd16(o + 0x140),
                        x, y, rd8(o + 0x1AC), heap_ptr(fd, 0x50) ? rd32(fd + 0x4C) : 0xFFFFFFFFu, rd32(o + 0x180), rd8(o + 0x1CB), rd8(o + 0x1CC));
                for (unsigned b = 0; b < rd8(o + 0x1CC) && b < 8; b++)
                    fprintf(out, "[%d,%d,%d,%d]", (int)rd32(o + 0x1D0 + 16 * b), (int)rd32(o + 0x1D4 + 16 * b), (int)rd32(o + 0x1D8 + 16 * b), (int)rd32(o + 0x1DC + 16 * b));
                fputs(" atk", out);
                for (unsigned b = 0; b < rd8(o + 0x1CB) && b < 8; b++)
                    fprintf(out, "[%d,%d,%d,%d]", (int)rd32(o + 0x220 + 16 * b), (int)rd32(o + 0x224 + 16 * b), (int)rd32(o + 0x228 + 16 * b), (int)rd32(o + 0x22C + 16 * b));
                fprintf(out, "%s\n", o == p1 ? " (P1)" : o == p2 ? " (P2)" : "");
            }
        }
}
