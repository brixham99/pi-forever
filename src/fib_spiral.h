/* Fibonacci squares and the golden spiral, continuing without a fixed end. */
#define FIB_WIN 48
#define FIB_EXACT_DIGITS 400

typedef struct {
    int index;          /* 1-based term: F1 = 1, F2 = 1, F3 = 2 */
    double x, y, side;  /* relative to the newest side */
} fib_sq;

static fib_sq fib_win[FIB_WIN];
static int fib_win_n = 0;
static int fib_terms = 0;          /* number of squares placed */
static double fib_progress = 0;    /* continuous term count */
static double fib_ratio = 1;       /* F_n / F_{n-1}, for n >= 2 */
static double fib_bminx, fib_bminy, fib_bmaxx, fib_bmaxy;

/* Exact decimal of recent terms, little-endian base 1e9. */
static uint32_t *fib_a, *fib_b;
static int fib_an, fib_bn, fib_cap;
static int fib_exact_ok = 1;

static void fib_reserve(int need) {
    if (need <= fib_cap) return;
    int nc = fib_cap ? fib_cap * 2 : 32;
    while (nc < need) nc *= 2;
    fib_a = realloc(fib_a, (size_t)nc * sizeof(uint32_t));
    fib_b = realloc(fib_b, (size_t)nc * sizeof(uint32_t));
    fib_cap = nc;
}

static void fib_exact_reset(void) {
    fib_reserve(4);
    fib_a[0] = 1; fib_an = 1; /* F1 */
    fib_b[0] = 1; fib_bn = 1; /* F2 */
    fib_exact_ok = 1;
}

static void fib_exact_step(void) {
    if (!fib_exact_ok) return;
    /* next = fib_a + fib_b, then shift: a = old b, b = next */
    int n = fib_an > fib_bn ? fib_an : fib_bn;
    fib_reserve(n + 2);
    uint32_t *next = malloc((size_t)(n + 2) * sizeof(uint32_t));
    if (!next) { fib_exact_ok = 0; return; }
    uint64_t carry = 0;
    int nn = 0;
    for (int i = 0; i < n; i++) {
        uint64_t s = carry;
        if (i < fib_an) s += fib_a[i];
        if (i < fib_bn) s += fib_b[i];
        next[nn++] = (uint32_t)(s % 1000000000u);
        carry = s / 1000000000u;
    }
    if (carry) next[nn++] = (uint32_t)carry;
    int digits = (nn - 1) * 9;
    uint32_t top = next[nn - 1];
    while (top) { digits++; top /= 10; }
    if (digits > FIB_EXACT_DIGITS) {
        free(next);
        fib_exact_ok = 0;
        return;
    }
    memcpy(fib_a, fib_b, (size_t)fib_bn * sizeof(uint32_t));
    fib_an = fib_bn;
    memcpy(fib_b, next, (size_t)nn * sizeof(uint32_t));
    fib_bn = nn;
    free(next);
}

static void fib_format_exact(char *out, size_t n, const uint32_t *d, int dn) {
    if (dn <= 0) { snprintf(out, n, "0"); return; }
    char raw[FIB_EXACT_DIGITS + 16];
    int len = snprintf(raw, sizeof raw, "%u", d[dn - 1]);
    for (int i = dn - 2; i >= 0; i--) len += snprintf(raw + len, sizeof raw - (size_t)len, "%09u", d[i]);
    /* commas */
    int commas = (len - 1) / 3;
    if ((size_t)(len + commas + 1) > n) { snprintf(out, n, "%s", raw); return; }
    int o = 0;
    for (int i = 0; i < len; i++) {
        if (i && (len - i) % 3 == 0) out[o++] = ',';
        out[o++] = raw[i];
    }
    out[o] = 0;
}

static double fib_log10_term(int index) {
    /* log10(F_n) ~= n*log10(phi) - log10(sqrt(5)) */
    const double log10phi = 0.20898764024997873;
    const double log10sqrt5 = 0.3494850021680094;
    return (double)index * log10phi - log10sqrt5;
}

static void fib_label_term(char *out, size_t n, int index) {
    if (index <= 2) { snprintf(out, n, "1"); return; }
    if (fib_exact_ok && index == fib_terms) {
        fib_format_exact(out, n, fib_b, fib_bn);
        return;
    }
    if (fib_exact_ok && index == fib_terms - 1) {
        fib_format_exact(out, n, fib_a, fib_an);
        return;
    }
    double lg = fib_log10_term(index);
    int digits = (int)floor(lg) + 1;
    double mant = pow(10.0, lg - floor(lg));
    if (digits <= 15 && index < 70) {
        /* close enough to round to the integer for moderate terms if exact was dropped */
        double v = mant * pow(10.0, digits - 1);
        snprintf(out, n, "%.0f", v);
        return;
    }
    snprintf(out, n, "%.3f x 10^%d", mant, digits - 1);
}

