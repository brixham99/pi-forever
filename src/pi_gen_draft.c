/* pi_gen.c - unbounded pi digit generator: Gibbons' unbounded spigot (2006) on a home-made base-2^32 bignum.
 * State: q, r, t (big) and k, n, l (small). Each step either "produces" the next digit n or "consumes" the next
 * term of the continued fraction / series for pi. Runs on a worker thread; digits go into a ring buffer. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <time.h>
#include <stdatomic.h>

typedef struct { uint32_t *d; size_t n, cap; } bn;   /* little-endian limbs, n = used limbs, no leading zero limbs */

static size_t bn_bytes_total;
static void bn_reserve(bn *a, size_t cap) {
    if (cap <= a->cap) return;
    size_t nc = a->cap ? a->cap : 8; while (nc < cap) nc *= 2;
    bn_bytes_total += (nc - a->cap) * 4;
    a->d = realloc(a->d, nc * 4); a->cap = nc;
}
static void bn_set(bn *a, uint32_t v) { bn_reserve(a, 1); a->d[0] = v; a->n = v ? 1 : 0; }
static void bn_norm(bn *a) { while (a->n && a->d[a->n - 1] == 0) a->n--; }
static void bn_copy(bn *a, const bn *b) { bn_reserve(a, b->n ? b->n : 1); memcpy(a->d, b->d, b->n * 4); a->n = b->n; }

