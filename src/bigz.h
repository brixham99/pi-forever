/* bigz.h - unsigned big integers (base 2^32) with Karatsuba multiplication, used by the Chudnovsky pi producer.
 * Division and square roots use Newton iteration built on multiplication, so the heavy work is multiplication,
 * which is split across threads at the top level of the binary splitting. */
#include <stdint.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef struct { uint32_t *d; size_t n, cap; } bz;

static size_t bz_live_bytes, bz_peak_bytes;
static void bz_reserve(bz *a, size_t cap) {
    if (cap <= a->cap) return;
    size_t nc = a->cap ? a->cap : 4; while (nc < cap) nc *= 2;
    bz_live_bytes += (nc - a->cap) * 4; if (bz_live_bytes > bz_peak_bytes) bz_peak_bytes = bz_live_bytes;
    a->d = realloc(a->d, nc * 4);
    if (!a->d) { fprintf(stderr, "pi: out of memory\n"); exit(1); }
    a->cap = nc;
}
static void bz_free(bz *a) { if (a->d) { bz_live_bytes -= a->cap * 4; free(a->d); } a->d = 0; a->n = a->cap = 0; }
static void bz_norm(bz *a) { while (a->n && a->d[a->n - 1] == 0) a->n--; }
static void bz_set(bz *a, uint64_t v) { bz_reserve(a, 2); a->n = 0; if (v) { a->d[a->n++] = (uint32_t)v; if (v >> 32) a->d[a->n++] = (uint32_t)(v >> 32); } }
static void bz_copy(bz *a, const bz *b) { if (a == b) return; bz_reserve(a, b->n ? b->n : 1); memcpy(a->d, b->d, b->n * 4); a->n = b->n; }
static int bz_cmp(const bz *a, const bz *b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (size_t i = a->n; i-- > 0;) if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}
static void bz_add(bz *r, const bz *a, const bz *b) {
    if (a->n < b->n) { const bz *t = a; a = b; b = t; }
    size_t n = a->n;
    bz_reserve(r, n + 1);
    uint64_t c = 0;
    for (size_t i = 0; i < n; i++) { uint64_t s = c + a->d[i] + (i < b->n ? b->d[i] : 0); r->d[i] = (uint32_t)s; c = s >> 32; }
    r->n = n; if (c) r->d[r->n++] = (uint32_t)c;
}
/* r = a - b, a >= b */
static void bz_sub(bz *r, const bz *a, const bz *b) {
    bz_reserve(r, a->n ? a->n : 1);
    int64_t br = 0;
    for (size_t i = 0; i < a->n; i++) {
        int64_t s = (int64_t)a->d[i] - (i < b->n ? b->d[i] : 0) - br;
        if (s < 0) { s += (int64_t)1 << 32; br = 1; } else br = 0;
        r->d[i] = (uint32_t)s;
    }
    r->n = a->n; bz_norm(r);
}
static void bz_mul_small(bz *r, const bz *a, uint32_t m) {
    bz_reserve(r, a->n + 1);
    uint64_t c = 0;
    for (size_t i = 0; i < a->n; i++) { uint64_t p = (uint64_t)a->d[i] * m + c; r->d[i] = (uint32_t)p; c = p >> 32; }
    r->n = a->n; if (c) r->d[r->n++] = (uint32_t)c;
}
static void bz_shl_bits(bz *r, const bz *a, unsigned bits) {   /* r = a << bits */
    if (!a->n) { r->n = 0; return; }
    unsigned ls = bits / 32, bs = bits % 32;
    bz_reserve(r, a->n + ls + 1);
    if (bs) {
        uint32_t carry = 0;
        for (size_t i = a->n; i-- > 0;) { uint32_t v = a->d[i]; r->d[i + ls + 1] = (v >> (32 - bs)) | carry; carry = v << bs; }
        r->d[ls] = carry;
    } else {
        for (size_t i = a->n; i-- > 0;) r->d[i + ls] = a->d[i];
        r->d[a->n + ls] = 0;
    }
    for (unsigned i = 0; i < ls; i++) r->d[i] = 0;
    r->n = a->n + ls + 1; bz_norm(r);
}
static void bz_shr_bits(bz *r, const bz *a, size_t bits) {
    size_t ls = bits / 32; unsigned bs = bits % 32;
    if (ls >= a->n) { r->n = 0; return; }
    size_t n = a->n - ls;
    bz_reserve(r, n);
    for (size_t i = 0; i < n; i++) {
        uint32_t v = a->d[i + ls] >> bs;
        if (bs && i + ls + 1 < a->n) v |= a->d[i + ls + 1] << (32 - bs);
        r->d[i] = v;
    }
    r->n = n; bz_norm(r);
}
static void bz_shl_limbs(bz *r, const bz *a, size_t k) { bz_shl_bits(r, a, (unsigned)(k * 32)); }

