static doubling_gen DG = { .mx = PTHREAD_MUTEX_INITIALIZER };

static int dbl_item(uint64_t exponent, db_item *out) {
    pthread_mutex_lock(&DG.mx);
    int ok = doubling_get(&DG, exponent, out);
    pthread_mutex_unlock(&DG.mx);
    return ok;
}

static int dbl_current(db_item *out) {
    memset(out, 0, sizeof *out);
    if (shown < 1) return 0;
    return dbl_item((uint64_t)floor(shown) - 1, out);
}

/* Render '^' as a raised exponent, then the following digits. align: 0 left, 1 centre, 2 right. */
static void dbl_exp_label(char *buf, size_t n, uint64_t e) {
    char c[32];
    fmt_commas(c, e);
    snprintf(buf, n, "2^%s", c);
}

static float dbl_width(const char *s, float size) {
    const char *p = strchr(s, '^');
    if (!p) return text_width(s, size);
    char pre[192]; size_t n = (size_t)(p - s);
    if (n >= sizeof pre) n = sizeof pre - 1;
    memcpy(pre, s, n); pre[n] = 0;
    char ex[32]; int k = 0; p++;
    while (((*p >= '0' && *p <= '9') || *p == ',') && k < 31) ex[k++] = *p++;
    ex[k] = 0;
    return text_width(pre, size) + text_width(ex, size * 0.62f) + size * 0.04f + text_width(p, size);
}
static void dbl_text(float x, float y, const char *s, float size, col c, int align) {
    float w = dbl_width(s, size);
    if (align == 1) x -= w / 2;
    else if (align == 2) x -= w;
    const char *p = strchr(s, '^');
    if (!p) { cv_text(&C, x, y, s, size, c); return; }
    char pre[192]; size_t n = (size_t)(p - s);
    if (n >= sizeof pre) n = sizeof pre - 1;
    memcpy(pre, s, n); pre[n] = 0;
    char ex[32]; int k = 0; p++;
    while (((*p >= '0' && *p <= '9') || *p == ',') && k < 31) ex[k++] = *p++;
    ex[k] = 0;
    cv_text(&C, x, y, pre, size, c); x += text_width(pre, size);
    cv_text(&C, x + size * 0.02f, y - size * 0.36f, ex, size * 0.62f, c);
    x += text_width(ex, size * 0.62f) + size * 0.04f;
    if (*p) cv_text(&C, x, y, p, size, c);
}
static void dbl_fit(float x, float y, const char *s, float size, float width, col c, int align) {
    float w = dbl_width(s, size);
    if (w > width && w > 0) size *= width / w;
    dbl_text(x, y, s, size, c, align);
}

static int dbl_shown_digits(void) {
    db_item it;
    if (!dbl_current(&it)) return 1;
    return it.digits > 0 ? it.digits : 1;
}

static double dbl_human_rate(int digits) {
    if (digits < 1) digits = 1;
    /* Estimated hand calculation: about 3 seconds for a short number,
       plus about a second for every 4 additional digits. */
    return 1.0 / (3.0 + (digits - 1) / 4.0);
}

