/* Prime Numbers subject: intro, vortex stream, Ulam spiral, gaps, dashboard. */
static primes_gen PG;

static uint64_t vortex_get_prime(uint64_t index1) {
    pr_item it;
    if (!PG.ready) return 0;
    pthread_mutex_lock(&PG.mx);
    int ok = primes_get(&PG, index1, &it);
    pthread_mutex_unlock(&PG.mx);
    return ok ? it.p : 0;
}

static int prime_is(uint64_t n) {
    if (n < 2) return 0;
    if (n < 4) return 1;
    if ((n & 1) == 0) return 0;
    for (uint64_t d = 3; d * d <= n; d += 2) if (n % d == 0) return 0;
    return 1;
}

static void fmt_u64(char *buf, uint64_t v) { fmt_commas(buf, v); }

static int prime_item(uint64_t index1, pr_item *out) {
    int ok;
    pthread_mutex_lock(&PG.mx);
    ok = primes_get(&PG, index1, out);
    pthread_mutex_unlock(&PG.mx);
    return ok;
}

static void draw_prime_intro(float it) {
    draw_background(it, 0);
    float a = clampf(it * 1.2f, 0, 1);
    cv_text_center(&C, W / 2, 62, "What's a prime number?", 56, rgb(0xffffff, a));
    float b = clampf((it - 1.6f) * 1.1f, 0, 1);
    cv_text_center(&C, W / 2, 112, "A number with exactly two factors: 1 and itself.", 32, rgb(0xfff1a8, b));
    float c = clampf((it - 3.2f) * 1.0f, 0, 1);
    cv_text_center(&C, W / 2, 152, "The Sieve of Eratosthenes crosses out the multiples.", 26, rgb(0xc9d6ff, c));

    /* phases: 2, 3, 5, 7 */
    const int primes[4] = {2, 3, 5, 7};
    const unsigned cols[4] = {0xff9f43, 0x6bdc6b, 0x4aa8ff, 0xff7bd5};
    float phase = (it - 4.5f) / 4.2f;
    int step = (int)floorf(phase);
    float frac = phase - step;
    if (step < 0) { step = -1; frac = 0; }
    if (step > 3) { step = 3; frac = 1; }

    float grid = 500, cell = grid / 10.0f;
    float ox = W / 2 - grid / 2, oy = 176;
    for (int n = 1; n <= 100; n++) {
        int r = (n - 1) / 10, coln = (n - 1) % 10;
        float x = ox + coln * cell, y = oy + r * cell;
        int crossed = 0, by = -1;
        for (int k = 0; k < 4; k++) {
            int p = primes[k];
            if (n > p && n % p == 0) {
                int done = step > k || (step == k && frac * (100.0f / p) >= (float)(n / p));
                if (step > k || (step == k && n / p <= 1 + (int)(frac * (100 / p + 1)))) { crossed = 1; by = k; break; }
                (void)done;
            }
        }
        int prime = prime_is((uint64_t)n);
        col bg = rgb(0x10183a, 0.85f);
        if (crossed) bg = rgb(cols[by], 0.55f);
        else if (prime && step >= 3) bg = rgb(0xfff1a8, 0.28f + 0.18f * sinf(it * 4 + n));
        cv_rrect(&C, x + 2, y + 2, cell - 4, cell - 4, 6, bg);
        char lab[8]; snprintf(lab, sizeof lab, "%d", n);
        col tc = crossed ? rgb(0xffffff, 0.45f) : (prime && step >= 3 ? rgb(0xfff1a8, 1) : rgb(0xffffff, 0.9f));
        cv_text_center(&C, x + cell / 2, y + cell * 0.68f, lab, 20, tc);
        if (crossed) cv_line(&C, x + 8, y + cell - 8, x + cell - 8, y + 8, 2, rgb(cols[by], 0.95f));
    }
    if (step >= 0) {
        char msg[80];
        int p = primes[step > 3 ? 3 : step];
        snprintf(msg, sizeof msg, "Crossing out multiples of %d", p);
        if (step >= 3 && frac >= 1) snprintf(msg, sizeof msg, "The glowing numbers are prime.");
        cv_text_center(&C, W / 2, 700, msg, 26, rgb(0xffffff, 0.9f));
    }
    cv_text_right(&C, W - 30, H - 24, "A  skip intro", 24, rgb(0xffffff, 0.55f));
}

static void draw_prime_number(float x, float y, uint64_t p, float size, float a, int glow) {
    char buf[32];
    snprintf(buf, sizeof buf, "%llu", (unsigned long long)p);
    int d = (int)(p % 10);
    if (glow) cv_text_center(&C, x, y, buf, size * 1.06f, dcol(d, a * 0.22f));
    cv_text_center(&C, x, y, buf, size, dcol(d, a));
}