/* schoolbook */
static void bz_mul_school(bz *r, const bz *a, const bz *b) {
    if (!a->n || !b->n) { r->n = 0; return; }
    size_t tn = a->n + b->n;
    bz tmp = {0};
    bz *out = r;
    if (r == a || r == b) out = &tmp;
    bz_reserve(out, tn + 1);
    memset(out->d, 0, (tn + 1) * 4);
    for (size_t i = 0; i < b->n; i++) {
        uint64_t c = 0; uint32_t m = b->d[i];
        if (!m) continue;
        for (size_t j = 0; j < a->n; j++) { uint64_t p = (uint64_t)a->d[j] * m + out->d[i + j] + c; out->d[i + j] = (uint32_t)p; c = p >> 32; }
        size_t k = i + a->n;
        while (c) { uint64_t p = out->d[k] + c; out->d[k] = (uint32_t)p; c = p >> 32; k++; }
    }
    out->n = tn; bz_norm(out);
    if (out != r) { bz_copy(r, out); bz_free(out); }
}

#define KARA_THRESH 28
static int bz_threads = 1;          /* threads allowed for large multiplications */
static int bz_par_depth = 0;
static void bz_mul(bz *r, const bz *a, const bz *b);
typedef struct { bz *r; const bz *a, *b; } muljob;
static void *muljob_run(void *p) { muljob *j = p; bz_mul(j->r, j->a, j->b); return 0; }

static void bz_mul(bz *r, const bz *a, const bz *b);