static void draw_doubling_intro(float it) {
    draw_background(it, 0);
    cv_text_center(&C, W / 2, 62, "The rice and the chessboard", 50, rgb(0xffffff, 1));
    cv_text_center(&C, W / 2, 108, "1 grain on the first square, then double on every square.", 26, rgb(0xfff1a8, 1));
    const float cell = 64, ox = 150, oy = 146;
    float progress = clampf((it - 1.2f) / 10.0f, 0, 1);
    /* Fill the first rows slowly, then hurry across the rest of the board. */
    int filled;
    if (it < 1.2f) filled = 0;
    else if (it < 9.2f) filled = 1 + (int)((it - 1.2f) * 2.0f);
    else filled = 16 + (int)((it - 9.2f) * 16.0f);
    if (filled > 64) filled = 64;
    (void)progress;
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) {
        int sq = r * 8 + c;
        float x = ox + c * cell, y = oy + r * cell;
        int dark = (r + c) & 1;
        cv_rect(&C, x, y, cell - 2, cell - 2, dark ? rgb(0x1b2a55, 0.95f) : rgb(0xd9c48a, 0.95f));
        col ink = dark ? rgb(0xffffff, 1) : rgb(0x1a1a2e, 1);
        if (sq < filled) {
            if (sq < 16) {
                char lab[24]; snprintf(lab, sizeof lab, "%llu", 1ULL << sq);
                dbl_fit(x + (cell - 2) / 2, y + 30, lab, 23, cell - 9, ink, 1);
            }
            /* A procedurally scattered handful of rice grains. */
            int grains = sq < 12 ? (1 << sq > 8 ? 8 : 1 << sq) : 10;
            for (int j = 0; j < grains; j++) {
                float gx = x + 8 + (float)((j * 23 + sq * 7) % 45);
                float gy = sq < 16 ? y + 42 + (float)((j * 11 + sq * 3) % 13) : y + 12 + (float)((j * 17 + sq * 5) % 40);
                float len = 4.0f;
                cv_line(&C, gx - len / 2, gy + 1, gx + len / 2, gy - 1, 3.0f,
                        dark ? rgb(0xfff6d8, 0.95f) : rgb(0xfffbea, 1));
            }
            if (sq == filled - 1) cv_rrect_line(&C, x, y, cell - 2, cell - 2, 3, 3, rgb(0xffd93d, 1));
        }
    }
    float reveal = clampf((it - 12.2f) * 1.2f, 0, 1);
    if (reveal <= 0) {
        cv_text(&C, 725, 270, "The inventor asked a king", 28, rgb(0xffffff, 1));
        cv_text(&C, 725, 310, "for a reward of rice.", 28, rgb(0xffffff, 1));
        cv_text(&C, 725, 375, "It sounded like a small", 25, rgb(0xc9d6ff, 1));
        cv_text(&C, 725, 411, "reward at first...", 25, rgb(0xc9d6ff, 1));
        if (filled > 0) {
            char b[80]; snprintf(b, sizeof b, "Square %d", filled);
            cv_text(&C, 725, 490, b, 38, rgb(0xffd93d, 1));
        }
    } else {
        cv_glow(&C, ox + 7.5f * cell, oy + 7.5f * cell, 65, rgb(0xffd93d, 0.35f * reveal));
        cv_rrect_line(&C, ox + 7 * cell, oy + 7 * cell, cell - 2, cell - 2, 4, 4, rgb(0xffd93d, reveal));
        cv_text(&C, 725, 220, "Square 64 alone needs", 28, rgb(0xffffff, reveal));
        dbl_text(725, 300, "2^63 grains", 62, rgb(0xfff1a8, reveal), 0);
        cv_text(&C, 725, 365, "about 9.2 quintillion", 34, rgb(0xffffff, reveal));
        cv_text(&C, 725, 405, "9,223,372,036,854,775,808", 25, rgb(0xc9d6ff, reveal));
        cv_text(&C, 725, 470, "More rice than the world", 25, rgb(0xffffff, reveal));
        cv_text(&C, 725, 505, "grows in over 300 years!", 25, rgb(0xffffff, reveal));
    }
}

static void vortex_save_doubling(vortex_item *v, uint64_t index) {
    db_item it;
    if (!dbl_item(index, &it)) return;
    if (it.digits <= 6) snprintf(v->dbl_label, sizeof v->dbl_label, "%s", it.prefix);
    else dbl_exp_label(v->dbl_label, sizeof v->dbl_label, it.n);
    v->dbl_last = (unsigned char)it.last;
    v->dbl_ok = 1;
}