static void fib_place(int i) {
    /* i is 0-based square index */
    double side;
    if (i == 0) side = 1;
    else if (i == 1) side = 1;
    else side = fib_ratio; /* will set after scaling; placeholder */
    (void)side;
    if (i == 0) {
        fib_bminx = 0; fib_bminy = 0; fib_bmaxx = 1; fib_bmaxy = 1;
        fib_win[0] = (fib_sq){ 1, 0, 0, 1 };
        fib_win_n = 1;
        fib_terms = 1;
        fib_ratio = 1;
        fib_exact_reset();
        return;
    }
    double factor;
    if (i == 1) factor = 1.0;
    else {
        /* current newest is F_i (1-based index i), next is F_{i+1}
           ratio F_{i+1}/F_i = fib_ratio after previous step? 
           After placing square i-1, newest side is F_i, fib_ratio = F_i / F_{i-1}.
           Next ratio F_{i+1}/F_i = 1 + 1/fib_ratio for i>=2. */
        double next_ratio = 1.0 + 1.0 / fib_ratio;
        factor = 1.0 / next_ratio; /* F_i / F_{i+1} */
        fib_ratio = next_ratio;
    }
    for (int k = 0; k < fib_win_n; k++) {
        fib_win[k].x *= factor;
        fib_win[k].y *= factor;
        fib_win[k].side *= factor;
    }
    fib_bminx *= factor; fib_bminy *= factor; fib_bmaxx *= factor; fib_bmaxy *= factor;

    double x, y, s = 1.0; /* newest side is 1 after scaling */
    if (i == 1) {
        x = fib_bmaxx; y = fib_bminy;
        fib_bmaxx = x + s;
    } else {
        int d = (i - 1) % 4;
        if (d == 0) { x = fib_bmaxx; y = fib_bminy; fib_bmaxx = x + s; }
        else if (d == 1) { x = fib_bminx; y = fib_bmaxy; fib_bmaxy = y + s; }
        else if (d == 2) { x = fib_bminx - s; y = fib_bminy; fib_bminx = x; }
        else { x = fib_bminx; y = fib_bminy - s; fib_bminy = y; }
    }
    if (fib_win_n == FIB_WIN) {
        memmove(fib_win, fib_win + 1, (FIB_WIN - 1) * sizeof(fib_sq));
        fib_win_n--;
    }
    fib_win[fib_win_n++] = (fib_sq){ i + 1, x, y, s };
    fib_terms = i + 1;
    if (i >= 2) fib_exact_step();
}

static void fib_reset(void) {
    fib_win_n = 0;
    fib_terms = 0;
    fib_progress = 1.0; /* start with the first square */
    fib_ratio = 1;
    fib_place(0);
}

static double fib_terms_per_sec(void) {
    if (era_full()) return 2.0;
    if (era <= 1) return 0.50;
    if (era == 2) return 0.65;
    if (era == 3) return 0.80;
    if (era == 4) return 1.00;
    if (era == 5) return 1.25;
    if (era == 6) return 1.55;
    return 1.80;
}

static void fib_update(double dt) {
    if (fib_terms == 0) fib_reset();
    if (dt <= 0) return;
    if (dt > 0.25) dt = 0.25;
    fib_progress += fib_terms_per_sec() * dt;
    int want = (int)floor(fib_progress);
    if (want < 1) want = 1;
    /* Bound work per frame so a long pause cannot stall the frame. */
    int steps = 0;
    while (fib_terms < want && steps < 8) {
        fib_place(fib_terms);
        steps++;
    }
    if (fib_terms < want) fib_progress = (double)fib_terms;
}

