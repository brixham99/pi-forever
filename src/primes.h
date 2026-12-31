/* Prime finder for Pi Forever. Segmented sieve of Eratosthenes, with a
 * deterministic Miller-Rabin fallback once numbers pass the sieve's practical
 * range. Only a recent window of primes is kept, plus running stats. */
#ifndef PRIMES_H
#define PRIMES_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <sys/resource.h>
#include <stdatomic.h>
#include <math.h>

#define PR_WIN 4096
#define PR_SEG 32768
/* Sieve while the next candidate is at most this. Beyond it, Miller-Rabin. */
#define PR_SIEVE_LIMIT 1000000000000ULL

typedef struct {
    uint64_t p;
    uint64_t checked;
    uint64_t twins;
    uint64_t best_gap;
    uint64_t best_gap_at; /* the prime that ends the biggest gap */
    uint32_t gap;
    uint32_t endc[4]; /* endings 1, 3, 7, 9 */
    uint8_t twin;
    uint8_t mr;
} pr_item;

typedef struct {
    pthread_t th;
    pthread_mutex_t mx;
    atomic_int stop;
    atomic_int power;
    atomic_ullong revealed; /* primes the display has counted */
    pr_item win[PR_WIN];
    uint64_t n;          /* primes generated */
    uint64_t checked;
    uint64_t twins;
    uint64_t best_gap, best_gap_at;
    uint32_t endc[4];
    uint64_t prev;
    double t_start, dps;
    uint64_t rate_n;
    double rate_t;
    size_t mem;
    int mr_mode;
    int ready;
    /* sieve state */
    uint32_t *base;
    int nbase, base_cap;
    uint64_t base_upto; /* base primes computed through this */
    uint8_t *seg;
    uint64_t seg_lo;
    int seg_len;
    int seg_i;
    uint64_t next_cand; /* next odd candidate for Miller-Rabin */
} primes_gen;

static double pr_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static uint64_t mul_mod(uint64_t a, uint64_t b, uint64_t m) {
    return (uint64_t)((unsigned __int128)a * b % m);
}
static uint64_t pow_mod(uint64_t a, uint64_t d, uint64_t m) {
    uint64_t r = 1;
    a %= m;
    while (d) {
        if (d & 1) r = mul_mod(r, a, m);
        a = mul_mod(a, a, m);
        d >>= 1;
    }
    return r;
}
static int mr_witness(uint64_t n, uint64_t a, uint64_t d, int s) {
    uint64_t x = pow_mod(a, d, n);
    if (x == 1 || x == n - 1) return 0;
    for (int i = 1; i < s; i++) {
        x = mul_mod(x, x, n);
        if (x == n - 1) return 0;
    }
    return 1;
}
/* Deterministic for all 64-bit n with these bases. */
static int miller_rabin(uint64_t n) {
    if (n < 2) return 0;
    static const uint64_t small[] = {2,3,5,7,11,13,17,19,23,29,31,37};
    for (int i = 0; i < 12; i++) {
        if (n == small[i]) return 1;
        if (n % small[i] == 0) return 0;
    }
    uint64_t d = n - 1; int s = 0;
    while ((d & 1) == 0) { d >>= 1; s++; }
    for (int i = 0; i < 12; i++) if (mr_witness(n, small[i], d, s)) return 0;
    return 1;
}

static void pr_add_base(primes_gen *g, uint32_t p) {
    if (g->nbase == g->base_cap) {
        g->base_cap = g->base_cap ? g->base_cap * 2 : 256;
        g->base = realloc(g->base, (size_t)g->base_cap * sizeof(uint32_t));
    }
    g->base[g->nbase++] = p;
}

/* Ensure base primes up to sqrt(limit). */
static void pr_need_base(primes_gen *g, uint64_t limit) {
    uint64_t want = (uint64_t)sqrt((double)limit) + 2;
    if (want < 3) want = 3;
    if (g->base_upto >= want) return;
    uint64_t from = g->base_upto ? g->base_upto + 1 : 3;
    if (!g->base_upto) {
        /* sieve small primes from scratch up to want */
        from = 3;
    }
    uint8_t *comp = calloc(want + 1, 1);
    for (uint64_t i = 2; i * i <= want; i++) if (!comp[i])
        for (uint64_t j = i * i; j <= want; j += i) comp[j] = 1;
    g->nbase = 0;
    for (uint64_t i = 2; i <= want; i++) if (!comp[i]) pr_add_base(g, (uint32_t)i);
    free(comp);
    g->base_upto = want;
    (void)from;
}

typedef struct { uint8_t *seg; uint64_t lo; int len; uint32_t *base; int nbase; int i0, i1; } mark_job;

static void mark_slice(uint8_t *seg, uint64_t lo, int len, uint32_t p) {
    uint64_t start = (uint64_t)p * p;
    uint64_t first;
    if (start >= lo) first = start;
    else {
        uint64_t rem = lo % p;
        first = rem ? lo + (p - rem) : lo;
    }
    if (first < (uint64_t)p * p) first = (uint64_t)p * p;
    for (uint64_t j = first; j < lo + (uint64_t)len; j += p) seg[j - lo] = 1;
}
static void *mark_worker(void *arg) {
    mark_job *j = arg;
    for (int i = j->i0; i < j->i1; i++) mark_slice(j->seg, j->lo, j->len, j->base[i]);
    return 0;
}