static void draw_doubling_vortex(float t) {
    draw_background(t, 0);
    double head = VX.head;
    long newest = (long)VX.born - 1;
    float cx = dash_on ? 455 : 640, cy = 372;
    float area = dash_on ? 900 : 1230;
    float spread = dash_on ? 0.86f : 0.95f;

    db_item cur;
    int have = dbl_current(&cur);
    char title[160] = "Getting ready...";
    if (have) {
        char d[32]; fmt_commas(d, (uint64_t)cur.digits);
        char pe[32]; dbl_exp_label(pe, sizeof pe, cur.n);
        if (cur.digits <= 20) snprintf(title, sizeof title, "%s = %s", pe, cur.prefix);
        else snprintf(title, sizeof title, "%s = %.7s...%s (%s digits)", pe,
                      cur.prefix, cur.suffix + strlen(cur.suffix) - 3, d);
    }
    dbl_fit(cx, 112, title, 42, area - 60, rgb(0xfff1a8, 1), 1);

    const int NT = 36;
    const float spacing = 6.0f;
    static float blur_amt;
    float want_blur = vortex_blur_target();
    blur_amt += (want_blur - blur_amt) * 0.08f;
    if (blur_amt < 0.01f) blur_amt = 0;
    if (blur_amt < 0.98f) {
        float guide = 1.0f - blur_amt;
        float px = 0, py = 0;
        for (int k = 0; k <= 400; k++) {
            float age = (float)k / 400.0f * 250.0f;
            float x, y, p;
            spiral_point(age, cx, cy, spread, &x, &y, &p);
            y = cy + (y - cy) * 0.80f;
            if (k) cv_line(&C, px, py, x, y, 1.6f, rgb(0xdde6ff, 0.17f * clampf(p * 1.4f, 0.04f, 1) * guide));
            px = x; py = y;
        }
    }
    vortex_shimmer(cx, cy, spread, 0.80f, head, t, blur_amt, 250.0f);
    for (int i = NT; i >= 0; i--) {
        long vk = newest - i;
        if (vk < 0) continue;
        const vortex_item *v = &VX.item[(uint64_t)vk % VORTEX_CAP];
        db_item it;
        if (!dbl_item(v->index, &it)) {
            if (!v->dbl_ok) continue;
            memset(&it, 0, sizeof it);
            it.n = v->index;
            it.last = v->dbl_last;
            snprintf(it.prefix, sizeof it.prefix, "%s", v->dbl_label);
            it.digits = 7;
        }
        float age = (float)(head - (double)(vk + 1)) * spacing;
        if (age < 0) continue;
        float x, y, p, size, fog, glow;
        spiral_point(age, cx, cy, spread, &x, &y, &p);
        y = cy + (y - cy) * 0.80f;
        vortex_style(age, 62.0f, 0.55f, (float)NT * spacing, &size, &fog, &glow);
        char lab[80];
        if (v->dbl_ok) snprintf(lab, sizeof lab, "%s", v->dbl_label);
        else if (it.digits <= 6) snprintf(lab, sizeof lab, "%s", it.prefix);
        else dbl_exp_label(lab, sizeof lab, it.n);
        /* A constant fit for this label keeps its size shrinking with age. */
        float natural = dbl_width(lab, 62.0f);
        if (natural > 150.0f) size *= 150.0f / natural;
        if (getenv("PF_VORTEX_TRACE"))
            fprintf(stderr, "V %ld %llu %.6f %.6f %.6f %.6f\n", vk, (unsigned long long)v->index, age, 292.0f * p, size, fog);
        float vis = 1.0f - blur_amt;
        vis *= vis;
        fog *= vis;
        glow *= vis;
        if (size < 5.0f || fog <= 0.002f) continue;
        if (glow > 0.002f) cv_glow(&C, x, y, size * 1.1f, dcol(it.last, 0.30f * glow));
        dbl_text(x, y + size * 0.33f, lab, size, dcol(it.last, fog), 1);
    }
    cv_text(&C, 36, 650, "Doubling", 36, rgb(0xffffff, 0.85f));
    if (newest < 0) cv_text_center(&C, cx, cy, "1, 2, 4, 8, 16 ... each one twice the one before", 24, rgb(0xc9d6ff, 0.9f));
    else cv_text_center(&C, cx + 80, 650, "Each new number is twice the one before", 23, rgb(0xc9d6ff, 0.85f));
    (void)t;
}

