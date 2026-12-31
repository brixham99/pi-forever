#include "pi_gen.h"
#include <time.h>
static double now(void){struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9;}
int main(int argc, char **argv) {
    long want = argc > 1 ? atol(argv[1]) : 10000;
    const char *out = argc > 2 ? argv[2] : NULL;
    FILE *f = out ? fopen(out, "w") : NULL;
    spigot s; spigot_init(&s);
    double t0 = now(), tl = t0; long last = 0;
    while ((long)s.produced < want) {
        int d = spigot_step(&s);
        if (d >= 0) {
            if (d > 9 || d < 0) fprintf(stderr, "bad digit %d at %llu\n", d, (unsigned long long)s.produced);
            if (f) { fputc('0' + d, f); if (s.produced == 1) fputc('.', f); }
            if (s.produced % 100000 == 0) { double t = now(); fprintf(stderr, "%llu digits, %.1f s total, %.0f digits/s recent, state %.2f MB, bits q=%zu t=%zu\n", (unsigned long long)s.produced, t - t0, (s.produced - last) / (t - tl), spigot_bytes(&s) / 1048576.0, s.q.n * 32, s.t.n*32); tl = t; last = s.produced; }
        }
    }
    if (f) { fputc('\n', f); fclose(f); }
    fprintf(stderr, "done %llu digits in %.2f s, steps %llu, state %.2f MB\n", (unsigned long long)s.produced, now() - t0, (unsigned long long)s.steps, spigot_bytes(&s) / 1048576.0);
    return 0;
}