/* a = a*m + c, m and c fit in 32 bits */
static void bn_muladd_small(bn *a, uint32_t m, uint32_t c) {
    bn_reserve(a, a->n + 2);
    uint64_t carry = c;
    for (size_t i = 0; i < a->n; i++) { uint64_t p = (uint64_t)a->d[i] * m + carry; a->d[i] = (uint32_t)p; carry = p >> 32; }
    while (carry) { a->d[a->n++] = (uint32_t)carry; carry >>= 32; }
}
/* a = a * b, b small bignum; uses tmp */
static void bn_mul(bn *a, const bn *b, bn *tmp) {
    if (b->n <= 1) { bn_muladd_small(a, b->n ? b->d[0] : 0, 0); return; }
    bn_reserve(tmp, a->n + b->n + 1);
    memset(tmp->d, 0, (a->n + b->n + 1) * 4);
    for (size_t i = 0; i < b->n; i++) {
        uint64_t carry = 0; uint32_t m = b->d[i];
        for (size_t j = 0; j < a->n; j++) { uint64_t p = (uint64_t)a->d[j] * m + tmp->d[i + j] + carry; tmp->d[i + j] = (uint32_t)p; carry = p >> 32; }
        size_t k = i + a->n;
        while (carry) { uint64_t p = tmp->d[k] + carry; tmp->d[k] = (uint32_t)p; carry = p >> 32; k++; }
    }
    tmp->n = a->n + b->n + 1; bn_norm(tmp);
    bn_copy(a, tmp);
}
/* a += b */
static void bn_add(bn *a, const bn *b) {
    bn_reserve(a, (a->n > b->n ? a->n : b->n) + 1);
    uint64_t carry = 0; size_t n = a->n > b->n ? a->n : b->n;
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
/* compare a with b*m (m small) without building b*m */
static int bn_cmp_mul_small(const bn *a, const bn *b, uint32_t m) {
    bn t = {0}; bn_copy(&t, b); bn_muladd_small(&t, m, 0); int c = bn_cmp(a, &t); bn_bytes_total -= t.cap * 4; free(t.d); return c;
}

/* Knuth algorithm D: q = u / v, u = u % v. q may be NULL. */
static void bn_divmod(bn *u, const bn *v, bn *q, bn *qn_scratch_unused) {
    (void)qn_scratch_unused;
    if (q) { bn_reserve(q, u->n + 1); memset(q->d, 0, (u->n + 1) * 4); q->n = u->n + 1; }
    if (v->n == 1) {
        uint64_t rem = 0; uint32_t dv = v->d[0];
        for (size_t i = u->n; i-- > 0;) { uint64_t cur = (rem << 32) | u->d[i]; if (q) q->d[i] = (uint32_t)(cur / dv); rem = cur % dv; }
        u->d[0] = (uint32_t)rem; u->n = 1; bn_norm(u); if (q) bn_norm(q); return;
    }
    if (bn_cmp(u, v) < 0) { if (q) q->n = 0; return; }
    size_t n = v->n, m = u->n - n;
    /* normalise: shift so top bit of v is set */
    int sh = __builtin_clz(v->d[n - 1]);
    bn vn = {0}, un = {0};
    bn_reserve(&vn, n); bn_reserve(&un, u->n + 1);
    if (sh) {
        for (size_t i = n - 1; i > 0; i--) vn.d[i] = (v->d[i] << sh) | (v->d[i - 1] >> (32 - sh));
        vn.d[0] = v->d[0] << sh;
        un.d[u->n] = u->d[u->n - 1] >> (32 - sh);
        for (size_t i = u->n - 1; i > 0; i--) un.d[i] = (u->d[i] << sh) | (u->d[i - 1] >> (32 - sh));
        un.d[0] = u->d[0] << sh;
    } else {
        memcpy(vn.d, v->d, n * 4); memcpy(un.d, u->d, u->n * 4); un.d[u->n] = 0;
    }
    vn.n = n; un.n = u->n + 1;
    for (size_t j = m + 1; j-- > 0;) {
        uint64_t top = ((uint64_t)un.d[j + n] << 32) | un.d[j + n - 1];
        uint64_t qh = top / vn.d[n - 1], rh = top % vn.d[n - 1];
        while (qh >> 32 || qh * vn.d[n - 2] > ((rh << 32) | un.d[j + n - 2])) { qh--; rh += vn.d[n - 1]; if (rh >> 32) break; }
        /* multiply and subtract */
        int64_t borrow = 0; uint64_t carry = 0;
        for (size_t i = 0; i < n; i++) {
            uint64_t p = qh * vn.d[i] + carry; carry = p >> 32;
            int64_t s = (int64_t)un.d[j + i] - (int64_t)(uint32_t)p - borrow;
            if (s < 0) { s += (int64_t)1 << 32; borrow = 1; } else borrow = 0;
            un.d[j + i] = (uint32_t)s;
        }
        int64_t s = (int64_t)un.d[j + n] - (int64_t)carry - borrow;
        un.d[j + n] = (uint32_t)s;
        if (s < 0) {   /* qh was one too big: add back */
            qh--;
            uint64_t c = 0;
            for (size_t i = 0; i < n; i++) { uint64_t t = (uint64_t)un.d[j + i] + vn.d[i] + c; un.d[j + i] = (uint32_t)t; c = t >> 32; }
            un.d[j + n] = (uint32_t)(un.d[j + n] + c);
        }
        if (q) q->d[j] = (uint32_t)qh;
    }
    /* remainder, denormalise */
    bn_reserve(u, n);
    if (sh) { for (size_t i = 0; i < n - 1; i++) u->d[i] = (un.d[i] >> sh) | (un.d[i + 1] << (32 - sh)); u->d[n - 1] = un.d[n - 1] >> sh; }
    else memcpy(u->d, un.d, n * 4);
    u->n = n; bn_norm(u);
    if (q) bn_norm(q);
    bn_bytes_total -= (vn.cap + un.cap) * 4; free(vn.d); free(un.d);
}

/* ---------------- the spigot ---------------- */
typedef struct {
    bn q, r, t, tmp, tmp2;
    uint64_t k, l;
    uint64_t n;          /* candidate digit (can exceed 9 transiently? kept 64-bit) */
    uint64_t produced;   /* digits produced */
    uint64_t steps;
} spigot;

static void spigot_init(spigot *s) {
    memset(s, 0, sizeof *s);
    bn_set(&s->q, 1); bn_set(&s->r, 0); bn_set(&s->t, 1);
    s->k = 1; s->n = 3; s->l = 3;
}
static void bn_from_u64(bn *a, uint64_t v) { bn_reserve(a, 2); a->n = 0; if (v & 0xffffffffu || v >> 32) { a->d[a->n++] = (uint32_t)v; if (v >> 32) a->d[a->n++] = (uint32_t)(v >> 32); } }

/* one step; returns digit 0..9 if a digit was produced, else -1 */
static int spigot_step(spigot *s) {
    s->steps++;
    /* if 4q + r - t < n t  -> produce */
    bn_copy(&s->tmp, &s->q); bn_muladd_small(&s->tmp, 4, 0); bn_add(&s->tmp, &s->r);
    int produce;
    if (bn_cmp(&s->tmp, &s->t) < 0) produce = 0;   /* 4q+r-t negative < nt */
    else { bn_sub(&s->tmp, &s->t); produce = bn_cmp_mul_small(&s->tmp, &s->t, (uint32_t)s->n) < 0; }
    if (produce) {
        int d = (int)s->n;
        /* nr = 10 (r - n t) ; nn = floor(10 (3q + r) / t) - 10 n ; q = 10 q */
        bn_copy(&s->tmp, &s->t); bn_muladd_small(&s->tmp, (uint32_t)s->n, 0);   /* n t */
        bn_copy(&s->tmp2, &s->r); bn_sub(&s->tmp2, &s->tmp); bn_muladd_small(&s->tmp2, 10, 0);
        bn_copy(&s->tmp, &s->q); bn_muladd_small(&s->tmp, 3, 0); bn_add(&s->tmp, &s->r); bn_muladd_small(&s->tmp, 10, 0);
        bn qn = {0};
        bn_divmod(&s->tmp, &s->t, &qn, 0);
        /* nn = qn - 10 n */
        uint64_t nn = (qn.n ? qn.d[0] : 0) | (qn.n > 1 ? (uint64_t)qn.d[1] << 32 : 0);
        s->n = nn - 10 * (uint64_t)d;
        bn_bytes_total -= qn.cap * 4; free(qn.d);
        bn_copy(&s->r, &s->tmp2);
        bn_muladd_small(&s->q, 10, 0);
        s->produced++;
        return d;
    }
    /* nr = (2q + r) l ; nn = floor((q (7k+2) + r l) / (t l)) ; q = q k ; t = t l ; l += 2 ; k += 1 */
    bn L; memset(&L, 0, sizeof L); bn_from_u64(&L, s->l);
    bn_copy(&s->tmp2, &s->q); bn_muladd_small(&s->tmp2, 2, 0); bn_add(&s->tmp2, &s->r); bn_mul(&s->tmp2, &L, &s->tmp); /* nr in tmp2 */
    bn_copy(&s->tmp, &s->r); bn_mul(&s->tmp, &L, &s->q /* not used as scratch: careful */);
    /* oops: can't use q as scratch. redo properly below */
    return -2;
}
