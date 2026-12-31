/* chud.h - pi by the Chudnovsky series with binary splitting, parallel over top-level subtrees.
 * pi = 426880 * sqrt(10005) * Q / T. */
#include "bigz.h"
#include <pthread.h>
#include <sys/resource.h>
#include <math.h>

typedef struct { bz P, Q, T; } bs3;
typedef struct { bz P, Q, T; int neg; } bsn;

static void bs_leaf(bs3 *r, uint64_t a) {
    if (a == 0) { bz_set(&r->P, 1); bz_set(&r->Q, 1); }
    else {
        bz t = {0};
        bz_set(&r->P, 6 * a - 1);
        bz_set(&t, 2 * a - 1); bz_mul(&r->P, &r->P, &t);
        bz_set(&t, 6 * a - 5); bz_mul(&r->P, &r->P, &t);
        bz_set(&r->Q, a); bz_mul(&r->Q, &r->Q, &r->Q); bz_mul_small(&r->Q, &r->Q, (uint32_t)a);
        bz_set(&t, 10939058860032000ULL); bz_mul(&r->Q, &r->Q, &t);
        bz_free(&t);
    }
    bz t = {0};
    bz_set(&r->T, 545140134ULL); bz_mul_small(&r->T, &r->T, (uint32_t)a);
    bz_set(&t, 13591409); bz_add(&r->T, &r->T, &t);
    bz_mul(&r->T, &r->T, &r->P);
    bz_free(&t);
}

static void bs_combine(bsn *r, bsn *L, bsn *R) {
    bz t1 = {0}, t2 = {0};
    bz_mul(&r->P, &L->P, &R->P);
    bz_mul(&r->Q, &L->Q, &R->Q);
    bz_mul(&t1, &L->T, &R->Q);
    bz_mul(&t2, &L->P, &R->T);
    if (L->neg == R->neg) { bz_add(&r->T, &t1, &t2); r->neg = L->neg; }
    else if (bz_cmp(&t1, &t2) >= 0) { bz_sub(&r->T, &t1, &t2); r->neg = L->neg; }
    else { bz_sub(&r->T, &t2, &t1); r->neg = R->neg; }
    if (!r->T.n) r->neg = 0;
    bz_free(&t1); bz_free(&t2);
}

static void bs_range(bsn *r, uint64_t a, uint64_t b) {
    if (b - a == 1) {
        bs3 l = {0};
        bs_leaf(&l, a);
        r->P = l.P; r->Q = l.Q; r->T = l.T;
        r->neg = (a & 1) ? 1 : 0;
        return;
    }
    uint64_t m = a + (b - a) / 2;
    bsn L = {0}, R = {0};
    bs_range(&L, a, m);
    bs_range(&R, m, b);
    bs_combine(r, &L, &R);
    bz_free(&L.P); bz_free(&L.Q); bz_free(&L.T);
    bz_free(&R.P); bz_free(&R.Q); bz_free(&R.T);
}

typedef struct { uint64_t a, b; bsn r; } bsjob;
static void *bs_worker(void *p) { setpriority(PRIO_PROCESS, 0, 10); bsjob *j = p; bs_range(&j->r, j->a, j->b); return 0; }