static void draw_golden_spiral(const snap *s, float t) {
    draw_background(t, 0);
    if (fib_terms == 0) fib_reset();
    int nshow = fib_win_n;
    float minx = (float)fib_bminx, miny = (float)fib_bminy;
    float maxx = (float)fib_bmaxx, maxy = (float)fib_bmaxy;
    float bw = dash_on ? 700 : 980, bh = 430;
    float target = fminf(bw / fmaxf(0.001f, maxx - minx), bh / fmaxf(0.001f, maxy - miny));
    static float cam = 0;
    static float cam_t = -1;
    float dt = cam_t < 0 ? 0 : t - cam_t;
    cam_t = t;
    if (cam <= 0 || dt < 0 || dt > 1) cam = target;
    else {
        if (dt > 0.25f) dt = 0.25f;
        float e = 1.0f - expf(-dt / 0.35f);
        cam = expf(logf(cam) + (logf(target) - logf(cam)) * e);
    }
    if (cam > target) cam = target; /* never let the spiral spill past the frame while zooming out */
    float cx = dash_on ? 430 : 600;
    float ox = cx - (minx + maxx) * 0.5f * cam;
    float oy = 410 - (miny + maxy) * 0.5f * cam;

    for (int i = 0; i < nshow; i++) {
        const fib_sq *q = &fib_win[i];
        float px = ox + (float)q->x * cam;
        float py = oy + (float)q->y * cam;
        float sz = (float)q->side * cam;
        if (sz < 0.6f) continue;
        float fade = clampf(sz / 18.0f, 0.12f, 1.0f);
        cv_rect(&C, px, py, sz, sz, dcol(q->index % 10, 0.28f * fade));
        if (sz > 2.0f) cv_rrect_line(&C, px, py, sz, sz, 1, fminf(2.0f, sz * 0.04f), rgb(0xffffff, 0.70f * fade));
        if (sz > 26.0f) {
            char lab[48];
            fib_label_term(lab, sizeof lab, q->index);
            float ts = sz > 90 ? 30 : sz > 48 ? 20 : 14;
            if (text_width(lab, ts) < sz * 0.86f)
                cv_text_center(&C, px + sz * 0.5f, py + sz * 0.55f, lab, ts, rgb(0xffffff, 0.95f * fade));
        }
    }
    for (int i = 0; i < nshow; i++) {
        const fib_sq *q = &fib_win[i];
        float px = ox + (float)q->x * cam;
        float py = oy + (float)q->y * cam;
        float sz = (float)q->side * cam;
        if (sz < 1.2f) continue;
        int k = (q->index - 1) % 4;
        float acx, acy, a0, a1;
        if (k == 0) { acx = px + sz; acy = py + sz; a0 = 3.14159265f; a1 = 4.71238898f; }
        else if (k == 1) { acx = px; acy = py + sz; a0 = 4.71238898f; a1 = 6.2831853f; }
        else if (k == 2) { acx = px; acy = py; a0 = 0; a1 = 1.5707963f; }
        else { acx = px + sz; acy = py; a0 = 1.5707963f; a1 = 3.14159265f; }
        float fade = clampf(sz / 14.0f, 0.15f, 1.0f);
        cv_arc(&C, acx, acy, sz, fmaxf(1.5f, sz * 0.035f), a0, a1, rgb(0xffe08a, 0.95f * fade));
    }

    char latest[96], line[160];
    fib_label_term(latest, sizeof latest, fib_terms);
    double lg = fib_log10_term(fib_terms);
    int digits = fib_terms <= 1 ? 1 : (int)floor(lg) + 1;
    if (strlen(latest) > 28) {
        double mant = pow(10.0, lg - floor(lg));
        snprintf(line, sizeof line, "F%d = %.4f x 10^%d", fib_terms, mant, digits - 1);
    } else
        snprintf(line, sizeof line, "F%d = %s", fib_terms, latest);
    cv_text_center(&C, cx, 118, "Fibonacci squares and the golden spiral", 32, rgb(0xffffff, 0.95f));
    cv_text_center(&C, cx, 154, line, 28, rgb(0xfff1a8, 0.98f));
    if (!fib_exact_ok || strlen(latest) > 18) {
        char dig[80];
        snprintf(dig, sizeof dig, "a number with %d digits", digits);
        cv_text_center(&C, cx, 184, dig, 20, rgb(0xc9d6ff, 0.9f));
    } else {
        cv_text_center(&C, cx, 184, "each square's side is the next Fibonacci number", 20, rgb(0xc9d6ff, 0.85f));
    }
    (void)s;
}

static void draw_ratios(const snap *s, float t) {
    draw_background(t, 0);
    if (fib_terms == 0) fib_reset();
    float cx = dash_on ? 460 : 640;
    cv_text_center(&C, cx, 104, "Neighbouring Fibonacci numbers get closer to phi", 34, rgb(0xffffff, 0.95f));
    cv_text_center(&C, cx, 138, "phi = 1.6180339887...", 26, rgb(0xfff1a8, 0.95f));
    float left = dash_on ? 80 : 180;
    cv_text(&C, left, 178, "terms", 22, rgb(0xaebcff, 1));
    cv_text(&C, left + 280, 178, "ratio", 22, rgb(0xaebcff, 1));
    cv_text(&C, left + 560, 178, "how close to phi", 22, rgb(0xaebcff, 1));

    int newest = fib_terms;
    int rows = 12;
    int first = newest - rows + 1;
    if (first < 2) first = 2;
    int shown_rows = newest - first + 1;
    if (shown_rows < 0) shown_rows = 0;

    /* Walk ratios from F2/F1 up to the first displayed row, using the stable recurrence. */
    double q = 1.0; /* F2/F1 */
    for (int n = 3; n < first; n++) q = 1.0 + 1.0 / q;
    for (int r = 0; r < shown_rows; r++) {
        int n = first + r; /* ratio F_n / F_{n-1} */
        if (n > 2) q = 1.0 + 1.0 / q;
        double err = fabs(q - 1.618033988749895);
        float y = 214 + r * 36;
        char buf[96];
        snprintf(buf, sizeof buf, "F%d / F%d", n, n - 1);
        cv_text(&C, left, y, buf, 26, rgb(0xffffff, 0.95f));
        snprintf(buf, sizeof buf, "%.10f", q);
        cv_text(&C, left + 280, y, buf, 26, dcol(r % 10, 1));
        if (err < 1e-10) snprintf(buf, sizeof buf, "< 0.0000000001");
        else snprintf(buf, sizeof buf, "%.10f", err);
        cv_text(&C, left + 560, y, buf, 26, rgb(0xc9d6ff, 0.95f));
    }
    (void)s; (void)t;
}