static void bz_slice(bz *v, const bz *a, size_t off, size_t n) {
    v->d = 0; v->n = 0; v->cap = 0;
    if (off >= a->n) return;
    size_t m = a->n - off; if (m > n) m = n;
    bz_reserve(v, m ? m : 1);
    memcpy(v->d, a->d + off, m * 4);
    v->n = m; bz_norm(v);
}
static void bz_mul(bz *r, const bz *a, const bz *b) {
    if (a->n < KARA_THRESH || b->n < KARA_THRESH) { bz_mul_school(r, a, b); return; }
    size_t m = (a->n > b->n ? a->n : b->n) / 2;
    bz a0 = {0}, a1 = {0}, b0 = {0}, b1 = {0};
    bz_slice(&a0, a, 0, m); bz_slice(&a1, a, m, a->n);
    bz_slice(&b0, b, 0, m); bz_slice(&b1, b, m, b->n);
    bz z0 = {0}, z1 = {0}, z2 = {0}, sa = {0}, sb = {0}, t = {0}, s1 = {0};
    if (bz_threads > 1 && bz_par_depth == 0 && a->n + b->n > 800) {
        bz_par_depth = 1;
        pthread_t th0, th1;
        muljob j0 = { &z0, &a0, &b0 }, j2 = { &z2, &a1, &b1 };
        pthread_create(&th0, 0, muljob_run, &j0);
        pthread_create(&th1, 0, muljob_run, &j2);
        bz_add(&sa, &a0, &a1);
        bz_add(&sb, &b0, &b1);
        bz_mul(&z1, &sa, &sb);
        pthread_join(th0, 0);
        pthread_join(th1, 0);
        bz_par_depth = 0;
    } else {
        bz_mul(&z0, &a0, &b0);
        bz_mul(&z2, &a1, &b1);
        bz_add(&sa, &a0, &a1);
        bz_add(&sb, &b0, &b1);
        bz_mul(&z1, &sa, &sb);
    } if (a->n==55 && b->n==55) { FILE *f=fopen("/tmp/z1p.hex","w"); if(!z1.n) fprintf(f,"0"); for(size_t i=z1.n;i-- >0;) fprintf(f,"%08x", z1.d[i]); fprintf(f,"\n"); fclose(f); f=fopen("/tmp/sa.hex","w"); for(size_t i=sa.n;i-- >0;) fprintf(f,"%08x", sa.d[i]); fclose(f); f=fopen("/tmp/sb2.hex","w"); for(size_t i=sb.n;i-- >0;) fprintf(f,"%08x", sb.d[i]); fclose(f); }
    bz_sub(&z1, &z1, &z0);
    bz_sub(&z1, &z1, &z2);
    bz_shl_limbs(&t, &z2, 2 * m);
    bz_shl_limbs(&s1, &z1, m);
    bz_add(&t, &t, &s1);
    bz_add(&t, &t, &z0);
    if (a->n==55 && b->n==55) {
        FILE *f;
        #define DMP(name, v) f=fopen(name,"w"); if(!(v).n) fprintf(f,"0"); for(size_t i=(v).n;i-- >0;) fprintf(f,"%08x", (v).d[i]); fprintf(f,"\n"); fclose(f);
        DMP("/tmp/z0.hex", z0); DMP("/tmp/z1.hex", z1); DMP("/tmp/z2.hex", z2);
        DMP("/tmp/a0.hex", a0); DMP("/tmp/a1.hex", a1); DMP("/tmp/b0.hex", b0); DMP("/tmp/b1.hex", b1);
        DMP("/tmp/kt.hex", t);
    }
    bz_copy(r, &t);
    bz_free(&a0); bz_free(&a1); bz_free(&b0); bz_free(&b1);
    bz_free(&z0); bz_free(&z1); bz_free(&z2); bz_free(&sa); bz_free(&sb); bz_free(&t); bz_free(&s1);
}

/* ---------------- division (schoolbook Knuth D) for small needs and exactness checks ---------------- */
static void bz_divmod_small(bz *q, const bz *a, uint32_t dv, uint32_t *rem) {
    bz_reserve(q, a->n ? a->n : 1);
    uint64_t r = 0;
    for (size_t i = a->n; i-- > 0;) { uint64_t cur = (r << 32) | a->d[i]; q->d[i] = (uint32_t)(cur / dv); r = cur % dv; }
    q->n = a->n; bz_norm(q);
    if (rem) *rem = (uint32_t)r;
}

/* bit length */
static size_t bz_bits(const bz *a) { if (!a->n) return 0; return (a->n - 1) * 32 + (32 - __builtin_clz(a->d[a->n - 1])); }

/* Newton reciprocal: returns x ~ floor(2^(2n) / b) where n = bits(b), with small error.
 * Simpler interface: bz_recip(x, b, prec_bits): x ~ 2^prec_bits / b. */
