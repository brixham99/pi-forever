/* pi_gen.c - unbounded pi digit generator: Gibbons' unbounded spigot (Jeremy Gibbons, 2006) on a home-made
 * base-2^32 bignum (no GMP). The state is three big integers q, r, t and three small ones k, n, l. Each step either
 * "produces" the next decimal digit or "consumes" the next term. Digits come out in order, forever, and every one is
 * exact. The big integers grow by about 3.33 bits per digit, so memory grows slowly and linearly with the digits found. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

typedef struct { uint32_t *d; size_t n, cap; int neg; } bn;   /* little-endian limbs; no leading zero limbs; neg = sign */

static size_t bn_live_bytes;                        /* bytes currently held by bignums */

static void bn_reserve(bn *a, size_t cap) {
    if (cap <= a->cap) return;
    size_t nc = a->cap ? a->cap : 16; while (nc < cap) nc *= 2;
    bn_live_bytes += (nc - a->cap) * 4;
    uint32_t *p = realloc(a->d, nc * 4);
    if (!p) { fprintf(stderr, "pi: out of memory\n"); exit(1); }
    a->d = p; a->cap = nc;
}
static void bn_free(bn *a) { bn_live_bytes -= a->cap * 4; free(a->d); a->d = 0; a->n = a->cap = 0; }
static void bn_norm(bn *a) { while (a->n && a->d[a->n - 1] == 0) a->n--; }
static void bn_set(bn *a, uint32_t v) { bn_reserve(a, 1); a->d[0] = v; a->n = v ? 1 : 0; }
static void bn_u64(bn *a, uint64_t v) { bn_reserve(a, 2); a->n = 0; if (v) { a->d[a->n++] = (uint32_t)v; if (v >> 32) a->d[a->n++] = (uint32_t)(v >> 32); } }
static void bn_copy(bn *a, const bn *b) { bn_reserve(a, b->n ? b->n : 1); memcpy(a->d, b->d, b->n * 4); a->n = b->n; a->neg = b->n ? b->neg : 0; }
static uint64_t bn_u64val(const bn *a) { return (a->n ? a->d[0] : 0) | (a->n > 1 ? (uint64_t)a->d[1] << 32 : 0); }

/* a = a*m + c */
static void bn_muladd_small(bn *a, uint32_t m, uint32_t c) {
    bn_reserve(a, a->n + 2);
    uint64_t carry = c;
    for (size_t i = 0; i < a->n; i++) { uint64_t p = (uint64_t)a->d[i] * m + carry; a->d[i] = (uint32_t)p; carry = p >> 32; }
    while (carry) { a->d[a->n++] = (uint32_t)carry; carry >>= 32; }
    bn_norm(a);                                         /* multiplying by 0 must leave n == 0 */
}
/* ---------------- worker pool for big multiplications ----------------
 * Schoolbook multiplication is a sum of independent rows (one per limb of b). The rows are split across up to
 * PF_MAXW threads: thread 0 is the generator thread itself, the others are helpers that spin-wait briefly until work
 * arrives. Each thread writes its rows into its own partial buffer; the partials are then added together. */
#include <pthread.h>
#include <stdatomic.h>
#define PF_MAXW 4
static int pf_threads = 1;                 /* threads used for big multiplies, 1..PF_MAXW (the power setting) */
static pthread_t pf_th[PF_MAXW];
static int pf_started[PF_MAXW];
static atomic_int pf_epoch, pf_done, pf_quit, pf_T;
static const bn *pf_A, *pf_B;
static size_t pf_split[PF_MAXW + 1];
static bn pf_part[PF_MAXW];
static long pf_parallel_muls, pf_serial_muls;

