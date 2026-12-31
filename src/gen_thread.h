#include <pthread.h>
#include <sys/resource.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "chud.h"
#include "phi.h"

typedef struct {
    pthread_t th;
    pthread_mutex_t mx;
    atomic_int stop;
    atomic_int power;
    uint8_t *dig;
    uint64_t n, cap;
    uint64_t count[10];
    int run_digit, run_len, best_run, best_digit;
    uint64_t best_pos;
    double t_start;
    uint64_t rate_n; double rate_t, dps;
    size_t mem;
    uint64_t steps;
    int paused_mem;
    size_t mem_cap;
    int slow_mode;
    int subject;   /* 1 pi, 2 golden ratio */
    spigot sp;
    int sp_ready;
    uint64_t sp_seen;
} gen;

static double gnow(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static void gen_publish(gen *g, int d) {
    if (g->n == g->cap) { uint64_t nc = g->cap ? g->cap * 2 : 65536; g->dig = realloc(g->dig, nc); g->cap = nc; }
    g->dig[g->n++] = (uint8_t)d;
    g->count[d]++;
    if (g->n > 1 && d == g->run_digit) g->run_len++; else { g->run_digit = d; g->run_len = 1; }
    if (g->run_len > g->best_run) { g->best_run = g->run_len; g->best_digit = d; g->best_pos = g->n - g->run_len + 1; }
}

static size_t estimate_round_bytes(size_t digits) {
    return digits * 64 + (8u << 20);
}

/* Keep the Pi from running out of memory even when no user limit is selected. */
static int gen_over_memory(gen *g, size_t target) {
    size_t need = estimate_round_bytes(target) + (size_t)g->n * 4;
    pthread_mutex_lock(&g->mx);
    size_t cap = g->mem_cap;
    pthread_mutex_unlock(&g->mx);
    if (cap && estimate_round_bytes(target) > cap) return 1;
    size_t total = 0, avail = 0;
    FILE *f = fopen("/proc/meminfo", "r");
    if (f) {
        char line[128]; unsigned long long kb;
        while (fgets(line, sizeof line, f)) {
            if (sscanf(line, "MemTotal: %llu kB", &kb) == 1) total = (size_t)kb * 1024;
            else if (sscanf(line, "MemAvailable: %llu kB", &kb) == 1) avail = (size_t)kb * 1024;
        }
        fclose(f);
    }
    if (total && need > total / 2) return 1;
    if (avail && target > 2000) {
        size_t reserve = 256u << 20;
        if (need + reserve > avail) return 1;
    }
    return 0;
}

static void *gen_main(void *arg) { setpriority(PRIO_PROCESS, 0, 10);
    gen *g = arg;
    size_t target = 2000;
    double last = gnow();
    while (!atomic_load(&g->stop)) {
        int threads = atomic_load(&g->power);
        if (threads < 1) threads = 1;
        if (threads > 4) threads = 4;
        size_t cap = g->mem_cap;
        (void)cap;
        if (!g->slow_mode) {
            int over = gen_over_memory(g, target);
            if (over && g->subject == 2) {
                pthread_mutex_lock(&g->mx);
                g->paused_mem = 1; g->dps = 0;
                pthread_mutex_unlock(&g->mx);
                struct timespec ts = {0, 100000000};
                nanosleep(&ts, NULL);
                continue;
            }
            if (over) {
                pthread_mutex_lock(&g->mx);
                g->slow_mode = 1;
                g->paused_mem = 1;
                g->dps = 0;
                pthread_mutex_unlock(&g->mx);
            } else if (g->subject == 2 && g->paused_mem) {
                pthread_mutex_lock(&g->mx); g->paused_mem = 0; pthread_mutex_unlock(&g->mx);
            }
        }
        if (g->slow_mode) {
            if (!g->sp_ready) { spigot_init(&g->sp); g->sp_ready = 1; g->sp_seen = 0; }
            int d = spigot_step(&g->sp);
            if (d < 0) continue;
            g->sp_seen++;
            if (g->sp_seen <= g->n) continue;
            pthread_mutex_lock(&g->mx);
            gen_publish(g, d);
            g->mem = spigot_bytes(&g->sp) + g->cap;
            double t = gnow();
            if (t - last > 0.5) { g->dps = (g->n - g->rate_n) / (t - last); g->rate_n = g->n; last = t; }
            pthread_mutex_unlock(&g->mx);
            continue;
        }
        double t0 = gnow();
        char *p = g->subject == 2 ? phi_digits(target, 0) : chud_pi(target, threads, 0);
        size_t len = strlen(p);
        pthread_mutex_lock(&g->mx);
        for (size_t i = g->n; i < len; i++) gen_publish(g, p[i] - '0');
        double t1 = gnow();
        if (t1 > t0) g->dps = (double)len / (t1 - g->t_start);
        g->mem = estimate_round_bytes(len) + g->cap;
        g->steps = target;
        pthread_mutex_unlock(&g->mx);
        free(p);
        if (target < 100000000) target *= 2;
        else target += 1000000;
        (void)last;
    }
    return 0;
}
static void gen_start(gen *g) {
    pthread_mutex_init(&g->mx, 0);
    atomic_store(&g->power, 1);
    g->t_start = gnow(); g->rate_t = g->t_start;
    pthread_create(&g->th, 0, gen_main, g);
}
static void gen_stop(gen *g) { atomic_store(&g->stop, 1); pthread_join(g->th, 0); free(g->dig); }
