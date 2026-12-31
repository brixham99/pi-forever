/* Doubling: exact powers of two by repeated doubling. Each recent entry keeps
 * only the beginning and end of its decimal value, so the window stays small. */
#ifndef DOUBLING_H
#define DOUBLING_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <pthread.h>
#include <sys/resource.h>
#include <stdatomic.h>

#define DB_WIN 384
#define DB_PREFIX 63

typedef struct {
    uint64_t n;
    char prefix[DB_PREFIX + 1];
    char suffix[7];
    int digits;
    int lead;
    int last;
    uint64_t leadc[10];
} db_item;

typedef struct {
    pthread_t th;
    pthread_mutex_t mx;
    atomic_int stop;
    atomic_ullong revealed;
    bz cur;
    uint32_t *decimal; /* the same value in base 1,000,000,000, least significant first */
    size_t dn, dcap;
    uint64_t n; /* number of stored powers, including 2^0 */
    db_item win[DB_WIN];
    uint64_t leadc[10];
    double t_start, dps, rate_t, mem_t;
    uint64_t rate_n;
    size_t mem;
    size_t mem_cap, checked_cap;
    int paused;
    int ready;
} doubling_gen;

static double db_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static void db_store(doubling_gen *g) {
    char top[16], next[10];
    snprintf(top, sizeof top, "%u", g->decimal[g->dn - 1]);
    int toplen = (int)strlen(top);
    pthread_mutex_lock(&g->mx);
    db_item *it = &g->win[g->n % DB_WIN];
    memset(it, 0, sizeof *it);
    it->n = g->n;
    it->digits = (int)((g->dn - 1) * 9 + (size_t)toplen);
    int k = 0;
    for (size_t j = g->dn; j-- > 0 && k < DB_PREFIX;) {
        if (j == g->dn - 1) {
            memcpy(it->prefix + k, top, (size_t)toplen); k += toplen;
        } else {
            snprintf(next, sizeof next, "%09u", g->decimal[j]);
            int take = DB_PREFIX - k < 9 ? DB_PREFIX - k : 9;
            memcpy(it->prefix + k, next, (size_t)take); k += take;
        }
    }
    it->prefix[k] = 0;
    char low[32];
    if (g->dn > 1) snprintf(low, sizeof low, "%09u%09u", g->decimal[1], g->decimal[0]);
    else snprintf(low, sizeof low, "%u", g->decimal[0]);
    size_t ll = strlen(low);
    if (ll > 6) strcpy(it->suffix, low + ll - 6);
    else strcpy(it->suffix, low);
    it->lead = it->prefix[0] - '0';
    it->last = low[ll - 1] - '0';
    g->leadc[it->lead]++;
    memcpy(it->leadc, g->leadc, sizeof it->leadc);
    g->n++;
    g->paused = 0;
    g->mem = g->cur.cap * sizeof(uint32_t) + g->dcap * sizeof(uint32_t) + sizeof g->win;
    double t = db_now();
    if (t - g->rate_t > 0.4) {
        g->dps = (g->n - g->rate_n) / (t - g->rate_t);
        g->rate_n = g->n; g->rate_t = t;
    }
    pthread_mutex_unlock(&g->mx);
}

static int db_over_memory(doubling_gen *g) {
    pthread_mutex_lock(&g->mx);
    size_t cap = g->mem_cap;
    pthread_mutex_unlock(&g->mx);
    double t = db_now();
    if (g->mem_t > 0 && t - g->mem_t < 0.2 && cap == g->checked_cap) return g->paused;
    g->mem_t = t; g->checked_cap = cap;
    /* Include room for a geometric reallocation of both representations. */
    size_t need = 2 * (g->cur.cap + g->dcap) * sizeof(uint32_t) + sizeof g->win + 4096;
    int over = cap && need > cap;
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
    if (total && need > total / 3) over = 1;
    if (avail && need + (256u << 20) > avail) over = 1;
    if (g->decimal && g->dn >= 100000000) over = 1;
    pthread_mutex_lock(&g->mx);
    g->paused = over;
    if (over) g->dps = 0;
    pthread_mutex_unlock(&g->mx);
    return over;
}

static void *doubling_main(void *arg) { setpriority(PRIO_PROCESS, 0, 10);
    doubling_gen *g = arg;
    bz_set(&g->cur, 1);
    g->dcap = 16;
    g->decimal = malloc(g->dcap * sizeof(uint32_t));
    if (!g->decimal) {
        pthread_mutex_lock(&g->mx); g->paused = 1; pthread_mutex_unlock(&g->mx);
        return 0;
    }
    g->decimal[0] = 1; g->dn = 1;
    db_store(g);
    while (!atomic_load(&g->stop)) {
        uint64_t revealed = atomic_load(&g->revealed);
        if (g->n > revealed + (DB_WIN - 32)) {
            struct timespec ts = {0, 5000000};
            nanosleep(&ts, NULL);
            continue;
        }
        if (db_over_memory(g)) {
            struct timespec ts = {0, 50000000};
            nanosleep(&ts, NULL);
            continue;
        }
        if (g->dn == g->dcap) {
            size_t cap = g->dcap * 2;
            uint32_t *p = realloc(g->decimal, cap * sizeof(uint32_t));
            if (!p) {
                pthread_mutex_lock(&g->mx); g->paused = 1; g->dps = 0; pthread_mutex_unlock(&g->mx);
                return 0;
            }
            g->decimal = p; g->dcap = cap;
        }
        bz_add(&g->cur, &g->cur, &g->cur);
        uint32_t carry = 0;
        for (size_t i = 0; i < g->dn; i++) {
            uint32_t v = g->decimal[i] * 2 + carry;
            carry = v >= 1000000000u;
            g->decimal[i] = carry ? v - 1000000000u : v;
        }
        if (carry) g->decimal[g->dn++] = carry;
        db_store(g);
    }
    return 0;
}

static void doubling_start(doubling_gen *g) {
    atomic_store(&g->revealed, 0);
    g->t_start = db_now();
    g->rate_t = g->t_start;
    pthread_mutex_lock(&g->mx);
    g->ready = 1;
    pthread_mutex_unlock(&g->mx);
    pthread_create(&g->th, 0, doubling_main, g);
}

static int doubling_get(doubling_gen *g, uint64_t exponent, db_item *out) {
    if (g->n == 0 || exponent >= g->n) return 0;
    if (g->n - 1 - exponent >= DB_WIN) return 0;
    db_item *it = &g->win[exponent % DB_WIN];
    if (it->n != exponent) return 0;
    *out = *it;
    return 1;
}
#endif