static void mul_rows(const bn *a, const bn *b, size_t i0, size_t i1, bn *out) {
    size_t tn = a->n + b->n;
    bn_reserve(out, tn);
    memset(out->d, 0, tn * 4);
    for (size_t i = i0; i < i1; i++) {
        uint64_t carry = 0; uint32_t m = b->d[i];
        if (!m) continue;
        for (size_t j = 0; j < a->n; j++) { uint64_t p = (uint64_t)a->d[j] * m + out->d[i + j] + carry; out->d[i + j] = (uint32_t)p; carry = p >> 32; }
        size_t k = i + a->n;
        while (carry) { uint64_t p = out->d[k] + carry; out->d[k] = (uint32_t)p; carry = p >> 32; k++; }
    }
    out->n = tn; bn_norm(out);
}
static void pf_relax(void) {
#if defined(__aarch64__)
    __asm__ volatile("yield");
#else
    __asm__ volatile("pause");
#endif
}
static void *pf_worker(void *arg) {
    int id = (int)(intptr_t)arg, seen = 0;
    for (;;) {
        int e, spins = 0;
        while ((e = atomic_load_explicit(&pf_epoch, memory_order_acquire)) == seen) {
            if (atomic_load(&pf_quit)) return 0;
            if (++spins > 20000) { struct timespec ts = {0, 200000}; nanosleep(&ts, 0); } else pf_relax();
        }
        seen = e;
        if (atomic_load(&pf_quit)) return 0;
        if (id < atomic_load(&pf_T)) mul_rows(pf_A, pf_B, pf_split[id], pf_split[id + 1], &pf_part[id]);
        atomic_fetch_add_explicit(&pf_done, 1, memory_order_release);
    }
}
#include <time.h>
static void pf_pool_start(void) {
    for (int i = 1; i < PF_MAXW; i++) if (!pf_started[i]) { pthread_create(&pf_th[i], 0, pf_worker, (void *)(intptr_t)i); pf_started[i] = 1; }
}
static void pf_pool_stop(void) {
    atomic_store(&pf_quit, 1); atomic_fetch_add(&pf_epoch, 1);
    for (int i = 1; i < PF_MAXW; i++) if (pf_started[i]) { pthread_join(pf_th[i], 0); pf_started[i] = 0; }
    for (int i = 0; i < PF_MAXW; i++) bn_free(&pf_part[i]);
}
/* out = a * b (full product), using T threads when the product is big enough to be worth it */
static void bn_add(bn *a, const bn *b);
static void bn_mul_full(const bn *a, const bn *b, bn *out) {
    int T = pf_threads;
    if (a->n == 0 || b->n == 0) { out->n = 0; return; }
    if (T > PF_MAXW) T = PF_MAXW;
    if (T <= 1 || b->n < 32 || a->n * b->n < 2000 || !pf_started[1]) { pf_serial_muls++; mul_rows(a, b, 0, b->n, out); return; }
    pf_parallel_muls++;
    if ((size_t)T > b->n / 8) T = (int)(b->n / 8);
    if (T < 1) T = 1;
    if (T == 1) { mul_rows(a, b, 0, b->n, out); return; }
    pf_A = a; pf_B = b;
    for (int t = 0; t <= T; t++) pf_split[t] = b->n * t / T;
    atomic_store(&pf_T, T);
    atomic_store_explicit(&pf_done, 0, memory_order_relaxed);
    atomic_fetch_add_explicit(&pf_epoch, 1, memory_order_release);
    mul_rows(a, b, pf_split[0], pf_split[1], &pf_part[0]);
    while (atomic_load_explicit(&pf_done, memory_order_acquire) < T - 1) pf_relax();
    bn_copy(out, &pf_part[0]);
    for (int t = 1; t < T; t++) bn_add(out, &pf_part[t]);
}
/* a = a * b, scratch tmp */
static void bn_mul(bn *a, const bn *b, bn *tmp) {
    if (b->n <= 1) { bn_muladd_small(a, b->n ? b->d[0] : 0, 0); return; }
    if (a->n == 0) return;
    bn_mul_full(a, b, tmp);
    bn_copy(a, tmp);
}
static void bn_add(bn *a, const bn *b) {
    size_t n = a->n > b->n ? a->n : b->n;
    bn_reserve(a, n + 1);
    uint64_t carry = 0;
    for (size_t i = 0; i < n; i++) {
        uint64_t s = carry + (i < a->n ? a->d[i] : 0) + (i < b->n ? b->d[i] : 0);
        a->d[i] = (uint32_t)s; carry = s >> 32;
    }
    a->n = n; if (carry) a->d[a->n++] = (uint32_t)carry;
}
/* a -= b, requires a >= b */
static void bn_sub(bn *a, const bn *b) {
    int64_t borrow = 0;
    for (size_t i = 0; i < a->n; i++) {
        int64_t s = (int64_t)a->d[i] - (i < b->n ? b->d[i] : 0) - borrow;
        if (s < 0) { s += (int64_t)1 << 32; borrow = 1; } else borrow = 0;
        a->d[i] = (uint32_t)s;
    }
    bn_norm(a);
}
static int bn_cmp(const bn *a, const bn *b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (size_t i = a->n; i-- > 0;) if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}