static void draw_prime_stream(float t) {
    draw_background(t, 0);
    double head = VX.head;
    long newest = (long)VX.born - 1;
    float cx = dash_on ? 455 : 640, cy = 348;
    float spread = dash_on ? 0.92f : 1.08f;
    enum { NT = 60 };
    const float spacing = 3.0f;
    static float blur_amt;
    float want_blur = vortex_blur_target();
    blur_amt += (want_blur - blur_amt) * 0.08f;
    if (blur_amt < 0.01f) blur_amt = 0;
    if (blur_amt < 0.98f) {
        float guide = 1.0f - blur_amt;
        float px = 0, py = 0;
        for (int k = 0; k <= 420; k++) {
            float age = (float)k / 420.0f * 250.0f;
            float x, y, p;
            spiral_point(age, cx, cy, spread, &x, &y, &p);
            float fade = clampf(p * 1.4f, 0.04f, 1.0f) * guide;
            if (k) cv_line(&C, px, py, x, y, 1.6f, rgb(0xdde6ff, 0.16f * fade));
            px = x; py = y;
        }
    }
    vortex_shimmer(cx, cy, spread, 1.0f, head, t, blur_amt, 250.0f);
    for (int i = NT; i >= 0; i--) {
        long vk = newest - i;
        if (vk < 0) continue;
        const vortex_item *v = &VX.item[(uint64_t)vk % VORTEX_CAP];
        if (!v->prime) continue;
        float age = (float)(head - (double)(vk + 1)) * spacing;
        float x, y, persp, size, fog, glow;
        spiral_point(age, cx, cy, spread, &x, &y, &persp);
        vortex_style(age, 36.0f, 0.65f, 180.0f, &size, &fog, &glow);
        char numtext[32]; snprintf(numtext, sizeof numtext, "%llu", (unsigned long long)v->prime);
        /* Fit long primes by a constant factor, preserving monotonic shrinking. */
        float natural = text_width(numtext, 36.0f);
        if (natural > 100.0f) size *= 100.0f / natural;
        if (getenv("PF_VORTEX_TRACE"))
            fprintf(stderr, "V %ld %llu %.6f %.6f %.6f %.6f\n", vk, (unsigned long long)v->index, age, 292.0f*persp, size, fog);
        float vis = 1.0f - blur_amt;
        vis *= vis;
        fog *= vis;
        glow *= vis;
        if (size < 5.0f || fog <= 0.002f) continue;
        int d = (int)(v->prime % 10);
        if (glow > 0.002f) cv_glow(&C, x, y, size * 1.1f, dcol(d, 0.32f * glow));
        cv_text_center(&C, x, y + size * 0.34f, numtext, size, dcol(d, fog));
    }
    if (newest >= 1 || newest == 0) {
        char buf[64], num[32];
        fmt_u64(num, (uint64_t)shown);
        snprintf(buf, sizeof buf, "prime %s", num);
        cv_text_center(&C, cx, 668, buf, 30, rgb(0xffffff, 0.9f));
    }
    cv_text(&C, 36, 650, "Prime Numbers", 34, rgb(0xffffff, 0.8f));
}

static void draw_ulam(float t) {
    draw_background(t, 0);
    float cx = dash_on ? 450 : 640, cy = 424;
    int side = 5 + (int)(shown / 8.0);
    if (side > 61) side = 61;
    if ((side & 1) == 0) side++;
    float span = dash_on ? 430 : 450; /* stays under the subtitle and above the controls */
    float cell = span / side;
    int maxn = side * side;
    /* walk Ulam spiral */
    int x = 0, y = 0, dx = 1, dy = 0, leg = 1, passed = 0, turns = 0;
    for (int n = 1; n <= maxn; n++) {
        float px = cx + x * cell;
        float py = cy - y * cell;
        int pr = prime_is((uint64_t)n);
        float rad = cell * 0.36f;
        if (pr) {
            cv_circle(&C, px, py, rad, rgb(0xffe08a, 0.98f));
            if (cell > 22) {
                char lab[8]; snprintf(lab, sizeof lab, "%d", n);
                cv_text_center(&C, px, py + cell * 0.16f, lab, cell * 0.38f, rgb(0x101020, 0.95f));
            }
        } else {
            cv_circle(&C, px, py, rad * 0.55f, rgb(0x8ea0d8, 0.22f));
        }
        x += dx; y += dy; passed++;
        if (passed == leg) {
            passed = 0;
            int ndx = -dy, ndy = dx;
            dx = ndx; dy = ndy;
            turns++;
            if ((turns & 1) == 0) leg++;
        }
    }
    cv_text_center(&C, cx, 132, "The Ulam spiral", 36, rgb(0xffffff, 0.95f));
    cv_text_center(&C, cx, 168, "Primes like to line up on diagonals.", 24, rgb(0xfff1a8, 0.95f));
    (void)t;
}