static void draw_doubling_binary(float t) {
    draw_background(t, 0);
    float cx = dash_on ? 478 : 640, width = dash_on ? 850 : 1160;
    db_item it; int ok = dbl_current(&it);
    cv_text_center(&C, cx, 120, "Doubling in binary", 44, rgb(0xffffff, 1));
    cv_text_center(&C, cx, 170, "In binary, doubling just adds a 0!", 30, rgb(0xfff1a8, 1));
    if (!ok) return;
    char head[64]; dbl_exp_label(head, sizeof head, it.n);
    dbl_text(cx, 250, head, 54, rgb(0xffffff, 1), 1);

    cv_text_center(&C, cx, 310, "Decimal: uses 0 to 9", 23, rgb(0xc9d6ff, 0.9f));
    char show[192], d[32]; fmt_commas(d, (uint64_t)it.digits);
    if (it.digits <= 40) {
        int k = 0;
        for (int i = 0; i < it.digits; i++) {
            show[k++] = it.prefix[i];
            int rem = it.digits - 1 - i;
            if (rem > 0 && rem % 3 == 0) show[k++] = ',';
        }
        show[k] = 0;
    } else snprintf(show, sizeof show, "%.12s...%s", it.prefix, it.suffix);
    dbl_fit(cx, 365, show, 46, width - 30, dcol(it.last, 1), 1);
    snprintf(head, sizeof head, "%s digit%s", d, it.digits == 1 ? "" : "s");
    cv_text_center(&C, cx, 400, head, 20, rgb(0xc9d6ff, 0.8f));

    cv_text_center(&C, cx, 465, "Binary: uses only 0 and 1", 23, rgb(0xc9d6ff, 0.9f));
    uint64_t exp = it.n;
    if (exp <= 40) {
        char all[48]; all[0] = '1';
        memset(all + 1, '0', (size_t)exp); all[exp + 1] = 0;
        float size = 48;
        float w = text_width(all, size);
        if (w > width - 30) size *= (width - 30) / w;
        float x = cx - text_width(all, size) / 2;
        if (exp == 0) cv_text(&C, x, 530, "1", size, rgb(0xffffff, 1));
        else {
            all[exp] = 0;
            cv_text(&C, x, 530, all, size, rgb(0xffffff, 1));
            float xx = x + text_width(all, size);
            float pop = 1.0f + 0.25f * (1.0f - (float)(shown - floor(shown)));
            cv_glow(&C, xx + text_width("0", size) / 2, 530 - size * 0.32f, size * 0.9f, rgb(0xffd93d, 0.23f));
            cv_text(&C, xx, 530, "0", size * pop, rgb(0xffd93d, 1));
        }
    } else {
        char n[32]; fmt_commas(n, exp);
        cv_text_center(&C, cx, 530, "1000000000...000000", 48, rgb(0xffffff, 1));
    }
    char zeros[80], n[32]; fmt_commas(n, exp);
    snprintf(zeros, sizeof zeros, "A 1 followed by %s zero%s", n, exp == 1 ? "" : "s");
    cv_text_center(&C, cx, 585, zeros, 28, rgb(0x6bdc6b, 1));
    if (exp > 0) cv_text_center(&C, cx, 625, exp <= 40 ? "The yellow 0 is the one just added" : "Middle zeros are left out", 20, rgb(0xc9d6ff, 0.8f));
}

static int dbl_digits(uint64_t e, int current_digits, uint64_t current) {
    if (e == current) return current_digits;
    db_item it;
    if (dbl_item(e, &it)) return it.digits;
    /* Older values have left the window; their length still follows log10(2). */
    return (int)floor((double)e * 0.30102999566398119521) + 1;
}