/* Knuth TAOCP vol. 2, algorithm 4.3.1 D: u = u / v, and q = quotient if q != NULL. v > 0. */
static void bn_divmod(bn *u, const bn *v, bn *q) {
    if (q) { bn_reserve(q, u->n + 1); memset(q->d, 0, (u->n + 1) * 4); q->n = u->n + 1; }
    if (v->n == 1) {
        uint64_t rem = 0; uint32_t dv = v->d[0];
        for (size_t i = u->n; i-- > 0;) { uint64_t cur = (rem << 32) | u->d[i]; if (q) q->d[i] = (uint32_t)(cur / dv); rem = cur % dv; }
        if (u->n) { u->d[0] = (uint32_t)rem; u->n = 1; }
        bn_norm(u); if (q) bn_norm(q); return;
    }
    if (bn_cmp(u, v) < 0) { if (q) q->n = 0; return; }
    size_t n = v->n, m = u->n - n;
    int sh = __builtin_clz(v->d[n - 1]);
    bn vn = {0}, un = {0};
    bn_reserve(&vn, n); bn_reserve(&un, u->n + 2);
    memset(un.d, 0, (u->n + 2) * 4);
    if (sh) {
        for (size_t i = n - 1; i > 0; i--) vn.d[i] = (v->d[i] << sh) | (v->d[i - 1] >> (32 - sh));
        vn.d[0] = v->d[0] << sh;
        un.d[u->n] = u->d[u->n - 1] >> (32 - sh);
        for (size_t i = u->n - 1; i > 0; i--) un.d[i] = (u->d[i] << sh) | (u->d[i - 1] >> (32 - sh));
        un.d[0] = u->d[0] << sh;
    } else {
        memcpy(vn.d, v->d, n * 4); memcpy(un.d, u->d, u->n * 4); un.d[u->n] = 0;
    }
    for (size_t jj = m + 1; jj-- > 0;) {
        uint64_t top = ((uint64_t)un.d[jj + n] << 32) | un.d[jj + n - 1];
        uint64_t qh = top / vn.d[n - 1], rh = top % vn.d[n - 1];
        while ((qh >> 32) || qh * vn.d[n - 2] > ((rh << 32) | un.d[jj + n - 2])) { qh--; rh += vn.d[n - 1]; if (rh >> 32) break; }
        int64_t borrow = 0; uint64_t carry = 0;
        for (size_t i = 0; i < n; i++) {
            uint64_t p = qh * vn.d[i] + carry; carry = p >> 32;
            int64_t s = (int64_t)un.d[jj + i] - (int64_t)(uint32_t)p - borrow;
            if (s < 0) { s += (int64_t)1 << 32; borrow = 1; } else borrow = 0;
            un.d[jj + i] = (uint32_t)s;
        }
        int64_t s = (int64_t)un.d[jj + n] - (int64_t)carry - borrow;
        un.d[jj + n] = (uint32_t)s;
        if (s < 0) {                                   /* quotient digit one too big: add the divisor back */
            qh--;
            uint64_t c = 0;
            for (size_t i = 0; i < n; i++) { uint64_t t = (uint64_t)un.d[jj + i] + vn.d[i] + c; un.d[jj + i] = (uint32_t)t; c = t >> 32; }
            un.d[jj + n] = (uint32_t)(un.d[jj + n] + c);
        }
        if (q) q->d[jj] = (uint32_t)qh;
    }
    bn_reserve(u, n);
    if (sh) { for (size_t i = 0; i + 1 < n; i++) u->d[i] = (un.d[i] >> sh) | (un.d[i + 1] << (32 - sh)); u->d[n - 1] = un.d[n - 1] >> sh; }
    else memcpy(u->d, un.d, n * 4);
    u->n = n; bn_norm(u);
    if (q) bn_norm(q);
    bn_free(&vn); bn_free(&un);
}


/* ---------------- signed arithmetic (r is often negative in the spigot) ---------------- */
static void bn_mul_small_s(bn *a, uint32_t m) { bn_muladd_small(a, m, 0); if (!a->n) a->neg = 0; }
static void bn_mul_s(bn *a, const bn *b, bn *tmp) { int sg = a->neg ^ b->neg; bn_mul(a, b, tmp); a->neg = a->n ? sg : 0; }
/* magnitude compare */
static int bn_ucmp(const bn *a, const bn *b) { return bn_cmp(a, b); }
static int bn_cmp_s(const bn *a, const bn *b) {
    if (a->n == 0 && b->n == 0) return 0;
    if (a->neg != b->neg) return a->neg ? -1 : 1;
    int c = bn_ucmp(a, b); return a->neg ? -c : c;
}
/* a += b (signed) */
static void bn_add_s(bn *a, const bn *b) {
    if (a->neg == b->neg) { bn_add(a, b); return; }
    int c = bn_ucmp(a, b);
    if (c == 0) { a->n = 0; a->neg = 0; }
    else if (c > 0) bn_sub(a, b);
    else { bn t = {0}; bn_copy(&t, b); bn_sub(&t, a); bn_copy(a, &t); bn_free(&t); }
}
static void bn_sub_s(bn *a, const bn *b) { bn nb = *b; nb.neg = b->n ? !b->neg : 0; bn_add_s(a, &nb); }
/* floor division a / b, b > 0: a becomes the quotient */
static void bn_floordiv_s(bn *a, const bn *b, bn *quo, bn *scr) {
    int neg = a->neg;
    a->neg = 0;
    bn_divmod(a, b, quo);
    if (neg && a->n) { bn_set(scr, 1); bn_add(quo, scr); }    /* remainder non-zero: round toward -inf */
    bn_copy(a, quo);
    a->neg = a->n ? neg : 0;
}
static int64_t bn_i64(const bn *a) { int64_t v = (int64_t)bn_u64val(a); return a->neg ? -v : v; }