static void draw_prime_gaps(float t) {
    draw_background(t, 0);
    float cx = dash_on ? 450 : 640;
    cv_text_center(&C, cx, 108, "Prime gaps and twin primes", 36, rgb(0xffffff, 0.95f));
    cv_text_center(&C, cx, 146, "A gap is how far it is from one prime to the next.", 24, rgb(0xc9d6ff, 0.9f));
    int bars = dash_on ? 12 : 16;
    long newest = (long)floor(shown);
    float frac = (float)(shown - floor(shown));
    float left = dash_on ? 70 : 140;
    float right = dash_on ? 900 : 1140;
    float bw = (right - left) / bars;
    float base = 560;
    uint32_t mx = 2;
    pr_item tmp;
    for (int i = 0; i < bars + 1; i++) {
        long idx = newest - i;
        if (idx < 2) continue;
        if (prime_item((uint64_t)idx, &tmp) && tmp.gap > mx) mx = tmp.gap;
    }
    for (int i = bars; i >= 0; i--) {
        long idx = newest - i;
        if (idx < 2) continue;
        pr_item it;
        if (!prime_item((uint64_t)idx, &it)) continue;
        float x = right - (i + frac) * bw;
        if (x < left - bw || x > right) continue;
        float h = 280.0f * (float)it.gap / (float)mx;
        col k = it.twin ? rgb(0xff7bd5, 0.95f) : rgb(0x4aa8ff, 0.8f);
        cv_rrect(&C, x + 4, base - h, bw - 8, h, 6, k);
        char g[8]; snprintf(g, sizeof g, "%u", it.gap);
        if (bw > 28) cv_text_center(&C, x + bw / 2, base - h - 10, g, 18, rgb(0xffffff, 0.9f));
        char lab[24]; snprintf(lab, sizeof lab, "%llu", (unsigned long long)it.p);
        if (bw > 48) cv_text_center(&C, x + bw / 2, base + 28, lab, 15, rgb(0xc9d6ff, 0.85f));
        if (it.twin) {
            pr_item prev;
            int prev_twin = idx > 2 && prime_item((uint64_t)(idx - 1), &prev) && prev.twin;
            /* Label each twin pair once, centred between the two bars. */
            if (!prev_twin) {
                float lx = x + bw / 2;
                pr_item nxt;
                if (prime_item((uint64_t)(idx + 1), &nxt) && nxt.twin) lx += bw / 2;
                cv_text_center(&C, lx, base + 54, "twins", 16, rgb(0xff7bd5, 1));
            }
        }
    }
    cv_line(&C, left, base, right, base, 2, rgb(0xffffff, 0.35f));
    (void)t;
}