static char *chud_pi(size_t ndigits, int threads, double *secs) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    double t0 = ts.tv_sec + ts.tv_nsec * 1e-9;
    size_t guard = 16;
    size_t digits = ndigits + guard;
    uint64_t terms = (uint64_t)(digits / 14.181647462725477) + 2;
    bz_threads = threads;
    if (threads < 1) threads = 1;
    if (threads > 4) threads = 4;
    if ((uint64_t)threads > terms) threads = (int)terms;
    bsjob jobs[4];
    pthread_t th[4];
    for (int i = 0; i < threads; i++) {
        jobs[i].a = terms * i / threads;
        jobs[i].b = terms * (i + 1) / threads;
        memset(&jobs[i].r, 0, sizeof jobs[i].r);
    }
    for (int i = 1; i < threads; i++) pthread_create(&th[i], 0, bs_worker, &jobs[i]);
    if(0)fprintf(stderr,"split start terms=%llu\n",(unsigned long long)terms); bs_worker(&jobs[0]); if(0)fprintf(stderr,"split done %.3f\n", ({struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); ts.tv_sec+ts.tv_nsec*1e-9;}) - t0);
    for (int i = 1; i < threads; i++) pthread_join(th[i], 0);
    bsn acc = jobs[0].r;
    for (int i = 1; i < threads; i++) {
        bsn c = {0};
        bs_combine(&c, &acc, &jobs[i].r);
        bz_free(&acc.P); bz_free(&acc.Q); bz_free(&acc.T);
        bz_free(&jobs[i].r.P); bz_free(&jobs[i].r.Q); bz_free(&jobs[i].r.T);
        acc = c;
    }
    bz A = {0}, S = {0}, ten = {0}, pw = {0};
    bz_set(&A, 10005);
    bz_set(&pw, 1);
    {
        bz base = {0}; bz_set(&base, 10);
        size_t e = 2 * digits;
        while (e) {
            if (e & 1) bz_mul(&pw, &pw, &base);
            e >>= 1;
            if (e) bz_mul(&base, &base, &base);
        }
        bz_free(&base);
    }
    bz_mul(&A, &A, &pw);
    if(0)fprintf(stderr,"sqrt start bits=%zu\n", bz_bits(&A)); bz_sqrt(&S, &A); { FILE *f=fopen("/tmp/S.hex","w"); for(size_t i=S.n;i-- >0;) fprintf(f,"%08x", S.d[i]); fclose(f); f=fopen("/tmp/T.hex","w"); for(size_t i=acc.T.n;i-- >0;) fprintf(f,"%08x", acc.T.d[i]); fclose(f); f=fopen("/tmp/P.hex","w"); for(size_t i=acc.P.n;i-- >0;) fprintf(f,"%08x", acc.P.d[i]); fclose(f); f=fopen("/tmp/Q.hex","w"); for(size_t i=acc.Q.n;i-- >0;) fprintf(f,"%08x", acc.Q.d[i]); fclose(f); f=fopen("/tmp/QUO.hex","w"); } if(0)fprintf(stderr,"sqrt done %.3f\n", ({struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); ts.tv_sec+ts.tv_nsec*1e-9;}) - t0);
    bz num = {0}, quo = {0};
    bz_mul(&num, &S, &acc.Q);
    bz_mul_small(&num, &num, 426880);
    if(0)fprintf(stderr,"div start\n"); bz_divmod(&quo, 0, &num, &acc.T); { FILE *f=fopen("/tmp/QUO.hex","w"); for(size_t i=quo.n;i-- >0;) fprintf(f,"%08x", quo.d[i]); fclose(f); if(0)fprintf(stderr,"neg=%d terms=%llu digits=%zu\n", acc.neg, (unsigned long long)terms, digits); } if(0)fprintf(stderr,"div done %.3f\n", ({struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); ts.tv_sec+ts.tv_nsec*1e-9;}) - t0);
    char *rev = malloc(digits + 32);
    size_t len = 0;
    bz q = {0}; bz_copy(&q, &quo);
    while (q.n) {
        uint32_t rem;
        bz nq = {0};
        bz_divmod_small(&nq, &q, 1000000000u, &rem);
        bz_copy(&q, &nq); bz_free(&nq);
        for (int k = 0; k < 9; k++) { rev[len++] = '0' + rem % 10; rem /= 10; }
    }
    while (len && rev[len - 1] == '0') len--;
    char *out = malloc(digits + 2);
    for (size_t i = 0; i < len; i++) out[i] = rev[len - 1 - i];
    out[len] = 0;
    if (len > ndigits) out[ndigits] = 0;
    free(rev);
    bz_free(&acc.P); bz_free(&acc.Q); bz_free(&acc.T);
    bz_free(&A); bz_free(&S); bz_free(&ten); bz_free(&pw); bz_free(&num); bz_free(&quo); bz_free(&q);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    if (secs) *secs = ts.tv_sec + ts.tv_nsec * 1e-9 - t0;
    return out;
}