/* ---------------- the spigot ---------------- */
typedef struct {
    bn q, r, t;
    bn t1, t2, t3, L, K, K2, quo;   /* scratch */
    uint64_t k, l;
    int64_t n;
    uint64_t produced, steps, consumed;
} spigot;

static void spigot_init(spigot *s) {
    memset(s, 0, sizeof *s);
    bn_set(&s->q, 1); bn_set(&s->r, 0); bn_set(&s->t, 1);
    s->k = 1; s->n = 3; s->l = 3;
}

/* one step; returns the digit 0..9 if one was produced, else -1 */
static int spigot_step(spigot *s) {
    s->steps++;
    /* produce if 4q + r - t < n*t */
    bn_copy(&s->t1, &s->q); bn_mul_small_s(&s->t1, 4); bn_add_s(&s->t1, &s->r); bn_sub_s(&s->t1, &s->t);
    bn_copy(&s->t2, &s->t); bn_mul_small_s(&s->t2, (uint32_t)s->n);
    if (bn_cmp_s(&s->t1, &s->t2) < 0) {
        int d = (int)s->n;
        /* nr = 10*(r - n*t) */
        bn_copy(&s->t2, &s->t); bn_mul_small_s(&s->t2, (uint32_t)s->n);
        bn_copy(&s->t3, &s->r); bn_sub_s(&s->t3, &s->t2); bn_mul_small_s(&s->t3, 10);
        /* nn = floor(10*(3q + r) / t) - 10*n */
        bn_copy(&s->t1, &s->q); bn_mul_small_s(&s->t1, 3); bn_add_s(&s->t1, &s->r); bn_mul_small_s(&s->t1, 10);
        bn_floordiv_s(&s->t1, &s->t, &s->quo, &s->t2);
        s->n = bn_i64(&s->t1) - 10 * (int64_t)d;
        bn_copy(&s->r, &s->t3);
        bn_mul_small_s(&s->q, 10);
        s->produced++;
        return d;
    }
    /* consume: nr = (2q + r)*l ; nn = floor((q*(7k+2) + r*l) / (t*l)) ; q = q*k ; t = t*l ; l += 2 ; k += 1 */
    bn_u64(&s->L, s->l);
    bn_copy(&s->t3, &s->q); bn_mul_small_s(&s->t3, 2); bn_add_s(&s->t3, &s->r); bn_mul_s(&s->t3, &s->L, &s->t1);   /* nr */
    bn_copy(&s->t2, &s->r); bn_mul_s(&s->t2, &s->L, &s->t1);                                                     /* r*l */
    bn_copy(&s->t1, &s->q); bn_u64(&s->K, 7 * s->k + 2); bn_mul_s(&s->t1, &s->K, &s->quo);                        /* q*(7k+2) */
    bn_add_s(&s->t1, &s->t2);                                                                                    /* numerator */
    bn_copy(&s->t2, &s->t); bn_mul_s(&s->t2, &s->L, &s->quo);                                                    /* t*l */
    bn_floordiv_s(&s->t1, &s->t2, &s->quo, &s->K2);
    s->n = bn_i64(&s->t1);
    bn_copy(&s->r, &s->t3);
    bn_u64(&s->K, s->k); bn_mul_s(&s->q, &s->K, &s->t1);
    bn_mul_s(&s->t, &s->L, &s->t1);
    s->l += 2; s->k += 1; s->consumed++;
    return -1;
}

static size_t spigot_bytes(const spigot *s) {
    const bn *all[] = { &s->q, &s->r, &s->t, &s->t1, &s->t2, &s->t3, &s->L, &s->K, &s->K2, &s->quo };
    size_t b = 0; for (int i = 0; i < 10; i++) b += all[i]->cap * 4;
    return b;
}
