/* Decimal digits of the golden ratio phi = (1 + sqrt(5)) / 2.
 * Returns a string of ndigits digits, starting with the leading 1 (no decimal point).
 * Uses extra guard digits so the last published digit is safe. */
static char *phi_digits(size_t ndigits, double *secs) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    double t0 = ts.tv_sec + ts.tv_nsec * 1e-9;
    size_t guard = 12;
    size_t digits = ndigits + guard;
    bz five = {0}, pw = {0}, A = {0}, S = {0}, one = {0}, sum = {0}, quo = {0};
    bz_set(&five, 5);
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
    bz_mul(&A, &five, &pw);
    bz_sqrt(&S, &A);                 /* floor(sqrt(5) * 10^digits) */
    bz ten = {0}; bz_set(&ten, 10);
    bz scale = {0}; bz_set(&scale, 1);
    for (size_t i = 0; i < digits; i++) bz_mul(&scale, &scale, &ten);
    bz_add(&sum, &scale, &S);         /* (1 + sqrt(5)) * 10^digits */
    bz_divmod_small(&quo, &sum, 2, 0);
    char *rev = malloc(digits + 32);
    size_t len = 0;
    bz q = {0}; bz_copy(&q, &quo);
    while (q.n) {
        uint32_t rem;
        bz nq = {0};
        bz_divmod_small(&nq, &q, 1000000000u, &rem);
        bz_copy(&q, &nq); bz_free(&nq);
        for (int k = 0; k < 9; k++) { rev[len++] = (char)('0' + rem % 10); rem /= 10; }
    }
    while (len && rev[len - 1] == '0') len--;
    char *out = malloc(digits + 2);
    for (size_t i = 0; i < len; i++) out[i] = rev[len - 1 - i];
    out[len] = 0;
    if (len > ndigits) out[ndigits] = 0;
    free(rev);
    bz_free(&five); bz_free(&pw); bz_free(&A); bz_free(&S); bz_free(&one);
    bz_free(&sum); bz_free(&quo); bz_free(&ten); bz_free(&scale); bz_free(&q);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    if (secs) *secs = ts.tv_sec + ts.tv_nsec * 1e-9 - t0;
    return out;
}