static void dbl_thickness(char *buf, size_t n, double m) {
    if (m < 0.001) snprintf(buf, n, "%.1f mm", m * 1000);
    else if (m < 1) snprintf(buf, n, "%.1f cm", m * 100);
    else if (m < 1000) snprintf(buf, n, "%.1f m", m);
    else if (m < 1e12) {
        char c[32]; fmt_commas(c, (uint64_t)(m / 1000));
        snprintf(buf, n, "%s km", c);
    } else snprintf(buf, n, "%.2g km", m / 1000);
}

static void draw_doubling_growth(float t) {
    draw_background(t, 0);
    float cx = dash_on ? 478 : 640;
    float left = dash_on ? 65 : 110;
    float width = dash_on ? 825 : 1060;
    db_item cur; int ok = dbl_current(&cur);
    uint64_t exp = ok ? cur.n : 0;
    int digits = ok ? cur.digits : 1;
    cv_text_center(&C, cx, 112, "Growing by doubling", 42, rgb(0xffffff, 1));
    char line[160], d[32]; fmt_commas(d, (uint64_t)digits);
    char pe[32]; dbl_exp_label(pe, sizeof pe, exp);
    snprintf(line, sizeof line, "%s has %s digit%s", pe, d, digits == 1 ? "" : "s");
    dbl_fit(cx, 158, line, 30, width, rgb(0xfff1a8, 1), 1);

    const int bars = 8;
    float bw = width / bars;
    /* Early on, show consecutive powers and their actual relative sizes.
       Later, show the whole journey using the number of digits. */
    int early = exp <= 7;
    for (int i = 0; i < bars; i++) {
        uint64_t e;
        if (early) e = (uint64_t)i;
        else e = (uint64_t)((double)exp * i / (bars - 1));
        float x = left + i * bw;
        char lab[40];
        if (early && e > exp) {
            dbl_exp_label(lab, sizeof lab, e);
            cv_rrect_line(&C, x + 12, 390, bw - 24, 20, 4, 1, rgb(0xffffff, 0.15f));
            dbl_text(x + bw / 2, 440, lab, 22, rgb(0xffffff, 0.35f), 1);
            continue;
        }
        int dg = dbl_digits(e, digits, exp);
        float ratio = early ? powf(2.0f, (float)e - (float)exp) : (float)dg / (float)digits;
        float h = fmaxf(3, 205 * ratio);
        db_item it;
        int color = dbl_item(e, &it) ? it.last : (e == 0 ? 1 : (int[]){6,2,4,8}[e % 4]);
        cv_rrect(&C, x + 12, 410 - h, bw - 24, h, fminf(6, h / 2), dcol(color, e == exp ? 1 : 0.78f));
        char val[32];
        if (early) fmt_commas(val, 1ULL << e);
        else fmt_commas(val, (uint64_t)dg);
        dbl_fit(x + bw / 2, 402 - h, val, 20, bw - 8, rgb(0xffffff, 0.95f), 1);
        dbl_exp_label(lab, sizeof lab, e);
        dbl_fit(x + bw / 2, 440, lab, 23, bw - 8, rgb(0xc9d6ff, 1), 1);
    }
    cv_line(&C, left, 411, left + width, 411, 2, rgb(0xffffff, 0.3f));
    cv_text_center(&C, cx, 470, early ? "Bars show the size of each number" : "Bars show how many digits each number has", 20, rgb(0xc9d6ff, 0.85f));

    cv_rrect(&C, left, 495, width, 158, 22, rgb(0x05061a, 0.48f));
    double m = exp > 60 ? 0.0001 * pow(2.0, 60.0) : 0.0001 * pow(2.0, (double)exp);
    if (exp > 60) {
        double logm = -4 + (double)exp * 0.3010299956639812 - 3;
        int e10 = (int)floor(logm);
        if (e10 < 1000000) snprintf(line, sizeof line, "Paper folded %llu times: about %.1f x 10^%d km",
                                   (unsigned long long)exp, pow(10.0, logm - e10), e10);
        else {
            /* Use full unsigned exponent for very large powers. */
            snprintf(line, sizeof line, "Paper folded %llu times: far, far beyond the Moon", (unsigned long long)exp);
        }
        /* Only the first exponent is rendered as superscript; keep one power per line if possible. */
        if (e10 < 1000000)
            snprintf(line, sizeof line, "This paper stack would be about %.1f x 10^%d km high", pow(10.0, logm - e10), e10);
    } else {
        char th[64]; dbl_thickness(th, sizeof th, m);
        snprintf(line, sizeof line, "A 0.1 mm sheet folded %llu time%s: %s", (unsigned long long)exp, exp == 1 ? "" : "s", th);
    }
    dbl_fit(cx, 537, line, 27, width - 40, rgb(0xffffff, 0.95f), 1);

    int passed = -1, next = 0;
    double actual = 0.0001 * pow(2.0, (double)exp);
    for (int i = 0; i < sand_n; i++) if (actual >= SAND[i].metres) passed = i;
    next = passed + 1;
    if (passed >= 0) snprintf(line, sizeof line, "The paper would reach: %s!", SAND[passed].name);
    else snprintf(line, sizeof line, "Imagine folding a sheet: each fold doubles its thickness");
    if (next >= sand_n && passed >= 0) snprintf(line, sizeof line, "The paper would reach: %s!", SAND[passed].name);
    dbl_fit(cx, 578, line, 25, width - 40, rgb(0xfff1a8, 1), 1);
    if (next < sand_n) {
        int folds = (int)ceil(log2(SAND[next].metres / 0.0001));
        snprintf(line, sizeof line, "Next: %s after %d folds", SAND[next].name, folds);
    } else snprintf(line, sizeof line, "This is an imaginary fold: real paper cannot be folded this often");
    dbl_fit(cx, 620, line, 21, width - 40, rgb(0xc9d6ff, 0.9f), 1);
    (void)t;
}

