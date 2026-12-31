#include <stdio.h>
#include <stdlib.h>
#include "chud.h"
int main(int argc, char **argv) {
    size_t n = argc > 1 ? (size_t)atol(argv[1]) : 100000;
    int th = argc > 2 ? atoi(argv[2]) : 1;
    double secs = 0;
    char *p = chud_pi(n, th, &secs);
    if (!p) { fprintf(stderr, "failed\n"); return 1; }
    printf("digits=%zu threads=%d secs=%.3f digits_per_s=%.1f\n", n, th, secs, n / secs);
    free(p);
    return 0;
}