static void draw_prime_dashboard(float t) {
    float x = 960, y = 20, w = 305, h = 680;
    cv_rrect(&C, x, y, w, h, 26, rgb(0x05061a, 0.62f));
    cv_rrect_line(&C, x, y, w, h, 26, 2, rgb(0xffffff, 0.18f));
    char buf[96], num[40];
    cv_text(&C, x + 22, y + 42, "Dashboard", 32, rgb(0xffffff, 0.95f));
    uint64_t vis = (uint64_t)shown;
    pr_item it; memset(&it, 0, sizeof it);
    if (vis >= 1) prime_item(vis, &it);
    float yy = y + 78;
    cv_text(&C, x + 22, yy, "Primes found", 20, rgb(0xaebcff, 1));
    fmt_u64(num, vis); cv_text_right(&C, x + w - 22, yy + 26, num, 28, rgb(0xfff1a8, 1));
    yy += 58;
    cv_text(&C, x + 22, yy, "Biggest prime so far", 20, rgb(0xaebcff, 1));
    fmt_u64(num, it.p); cv_text_right(&C, x + w - 22, yy + 24, num, 26, rgb(0xffffff, 1));
    yy += 54;
    cv_text(&C, x + 22, yy, "Numbers checked", 20, rgb(0xaebcff, 1));
    fmt_u64(num, it.checked); cv_text_right(&C, x + w - 22, yy + 24, num, 26, rgb(0xffffff, 1));
    yy += 54;
    cv_text(&C, x + 22, yy, "Primes per second", 20, rgb(0xaebcff, 1));
    double rate = era_rate();
    if (era_full()) {
        pthread_mutex_lock(&PG.mx); if (PG.dps > 0) rate = PG.dps; pthread_mutex_unlock(&PG.mx);
    }
    if (rate >= 1000) fmt_commas(buf, (uint64_t)llround(rate));
    else snprintf(buf, sizeof buf, rate >= 100 ? "%.0f" : rate >= 1 ? "%.1f" : "%.3f", rate);
    cv_text_right(&C, x + w - 22, yy, buf, 26, rgb(0x6bdc6b, 1));
    yy += 36;
    cv_text(&C, x + 22, yy, "Twin pairs", 20, rgb(0xaebcff, 1));
    fmt_u64(num, it.twins); cv_text_right(&C, x + w - 22, yy, num, 26, rgb(0xff7bd5, 1));
    yy += 36;
    cv_text(&C, x + 22, yy, "Biggest gap", 20, rgb(0xaebcff, 1));
    if (it.best_gap) {
        fmt_u64(num, it.best_gap);
        cv_text_right(&C, x + w - 22, yy, num, 26, rgb(0xffffff, 1));
        fmt_u64(num, it.best_gap_at);
        snprintf(buf, sizeof buf, "ending at %s", num);
        cv_text_right(&C, x + w - 22, yy + 22, buf, 16, rgb(0xc9d6ff, 0.85f));
    } else cv_text_right(&C, x + w - 22, yy, "0", 26, rgb(0xffffff, 1));
    yy += 52;
    cv_text(&C, x + 22, yy, "How rare are primes?", 20, rgb(0xaebcff, 1));
    if (it.p > 2) {
        double n = log((double)it.p);
        snprintf(buf, sizeof buf, "about 1 in every %.1f", n);
        cv_text(&C, x + 22, yy + 26, buf, 22, rgb(0xfff1a8, 1));
    } else cv_text(&C, x + 22, yy + 26, "starting out", 22, rgb(0xfff1a8, 1));
    yy += 62;
    cv_text(&C, x + 22, yy, "Last digits of primes", 20, rgb(0xaebcff, 1));
    const char *ends[4] = {"1", "3", "7", "9"};
    uint32_t mx = 1;
    for (int i = 0; i < 4; i++) if (it.endc[i] > mx) mx = it.endc[i];
    for (int i = 0; i < 4; i++) {
        float bx = x + 28 + i * 68;
        float bh = 70, by = yy + 18;
        float hgt = bh * (float)it.endc[i] / (float)mx;
        cv_rrect(&C, bx, by + bh - hgt, 42, hgt, 5, dcol(ends[i][0] - '0', 0.95f));
        cv_text_center(&C, bx + 21, by + bh + 20, ends[i], 18, rgb(0xffffff, 0.85f));
    }
    yy += 128;
    cv_text(&C, x + 22, yy, "Helpers", 20, rgb(0xaebcff, 1));
    cv_rrect(&C, x + 150, yy - 18, 42, 22, 6, rgb(0xffd93d, 0.95f));
    yy += 32;
    snprintf(buf, sizeof buf, "%s %s", ERAS[era].name, ERAS[era].year);
    cv_text(&C, x + 22, yy, buf, 18, rgb(0xffffff, 0.85f));
    int mr = 0;
    pthread_mutex_lock(&PG.mx); mr = PG.mr_mode; pthread_mutex_unlock(&PG.mx);
    if (mr) cv_text(&C, x + 22, yy + 26, "Now using Miller-Rabin, exact for these big numbers.", 14, rgb(0xffd93d, 1));
    (void)t;
}

static int prime_mile_done[8];
static void check_prime_milestones(void) {
    uint64_t vis = (uint64_t)shown;
    pr_item it;
    if (vis < 1 || !prime_item(vis, &it)) return;
    if (!prime_mile_done[0] && vis >= 1000) {
        prime_mile_done[0] = 1;
        mile_set("The 1,000th prime is 7,919!");
    }
    if (!prime_mile_done[1] && it.p > 1000000ULL) {
        prime_mile_done[1] = 1;
        char num[32]; fmt_u64(num, it.p);
        mile_set("First prime over a million: %s!", num);
    }
    if (!prime_mile_done[2] && vis >= 10000) {
        prime_mile_done[2] = 1;
        mile_set("10,000 primes found!");
    }
    if (!prime_mile_done[3] && it.twin) {
        /* occasional twin banner, not every twin */
        static uint64_t last_twin_banner;
        if (vis - last_twin_banner > 40) {
            last_twin_banner = vis;
            mile_set("Prime twins!");
        }
    }
}