static void draw_doubling_dashboard(void) {
    float x = 960, y = 20, w = 305, h = 680;
    cv_rrect(&C, x, y, w, h, 26, rgb(0x05061a, 0.62f));
    cv_rrect_line(&C, x, y, w, h, 26, 2, rgb(0xffffff, 0.18f));
    cv_text(&C, x + 22, y + 42, "Dashboard", 32, rgb(0xffffff, 0.95f));
    db_item it; int ok = dbl_current(&it);
    char buf[96], num[40];
    cv_text(&C, x + 22, y + 88, "Current power (n)", 20, rgb(0xaebcff, 1));
    if (ok) fmt_commas(num, it.n); else strcpy(num, "-");
    dbl_fit(x + w - 22, y + 88, num, 28, 100, rgb(0xfff1a8, 1), 2);
    cv_text(&C, x + 22, y + 128, "Digits in this power", 20, rgb(0xaebcff, 1));
    if (ok) fmt_commas(num, (uint64_t)it.digits); else strcpy(num, "-");
    dbl_fit(x + w - 22, y + 158, num, 28, w - 44, rgb(0xffffff, 1), 2);

    cv_text(&C, x + 22, y + 200, "Last digit cycle", 20, rgb(0xaebcff, 1));
    const int cyc[4] = {2, 4, 8, 6};
    for (int i = 0; i < 4; i++) {
        float bx = x + 48 + i * 68;
        int on = ok && it.n > 0 && it.last == cyc[i];
        cv_circle(&C, bx, y + 237, on ? 23 : 19, on ? dcol(cyc[i], 1) : rgb(0x252947, 1));
        if (on) cv_ring(&C, bx, y + 237, 27, 2, rgb(0xffffff, 0.85f));
        char ch[2] = {(char)('0' + cyc[i]), 0};
        cv_text_center(&C, bx, y + 245, ch, 23, on ? rgb(0x101020, 1) : rgb(0xffffff, 0.8f));
        if (i < 3) {
            cv_line(&C, bx + 30, y + 237, bx + 38, y + 237, 2, rgb(0xffffff, 0.4f));
        }
    }
    cv_text_center(&C, x + w / 2, y + 285, ok && it.n == 0 ? "1 starts the journey" : "After 6 comes 2 again", 16, rgb(0xc9d6ff, 0.8f));

    cv_text(&C, x + 22, y + 328, "Leading digits", 20, rgb(0xaebcff, 1));
    uint64_t mx = 1;
    for (int d = 1; d <= 9; d++) if (it.leadc[d] > mx) mx = it.leadc[d];
    for (int d = 1; d <= 9; d++) {
        float bx = x + 25 + (d - 1) * 29;
        float bh = 100;
        float hh = bh * (float)it.leadc[d] / (float)mx;
        if (hh > 0) cv_rect(&C, bx, y + 455 - hh, 21, hh, dcol(d, 0.92f));
        char ch[2] = {(char)('0' + d), 0};
        cv_text_center(&C, bx + 10.5f, y + 477, ch, 16, rgb(0xffffff, 0.85f));
    }
    cv_text(&C, x + 22, y + 504, "Benford's law: 1 starts", 16, rgb(0xc9d6ff, 0.85f));
    cv_text(&C, x + 22, y + 525, "these numbers most often", 16, rgb(0xc9d6ff, 0.85f));

    pthread_mutex_lock(&DG.mx);
    int paused = DG.paused;
    double dps = DG.dps;
    size_t mem = DG.mem;
    pthread_mutex_unlock(&DG.mx);
    double rate = era_rate();
    if (era_full()) rate = dps;
    else if (era == 0) rate = dbl_human_rate(ok ? it.digits : 1);
    else if (dps > 0 && gen_started) rate = fmin(rate, fmax(dps, 0.001));
    if (era != 0 && !era_full()) rate = era_rate();
    if (paused) rate = 0;
    cv_text(&C, x + 22, y + 568, "Powers per second", 20, rgb(0xaebcff, 1));
    if (rate >= 100) fmt_commas(buf, (uint64_t)rate);
    else snprintf(buf, sizeof buf, rate >= 1 ? "%.1f" : "%.3f", rate);
    cv_text_right(&C, x + w - 22, y + 568, buf, 24, rgb(0x6bdc6b, 1));
    cv_text(&C, x + 22, y + 603, "Memory used", 20, rgb(0xaebcff, 1));
    snprintf(buf, sizeof buf, "%.2f MB", mem / 1048576.0);
    cv_text_right(&C, x + w - 22, y + 603, buf, 22, rgb(0xffffff, 1));
    snprintf(buf, sizeof buf, "%s %s", ERAS[era].name, ERAS[era].year);
    dbl_fit(x + 22, y + 637, buf, 18, w - 44, rgb(0xffffff, 0.85f), 0);
    if (paused) {
        cv_text(&C, x + 22, y + 664, "Memory limit reached.", 16, rgb(0xffd93d, 1));
        cv_text(&C, x + 22, y + 685, "Doubling is paused.", 16, rgb(0xffd93d, 1));
    }
}

static uint64_t dbl_mile_next = 10;
static void check_doubling_milestones(void) {
    db_item it;
    if (!dbl_current(&it)) return;
    if (it.n >= dbl_mile_next) {
        if (dbl_mile_next == 10) {
            mile_set("2 to the power 10 is 1,024!");
            dbl_mile_next = 42;
        } else if (dbl_mile_next == 42) {
            mile_set("42 folds of paper would reach the Moon!");
            dbl_mile_next = 63;
        } else if (dbl_mile_next == 63) {
            mile_set("Enough for the last square of the chessboard!");
            dbl_mile_next = 100;
        } else {
            { char pw[32]; fmt_commas(pw, dbl_mile_next); mile_set("Reached 2 to the power %s!", pw); }
            dbl_mile_next *= 10;
        }
    }
}
