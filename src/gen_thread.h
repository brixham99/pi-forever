/* gen_thread.c - runs the pi spigot on its own thread and publishes digits to the main (render) thread.
 * Digits are kept in a byte array (1 byte each) so the visuals and milestones can look back at earlier digits. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

typedef struct {
    pthread_t th;
    pthread_mutex_t mx;
    atomic_int stop;
    uint8_t *dig;            /* all digits so far, dig[0] = 3 */
    uint64_t n, cap;         /* published count */
    spigot s;
    /* stats (under mx) */
    uint64_t count[10];
    int run_digit, run_len, best_run, best_digit;
    uint64_t best_pos;
    double t_start;
    /* rate measurement */
    uint64_t rate_n; double rate_t, dps;
    size_t mem;
    uint64_t steps;
    int paused_mem;          /* memory cap reached */
    size_t mem_cap;          /* 0 = no cap */
} gen;

static double gnow(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static void *gen_main(void *arg) {
    gen *g = arg;
    double last = gnow();
    while (!atomic_load(&g->stop)) {
        if (g->mem_cap && g->mem > g->mem_cap) { g->paused_mem = 1; struct timespec ts = {0, 50000000}; nanosleep(&ts, 0); continue; }
        g->paused_mem = 0;
        int d = spigot_step(&g->s);
        if (d < 0) continue;
        pthread_mutex_lock(&g->mx);
        if (g->n == g->cap) { uint64_t nc = g->cap ? g->cap * 2 : 65536; g->dig = realloc(g->dig, nc); g->cap = nc; }
        g->dig[g->n++] = (uint8_t)d;
        g->count[d]++;
        if (g->n > 1 && d == g->run_digit) g->run_len++; else { g->run_digit = d; g->run_len = 1; }
        if (g->run_len > g->best_run) { g->best_run = g->run_len; g->best_digit = d; g->best_pos = g->n - g->run_len + 1; }
        if ((g->n & 255) == 0) {
            double t = gnow();
            if (t - last > 0.5) { g->dps = (g->n - g->rate_n) / (t - last); g->rate_n = g->n; last = t; }
            g->mem = spigot_bytes(&g->s) + g->cap;
        }
        g->steps = g->s.steps;
        pthread_mutex_unlock(&g->mx);
    }
    return 0;
}
static void gen_start(gen *g) {
    pthread_mutex_init(&g->mx, 0);
    spigot_init(&g->s);
    g->t_start = gnow(); g->rate_t = g->t_start;
    pthread_create(&g->th, 0, gen_main, g);
}
static void gen_stop(gen *g) { atomic_store(&g->stop, 1); pthread_join(g->th, 0); free(g->dig); }