static void bz_recip(bz *x, const bz *b, size_t prec) {
    /* start from double precision */
    size_t bb = bz_bits(b);
    /* initial approximation using top limbs as double */
    double top = 0;
    for (size_t i = 0; i < 3; i++) { if (b->n > i) top = top * 4294967296.0 + b->d[b->n - 1 - i]; else top *= 4294967296.0; }
    size_t topbits = bb - (b->n >= 3 ? 0 : 0);
    (void)topbits;
    /* b ~ top * 2^(bb - 96) if b->n >= 3, else bb - 32*b->n */
    double bexp = b->n >= 3 ? 32.0 * (double)(b->n - 3) : 0.0;
    double approx = 1.0 / top;   /* ~ 1 / (b / 2^bexp) = 2^bexp / b */
    /* x = approx * 2^(prec - bexp) */
    double scale_exp = (double)prec - bexp;
    /* build x as integer: approx * 2^scale_exp */
    bz t = {0};
    {
        int e; double m = frexp(approx, &e);
        uint64_t mant = (uint64_t)(m * 18446744073709551616.0);
        bz_set(&t, mant);
        long sh = (long)e - 64 + (long)scale_exp;
        if (sh > 0) bz_shl_bits(&t, &t, (unsigned)sh);
        else if (sh < 0) bz_shr_bits(&t, &t, (size_t)(-sh));
        if (!t.n) bz_set(&t, 1);
    }
    bz_copy(x, &t); if(0)fprintf(stderr,"recip init xbits=%zu prec=%zu bbits=%zu\n", bz_bits(x), prec, bz_bits(b));
    { FILE *f=fopen("/tmp/rb.hex","w"); for(size_t i=b->n;i-- >0;) fprintf(f,"%08x", b->d[i]); fclose(f);
      f=fopen("/tmp/rx.hex","w"); for(size_t i=x->n;i-- >0;) fprintf(f,"%08x", x->d[i]); fclose(f); if(0)fprintf(stderr,"recip dump\n"); }
    /* iterate: x = x * (2^(prec+1) - b*x) >> prec   (Newton for reciprocal) */
    bz bx = {0}, two = {0}, diff = {0}, nx = {0};
    for (int it = 0; it < 80; it++) { if(0)fprintf(stderr,"recip it %d xbits %zu\n", it, bz_bits(x));
        bz_mul(&bx, b, x); if (it<1) { if(0)fprintf(stderr," bxbits=%zu\n", bz_bits(&bx)); FILE *f=fopen("/tmp/bx.hex","w"); for(size_t i=bx.n;i-- >0;) fprintf(f,"%08x", bx.d[i]); fclose(f); if(0)fprintf(stderr,"bx dump\n"); }
        bz_set(&two, 1); bz_shl_bits(&two, &two, (unsigned)(prec + 1));
        if (bz_cmp(&two, &bx) <= 0) { bz_copy(x, x); /* overshoot handled below */ diff.n = 0; }
        else bz_sub(&diff, &two, &bx);
        if (!diff.n) { bz_shr_bits(x, x, 1); if (!x->n) bz_set(x, 1); continue; }
        bz_mul(&nx, x, &diff);
        bz_shr_bits(&nx, &nx, prec); if(it<4) fprintf(stderr," nxbits=%zu diffbits=%zu twobits=%zu cmp=%d\n", bz_bits(&nx), bz_bits(&diff), bz_bits(&two), bz_cmp(&two,&bx));
        /* check convergence */
        bz dd = {0};
        if (bz_cmp(&nx, x) >= 0) bz_sub(&dd, &nx, x); else bz_sub(&dd, x, &nx);
        int done = bz_bits(&dd) <= 2;
        bz_copy(x, &nx);
        bz_free(&dd);
        if (done) break;
    }
    bz_free(&t); bz_free(&bx); bz_free(&two); bz_free(&diff); bz_free(&nx);
}

