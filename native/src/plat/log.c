#include "log.h"
#include "plat.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum { RING = 64 * 1024, LINE = 512 };
static char ring[RING];
static unsigned head, tail;  /* head: escribe el productor; tail: el hilo del log */
static unsigned dropped;
static int running;
static FILE *file;
static pthread_t thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;

static void *writer(void *arg) {
    (void)arg;
    static char chunk[RING];
    pthread_mutex_lock(&lock);
    for (;;) {
        while (head == tail && running) pthread_cond_wait(&wake, &lock);
        if (head == tail && !running) break;
        unsigned n = 0;
        while (tail != head) { chunk[n++] = ring[tail]; tail = (tail + 1) % RING; }
        pthread_mutex_unlock(&lock);
        fwrite(chunk, 1, n, file);
        fflush(file);
        pthread_mutex_lock(&lock);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

static int sync_mode = 1;
void log_set_async(void) { sync_mode = 0; }
int log_open(const char *path) {
    file = fopen(path, "w");
    if (!file) return -1;
    running = 1;
    if (pthread_create(&thread, NULL, writer, NULL)) { running = 0; return -1; }
    return 0;
}

void log_printf(const char *fmt, ...) {
    char line[LINE];
    uint64_t t = plat_us();
    int n = snprintf(line, sizeof line, "[%7.3f] ", (double)t / 1e6);
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
    va_end(ap);
    if (m < 0) return;
    n += m;
    if (n > LINE - 2) n = LINE - 2;
    line[n++] = '\n';
    if (!file) { fwrite(line, 1, (size_t)n, stderr); return; }
    if (sync_mode) { /* arranque: escritura directa y vaciado, para no perder líneas si la app cae (v21) */
        pthread_mutex_lock(&lock);
        fwrite(line, 1, (size_t)n, file); fflush(file);
        pthread_mutex_unlock(&lock);
#ifndef __vita__
        fwrite(line, 1, (size_t)n, stderr);
#endif
        return;
    }
    pthread_mutex_lock(&lock);
    unsigned used = (head + RING - tail) % RING;
    if (used + (unsigned)n >= RING - 1) dropped++;
    else {
        for (int i = 0; i < n; i++) { ring[head] = line[i]; head = (head + 1) % RING; }
        pthread_cond_signal(&wake);
    }
    pthread_mutex_unlock(&lock);
#ifndef __vita__
    fwrite(line, 1, (size_t)n, stderr);
#endif
}

unsigned log_dropped(void) { return dropped; }

void log_close(void) {
    if (!file) return;
    pthread_mutex_lock(&lock);
    running = 0;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(thread, NULL);
    fclose(file);
    file = NULL;
}