static void pr_fill_segment(primes_gen *g, uint64_t lo, int len, int threads) {
    if (!g->seg) g->seg = malloc(PR_SEG);
    memset(g->seg, 0, (size_t)len);
    pr_need_base(g, lo + (uint64_t)len);
    if (threads < 1) threads = 1;
    if (threads > 4) threads = 4;
    if (threads == 1 || g->nbase < 8) {
        for (int i = 0; i < g->nbase; i++) mark_slice(g->seg, lo, len, g->base[i]);
    } else {
        pthread_t th[4];
        mark_job jobs[4];
        int chunk = (g->nbase + threads - 1) / threads;
        int started = 0;
        for (int t = 0; t < threads; t++) {
            jobs[t].seg = g->seg; jobs[t].lo = lo; jobs[t].len = len;
            jobs[t].base = g->base; jobs[t].nbase = g->nbase;
            jobs[t].i0 = t * chunk;
            jobs[t].i1 = (t + 1) * chunk;
            if (jobs[t].i1 > g->nbase) jobs[t].i1 = g->nbase;
            if (jobs[t].i0 >= jobs[t].i1) continue;
            pthread_create(&th[started++], 0, mark_worker, &jobs[t]);
        }
        for (int t = 0; t < started; t++) pthread_join(th[t], 0);
    }
    if (lo == 0) { if (len > 0) g->seg[0] = 1; if (len > 1) g->seg[1] = 1; }
    g->seg_lo = lo; g->seg_len = len; g->seg_i = 0;
}

static void pr_publish(primes_gen *g, uint64_t p, int mr) {
    uint64_t gap = g->prev ? p - g->prev : 0;
    int twin = g->prev && gap == 2;
    if (twin) g->twins++;
    if (gap > g->best_gap) { g->best_gap = gap; g->best_gap_at = p; }
    int e = (int)(p % 10);
    if (e == 1) g->endc[0]++;
    else if (e == 3) g->endc[1]++;
    else if (e == 7) g->endc[2]++;
    else if (e == 9) g->endc[3]++;
    g->prev = p;
    g->checked = p;
    pr_item *it = &g->win[g->n % PR_WIN];
    it->p = p;
    it->checked = p;
    it->twins = g->twins;
    it->best_gap = g->best_gap;
    it->best_gap_at = g->best_gap_at;
    it->gap = (uint32_t)gap;
    memcpy(it->endc, g->endc, sizeof it->endc);
    it->twin = (uint8_t)twin;
    it->mr = (uint8_t)mr;
    g->n++;
    if (mr) g->mr_mode = 1;
}

static int pr_next_sieve(primes_gen *g, int threads, uint64_t *out) {
    for (;;) {
        if (g->seg_i >= g->seg_len) {
            uint64_t lo = g->seg_len ? g->seg_lo + (uint64_t)g->seg_len : 0;
            if (lo > PR_SIEVE_LIMIT) return 0;
            int len = PR_SEG;
            if (lo + (uint64_t)len > PR_SIEVE_LIMIT + 1) len = (int)(PR_SIEVE_LIMIT + 1 - lo);
            pr_fill_segment(g, lo, len, threads);
        }
        while (g->seg_i < g->seg_len) {
            int i = g->seg_i++;
            if (!g->seg[i]) {
                *out = g->seg_lo + (uint64_t)i;
                return 1;
            }
        }
    }
}

static void *primes_main(void *arg) { setpriority(PRIO_PROCESS, 0, 10);
    primes_gen *g = arg;
    g->next_cand = PR_SIEVE_LIMIT + 1;
    if ((g->next_cand & 1) == 0) g->next_cand++;
    while (!atomic_load(&g->stop)) {
        uint64_t revealed = atomic_load(&g->revealed);
        if (g->n > revealed + (PR_WIN - 64)) {
            struct timespec ts = {0, 20000000};
            nanosleep(&ts, NULL);
            continue;
        }
        int threads = atomic_load(&g->power);
        uint64_t p = 0;
        int mr = 0;
        if (!g->mr_mode) {
            if (!pr_next_sieve(g, threads, &p)) {
                g->mr_mode = 1;
                continue;
            }
        } else {
            mr = 1;
            if (g->next_cand < 2) break;
            while (!miller_rabin(g->next_cand)) {
                if (g->next_cand > UINT64_MAX - 2) { g->next_cand = 0; break; }
                g->next_cand += 2;
            }
            if (!g->next_cand) break;
            p = g->next_cand;
            if (g->next_cand > UINT64_MAX - 2) g->next_cand = 0;
            else g->next_cand += 2;
        }
        pthread_mutex_lock(&g->mx);
        pr_publish(g, p, mr);
        double t = pr_now();
        if (t - g->rate_t > 0.4) {
            g->dps = (g->n - g->rate_n) / (t - g->rate_t);
            g->rate_n = g->n; g->rate_t = t;
        }
        g->mem = sizeof(*g) + (size_t)g->base_cap * 4 + PR_SEG;
        pthread_mutex_unlock(&g->mx);
    }
    return 0;
}

static void primes_start(primes_gen *g) {
    pthread_mutex_init(&g->mx, 0);
    atomic_store(&g->power, 1);
    atomic_store(&g->revealed, 0);
    g->t_start = pr_now();
    g->rate_t = g->t_start;
    g->ready = 1;
    pthread_create(&g->th, 0, primes_main, g);
}

static int primes_get(primes_gen *g, uint64_t index1, pr_item *out) {
    /* index1 is 1-based prime ordinal */
    if (index1 == 0 || index1 > g->n) return 0;
    if (g->n - index1 >= PR_WIN) return 0;
    *out = g->win[(index1 - 1) % PR_WIN];
    return 1;
}
#endif