/* q = floor(a / b) using reciprocal. Falls back to schoolbook for small sizes. */
static void bz_divmod(bz *q, bz *rem, const bz *a, const bz *b);
static void bz_div_school(bz *q, bz *rem, const bz *a, const bz *b) {
    /* binary long division, simple and reliable for small sizes */
    bz r = {0}, qq = {0};
    size_t bits = bz_bits(a);
    bz_reserve(&qq, a->n + 1); memset(qq.d, 0, (a->n + 1) * 4); qq.n = a->n + 1;
    for (size_t i = bits; i-- > 0;) {
        bz_shl_bits(&r, &r, 1);
        if ((a->d[i / 32] >> (i % 32)) & 1) { if (!r.n) { bz_set(&r, 1); } else r.d[0] |= 1; }
        if (bz_cmp(&r, b) >= 0) { bz_sub(&r, &r, b); qq.d[i / 32] |= 1u << (i % 32); }
    }
    bz_norm(&qq);
    { bz c={0}; bz_mul(&c,&qq,b); bz_add(&c,&c,&r); fprintf(stderr,"internal ok=%d qbits=%zu rbits=%zu\n", bz_cmp(&c,a)==0, bz_bits(&qq), bz_bits(&r)); bz_free(&c);} if (q) bz_copy(q, &qq);
    if (rem) bz_copy(rem, &r);
    bz_free(&r); bz_free(&qq);
}
static void bz_divmod_knuth(bz *q, bz *rem, const bz *a, const bz *b);
static void bz_divmod(bz *q, bz *rem, const bz *a, const bz *b) {
    if (b->n < 40 || a->n < 80) { bz_divmod_knuth(q, rem, a, b); return; }
    size_t ab = bz_bits(a), bb = bz_bits(b);
    if (ab < bb) { if (q) q->n = 0; if (rem) bz_copy(rem, a); return; }
    size_t prec = ab + 64;
    bz x = {0}, t = {0}, r = {0}, qq = {0};
    bz_recip(&x, b, prec);
    bz_mul(&t, a, &x);
    bz_shr_bits(&qq, &t, prec);
    bz_mul(&t, &qq, b);
    int guard = 0;
    while (bz_cmp(&t, a) > 0 && guard++ < 100000) { bz one = {0}; bz_set(&one, 1); bz_sub(&qq, &qq, &one); bz_free(&one); bz_mul(&t, &qq, b); }
    bz_sub(&r, a, &t);
    guard = 0;
    while (bz_cmp(&r, b) >= 0 && guard++ < 100000) { bz one = {0}; bz_set(&one, 1); bz_add(&qq, &qq, &one); bz_free(&one); bz_sub(&r, &r, b); }
    if (q) bz_copy(q, &qq);
    if (rem) bz_copy(rem, &r);
    bz_free(&x); bz_free(&t); bz_free(&r); bz_free(&qq);
}
static void bz_divmod_knuth(bz *q, bz *rem, const bz *a, const bz *b) {
    /* Knuth TAOCP 4.3.1 algorithm D */
    if (!b->n) { fprintf(stderr, "div0\n"); exit(1); }
    if (b->n == 1) {
        uint32_t rm; bz qq = {0};
        bz_divmod_small(&qq, a, b->d[0], &rm);
        if (q) bz_copy(q, &qq);
        if (rem) bz_set(rem, rm);
        bz_free(&qq); return;
    }
    if (bz_cmp(a, b) < 0) { if (q) q->n = 0; if (rem) bz_copy(rem, a); return; }
    size_t n = b->n, m = a->n - n;
    int sh = __builtin_clz(b->d[n - 1]);
    bz vn = {0}, un = {0}, qq = {0};
    bz_reserve(&vn, n); vn.n = n;
    bz_reserve(&un, a->n + 2); memset(un.d, 0, (a->n + 2) * 4); un.n = a->n + 1;
    if (sh) {
        for (size_t i = n - 1; i > 0; i--) vn.d[i] = (b->d[i] << sh) | (b->d[i - 1] >> (32 - sh));
        vn.d[0] = b->d[0] << sh;
        un.d[a->n] = a->d[a->n - 1] >> (32 - sh);
        for (size_t i = a->n - 1; i > 0; i--) un.d[i] = (a->d[i] << sh) | (a->d[i - 1] >> (32 - sh));
        un.d[0] = a->d[0] << sh;
    } else {
        memcpy(vn.d, b->d, n * 4); memcpy(un.d, a->d, a->n * 4); un.d[a->n] = 0;
    }
    bz_reserve(&qq, m + 1); memset(qq.d, 0, (m + 1) * 4); qq.n = m + 1;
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
        int64_t sv = (int64_t)un.d[jj + n] - (int64_t)carry - borrow;
        un.d[jj + n] = (uint32_t)sv;
        if (sv < 0) {
            qh--;
            uint64_t c = 0;
            for (size_t i = 0; i < n; i++) { uint64_t t = (uint64_t)un.d[jj + i] + vn.d[i] + c; un.d[jj + i] = (uint32_t)t; c = t >> 32; }
            un.d[jj + n] = (uint32_t)(un.d[jj + n] + c);
        }
        qq.d[jj] = (uint32_t)qh;
    }
    bz rr = {0}; bz_reserve(&rr, n); rr.n = n;
    if (sh) { for (size_t i = 0; i + 1 < n; i++) rr.d[i] = (un.d[i] >> sh) | (un.d[i + 1] << (32 - sh)); rr.d[n - 1] = un.d[n - 1] >> sh; }
    else memcpy(rr.d, un.d, n * 4);
    bz_norm(&rr); bz_norm(&qq);
    if (q) bz_copy(q, &qq);
    if (rem) bz_copy(rem, &rr);
    bz_free(&vn); bz_free(&un); bz_free(&qq); bz_free(&rr);
}

/* integer square root: Newton inverse square root using multiplications, then adjust to floor. */
static double nowdbg(void){struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec+ts.tv_nsec*1e-9;}
static void bz_sqrt(bz *s, const bz *a) {
    if (!a->n) { s->n = 0; return; }
    size_t bits = bz_bits(a);
    /* y ~ 1/sqrt(a) scaled by 2^prec */
    size_t prec = bits + 64;
    double top = 0;
    size_t cnt = a->n >= 2 ? 2 : 1;
    for (size_t i = 0; i < cnt; i++) top = top * 4294967296.0 + a->d[a->n - 1 - i];
    double tb = 32.0 * (double)(a->n - cnt); /* a = top * 2^tb */
    double inv = 1.0 / sqrt(top);           /* 1/sqrt(top) = 2^(tb/2) / sqrt(a) */
    bz y = {0};
    {
        int e; double m = frexp(inv, &e);
        uint64_t mant = (uint64_t)(m * 18446744073709551616.0);
        bz_set(&y, mant);
        long sh = (long)e - 64 + (long)prec - (long)floor(tb / 2.0);
        if (sh > 0) bz_shl_bits(&y, &y, (unsigned)sh); else if (sh < 0) bz_shr_bits(&y, &y, (size_t)(-sh));
        if (!y.n) bz_set(&y, 1);
    }
    bz y2 = {0}, ay2 = {0}, three = {0}, diff = {0}, ny = {0};
    for (int it = 0; it < 40; it++) { {struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); if(0)fprintf(stderr,"isqrt it %d ybits %zu t=%.3f\n", it, bz_bits(&y), ts.tv_sec+ts.tv_nsec*1e-9);}
        double _t0=nowdbg(); bz_mul(&y2, &y, &y); double _t1=nowdbg();
        bz_mul(&ay2, a, &y2); double _t2=nowdbg();
        bz_set(&three, 3); bz_shl_bits(&three, &three, (unsigned)(2 * prec));
        if (bz_cmp(&three, &ay2) <= 0) { bz_shr_bits(&y, &y, 1); continue; }
        bz_sub(&diff, &three, &ay2);
        bz_mul(&ny, &y, &diff); double _t3=nowdbg(); if(it==5) if(0)fprintf(stderr,"parts %.3f %.3f %.3f\n", _t1-_t0, _t2-_t1, _t3-_t2);
        bz_shr_bits(&ny, &ny, 2 * prec + 1);
        bz dd = {0};
        if (bz_cmp(&ny, &y) >= 0) bz_sub(&dd, &ny, &y); else bz_sub(&dd, &y, &ny);
        int done = bz_bits(&dd) <= 2;
        bz_copy(&y, &ny);
        bz_free(&dd);
        if (done && it > 2) break;
    }
    bz x = {0};
    bz_mul(&x, a, &y);
    bz_shr_bits(&x, &x, prec);
    bz t = {0};
    for (int k = 0; k < 8; k++) {
        bz_mul(&t, &x, &x);
        if (bz_cmp(&t, a) <= 0) break;
        bz one = {0}; bz_set(&one, 1); bz_sub(&x, &x, &one); bz_free(&one);
    }
    for (int k = 0; k < 8; k++) {
        bz yy = {0}, one = {0}; bz_set(&one, 1); bz_add(&yy, &x, &one); bz_mul(&t, &yy, &yy);
        int more = bz_cmp(&t, a) <= 0;
        if (more) bz_copy(&x, &yy);
        bz_free(&yy); bz_free(&one);
        if (!more) break;
    }
    bz_copy(s, &x);
    bz_free(&y); bz_free(&y2); bz_free(&ay2); bz_free(&three); bz_free(&diff); bz_free(&ny); bz_free(&x); bz_free(&t);
}
