/* Pi Forever - Modern Game Studio. A pi digit generator for the Zen Station, made for children.
 * C on Raspberry Pi OS Lite: EGL + OpenGL ES 3.1 onto DRM/KMS through GBM (the software canvas is uploaded as a
 * texture and shown), evdev Xbox controller, synthesised audio. Digits of pi are computed forever by Gibbons'
 * unbounded spigot on a home-made bignum, on a worker thread. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include "pi_gen.h"
#include "gen_thread.h"
#include "primes.h"
#include "doubling.h"
#include "canvas.h"
#include "gl.h"
#include "input.h"
#include "audio.h"

#define W 1280
#define H 720
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static volatile sig_atomic_t g_quit;
static void on_quit(int s) { (void)s; g_quit = 1; }
static void on_crash(int s) { mgs_gl_emergency(); signal(s, SIG_DFL); raise(s); }

/* digit colours: bright, friendly, distinct */
static const unsigned DIGCOL[10] = { 0xff5d73, 0xff9f43, 0xffd93d, 0x6bdc6b, 0x2ed8c3, 0x4aa8ff, 0x7c7cff, 0xb57bff, 0xff7bd5, 0xfff1a8 };
static col dcol(int d, float a) { return rgb(DIGCOL[d % 10], a); }

static gen G;
static cv C;

/* snapshot of generator state for drawing */
typedef struct {
    uint64_t n; double dps, elapsed; uint64_t count[10]; int best_run, best_digit; uint64_t best_pos; size_t mem; uint64_t steps;
    int paused;
    int slow_stop;
} snap;
static uint8_t *SNAP; static uint64_t SNAP_CAP;
static void take_snap(snap *s) {
    pthread_mutex_lock(&G.mx);
    if (G.n > SNAP_CAP) { SNAP_CAP = G.n * 2 + 1024; SNAP = realloc(SNAP, SNAP_CAP); }
    static uint64_t copied = 0;
    if (G.n < copied) copied = 0;
    if (G.n > copied) memcpy(SNAP + copied, G.dig + copied, G.n - copied);
    copied = G.n;
    s->n = G.n; s->dps = G.dps; memcpy(s->count, G.count, sizeof s->count);
    s->best_run = G.best_run; s->best_digit = G.best_digit; s->best_pos = G.best_pos; s->mem = G.mem + G.n; s->steps = G.steps;
    s->paused = G.paused_mem;
    s->slow_stop = G.paused_mem && G.subject == 2;
    pthread_mutex_unlock(&G.mx);
    s->elapsed = gnow() - G.t_start;
}

/* ---------------------------------------------------------------- text helpers */
static void fmt_commas(char *out, uint64_t v) {
    char t[32]; int n = snprintf(t, sizeof t, "%llu", (unsigned long long)v), k = 0;
    for (int i = 0; i < n; i++) { out[k++] = t[i]; if ((n - i - 1) % 3 == 0 && i != n - 1) out[k++] = ','; }
    out[k] = 0;
}
static void fmt_time(char *out, double s) {
    int h = (int)(s / 3600), m = (int)(s / 60) % 60, ss = (int)s % 60;
    if (h) snprintf(out, 32, "%d:%02d:%02d", h, m, ss); else snprintf(out, 32, "%d:%02d", m, ss);
}

/* ---------------------------------------------------------------- background */
static float star_x[90], star_y[90], star_p[90];
static void stars_init(void) { uint32_t r = 12345; for (int i = 0; i < 90; i++) { r = r * 1664525u + 1013904223u; star_x[i] = (r >> 8) % W; r = r * 1664525u + 1013904223u; star_y[i] = (r >> 8) % H; r = r * 1664525u + 1013904223u; star_p[i] = (r >> 8) % 628 / 100.0f; } }
static void draw_background(float t, int warm) {
    /* The gradient never changes; cache it and draw only the twinkling stars each frame. */
    static uint8_t *cache[2];
    int k = warm ? 1 : 0;
    size_t bytes = (size_t)W * H * 4;
    if (!cache[k]) {
        cache[k] = malloc(bytes);
        if (!cache[k]) { fprintf(stderr, "pi-forever: out of memory\n"); exit(1); }
        uint8_t *saved = C.p;
        C.p = cache[k];
        if (k) cv_background(&C, rgb(0x1b1140, 1), rgb(0x3a1d5c, 1), 900, 380, 620, rgb(0xff7ab8, 0.35f), t);
        else cv_background(&C, rgb(0x0b1030, 1), rgb(0x1d1a55, 1), 420, 360, 700, rgb(0x3f6bff, 0.30f), t);
        C.p = saved;
    }
    memcpy(C.p, cache[k], bytes);
    for (int i = 0; i < 90; i++) {
        float a = 0.25f + 0.35f * (0.5f + 0.5f * sinf(t * 1.3f + star_p[i]));
        cv_circle(&C, star_x[i], star_y[i], 1.2f + (i % 3) * 0.6f, rgb(0xffffff, a));
    }
}

/* ---------------------------------------------------------------- intro */
/* phases: 0 title+question, 1 wheel unrolling, 2 polygons, 3 let's find the digits */
static const float PH_END[4] = { 7.0f, 24.0f, 42.0f, 49.0f };
static void draw_wheel_scene(float t) {
    /* t: seconds into the wheel phase (0..17) */
    float D = 150, R = D / 2, base = 470, x0 = 250;
    float roll = clampf((t - 2.0f) / 10.0f, 0, 1); roll = roll * roll * (3 - 2 * roll);
    float dist = roll * 3.14159265f * D;
    float cx = x0 + dist, cy = base - R;
    /* the line the wheel rolls along */
    cv_line(&C, 120, base, 1180, base, 4, rgb(0xffffff, 0.55f));
    /* diameter marks along the line */
    for (int k = 0; k <= 4; k++) {
        float x = x0 + k * D;
        float show = clampf((t - 1.0f - k * 0.3f) * 2, 0, 1);
        if (show <= 0) continue;
        cv_line(&C, x, base - 14, x, base + 14, 4, rgb(0xffffff, 0.8f * show));
        char lab[8]; snprintf(lab, sizeof lab, "%d", k);
        if (k > 0) cv_text_center(&C, x, base + 52, lab, 34, rgb(0xffffff, 0.85f * show));
    }
    /* coloured trail: the paint from the rim */
    if (dist > 1) cv_line(&C, x0, base - 3, x0 + dist, base - 3, 8, rgb(0xffd93d, 0.95f));
    /* diameter brackets under pairs of marks, appearing as the wheel passes */
    for (int k = 0; k < 3; k++) {
        float a = x0 + k * D, b = a + D;
        float passed = clampf((x0 + dist - b) / 40.0f, 0, 1);
        if (passed <= 0) continue;
        float y = base + 78;
        cv_line(&C, a, y, b, y, 5, rgb(DIGCOL[k * 2 + 1], passed));
        cv_line(&C, a, y - 8, a, y + 8, 4, rgb(DIGCOL[k * 2 + 1], passed));
        cv_line(&C, b, y - 8, b, y + 8, 4, rgb(DIGCOL[k * 2 + 1], passed));
        char lab[32]; snprintf(lab, sizeof lab, "diameter");
        cv_text_center(&C, (a + b) / 2, y + 36, lab, 24, rgb(DIGCOL[k * 2 + 1], passed));
    }
    /* the leftover bit beyond 3 diameters */
    if (roll >= 1) {
        float a = clampf((t - 12.5f) * 1.5f, 0, 1);
        float b = x0 + 3 * D, e = x0 + dist;
        cv_line(&C, b, base - 40, e, base - 40, 6, rgb(0xff5d73, a));
        cv_line(&C, b, base - 50, b, base - 30, 4, rgb(0xff5d73, a));
        cv_line(&C, e, base - 50, e, base - 30, 4, rgb(0xff5d73, a));
        cv_line(&C, e + 6, base - 44, e + 70, base - 118, 3, rgb(0xff8fa0, 0.8f * a));
        cv_text(&C, e + 76, base - 112, "a little bit more!", 30, rgb(0xff8fa0, a));
    }
    /* wheel */
    cv_circle(&C, cx, cy, R, rgb(0x8fd3ff, 0.18f));
    cv_ring(&C, cx, cy, R, 7, rgb(0xbfe6ff, 0.95f));
    float ang = dist / R;   /* rotation */
    for (int k = 0; k < 8; k++) { float a = ang + k * 3.14159265f / 4; cv_line(&C, cx, cy, cx + cosf(a) * (R - 4), cy + sinf(a) * (R - 4), 3, rgb(0xbfe6ff, 0.45f)); }
    /* the painted point on the rim: starts at the bottom */
    float pa = 3.14159265f / 2 + ang;
    float px = cx + cosf(pa) * R, py = cy + sinf(pa) * R;
    /* trace of the painted point (a cycloid) while rolling */
    if (t > 1.5f) {
        float px0 = x0, py0 = cy;
        float prevx = px0, prevy = base;
        int steps = 120;
        for (int i = 1; i <= steps; i++) {
            float dd = dist * i / steps, aa = 3.14159265f / 2 + dd / R, ccx = x0 + dd;
            float qx = ccx + cosf(aa) * R, qy = cy + sinf(aa) * R;
            cv_line(&C, prevx, prevy, qx, qy, 3, rgb(0xffd93d, 0.35f));
            prevx = qx; prevy = qy;
        }
    }
    cv_circle(&C, px, py, 11, rgb(0xffd93d, 1));
    cv_circle(&C, cx, cy, 8, rgb(0xffffff, 0.9f));
    /* diameter drawn across the wheel */
    cv_line(&C, cx - R, cy, cx + R, cy, 5, rgb(0xff9f43, 0.95f));
    cv_text_center(&C, cx, cy - 12, "diameter", 24, rgb(0xffc58a, 1));
    /* captions */
    cv_text_center(&C, W / 2, 90, "How many times does a circle's diameter fit around its edge?", 44, rgb(0xffffff, 1));
    if (t < 2.0f) cv_text_center(&C, W / 2, 150, "Let's roll a wheel along a line and see!", 32, rgb(0xc9d6ff, clampf(t, 0, 1)));
    if (roll >= 1) {
        float a = clampf((t - 13.0f), 0, 1);
        cv_rrect(&C, 250, 600, 780, 80, 24, rgb(0x000020, 0.45f * a));
        cv_text_center(&C, W / 2, 655, "3 times... and a little bit more!  That is pi.", 40, rgb(0xfff1a8, a));
    }
}

static void draw_polygon_scene(float t) {
    /* Archimedes: polygons inside and outside the circle squeeze pi */
    static const int NS[5] = { 6, 12, 24, 48, 96 };
    int stage = (int)clampf(t / 3.2f, 0, 4.99f);
    float local = t - stage * 3.2f;
    float cx = 400, cy = 400, R = 210;
    cv_text_center(&C, W / 2, 80, "Archimedes squeezed pi between shapes", 46, rgb(0xffffff, 1));
    cv_text_center(&C, W / 2, 128, "A shape inside the circle is shorter than the edge; a shape outside is longer.", 28, rgb(0xc9d6ff, 1));
    int n = NS[stage];
    float appear = clampf(local * 2.0f, 0, 1);
    /* outside polygon */
    float Ro = R / cosf(3.14159265f / n);
    float pts[2 * 100];
    for (int pass = 0; pass < 2; pass++) {
        int m = pass == 0 ? n : n;
        float rr = pass == 0 ? Ro : R;
        float rot = pass == 0 ? 3.14159265f / n : 0;
        for (int i = 0; i < m; i++) { float a = rot + i * 6.2831853f / m - 3.14159265f / 2; pts[2*i] = cx + cosf(a) * rr; pts[2*i+1] = cy + sinf(a) * rr; }
        for (int i = 0; i < m; i++) { int j = (i + 1) % m; cv_line(&C, pts[2*i], pts[2*i+1], pts[2*j], pts[2*j+1], pass == 0 ? 4 : 5, pass == 0 ? rgb(0xff7bd5, 0.9f * appear) : rgb(0x6bdc6b, 0.95f * appear)); }
    }
    cv_circle(&C, cx, cy, R, rgb(0x4aa8ff, 0.18f));
    cv_ring(&C, cx, cy, R, 4, rgb(0x9fd0ff, 0.9f));
    cv_line(&C, cx - R, cy, cx + R, cy, 3, rgb(0xff9f43, 0.8f));
    /* numbers: perimeter / diameter */
    double in = n * sin(M_PI / n) / 1.0 * 1.0;  /* perimeter/(2R) = n sin(pi/n) */
    double out = n * tan(M_PI / n);
    float tx = 760;
    char buf[64];
    cv_rrect(&C, tx - 20, 200, 470, 380, 28, rgb(0x000020, 0.35f));
    snprintf(buf, sizeof buf, "%d sides", n);
    cv_text(&C, tx, 260, buf, 44, rgb(0xffffff, 1));
    cv_circle(&C, tx + 14, 312, 10, rgb(0x6bdc6b, 1));
    snprintf(buf, sizeof buf, "inside:   %.5f", in);
    cv_text(&C, tx + 36, 324, buf, 36, rgb(0xb8f5b8, 1));
    cv_circle(&C, tx + 14, 362, 10, rgb(0xff7bd5, 1));
    snprintf(buf, sizeof buf, "outside: %.5f", out);
    cv_text(&C, tx + 36, 374, buf, 36, rgb(0xffc0ea, 1));
    cv_text(&C, tx, 440, "pi is trapped between them:", 28, rgb(0xc9d6ff, 1));
    snprintf(buf, sizeof buf, "%.4f  <  pi  <  %.4f", in, out);
    cv_text(&C, tx, 490, buf, 38, rgb(0xfff1a8, 1));
    cv_text(&C, tx, 545, "More sides, tighter squeeze!", 28, rgb(0xc9d6ff, 1));
    /* stage dots */
    for (int i = 0; i < 5; i++) cv_circle(&C, tx + 10 + i * 34, 575 - 0, 8, i <= stage ? rgb(0xffd93d, 1) : rgb(0xffffff, 0.25f));
}

static void draw_letsgo(float t) {
    float a = clampf(t * 1.5f, 0, 1);
    float pulse = 1 + 0.04f * sinf(t * 4);
    cv_text_center(&C, W / 2, 300, "Let's find the digits...", 80 * pulse, rgb(0xffffff, a));
    cv_text_center(&C, W / 2, 420, "forever!", 110 * pulse, rgb(0xffd93d, a));
    const char *s = "3141592653589793238462643383279502884197";
    float x = W / 2 - 20 * 30;
    for (int i = 0; i < 40; i++) { char ch[2] = { s[i], 0 }; float y = 540 + sinf(t * 3 + i * 0.5f) * 10; cv_text(&C, x + i * 30, y, ch, 44, dcol(s[i] - '0', a)); }
}

static void draw_intro(float it) {
    int ph = 0; float st = it;
    while (ph < 3 && st >= PH_END[ph]) { st -= PH_END[ph]; ph++; }
    draw_background(it, ph >= 2);
    if (ph == 0) {
        float a = clampf(it * 1.2f, 0, 1);
        cv_text_center(&C, W / 2, 250, "Pi Forever", 130, rgb(0xffffff, a));
        /* big pi symbol drawn as coloured digits */
        const char *s = "3.14159265358979";
        float x = W / 2 - text_width(s, 70) / 2;
        for (int i = 0; s[i]; i++) { char ch[2] = { s[i], 0 }; float y = 380 + sinf(it * 2.5f + i * 0.6f) * 8; cv_text(&C, x, y, ch, 70, s[i] == '.' ? rgb(0xffffff, a) : dcol(s[i] - '0', a)); x += text_width(ch, 70); }
        float b = clampf((it - 2.0f) * 1.2f, 0, 1);
        cv_text_center(&C, W / 2, 520, "How many times does a circle's diameter", 46, rgb(0xfff1a8, b));
        cv_text_center(&C, W / 2, 575, "fit around its edge?", 46, rgb(0xfff1a8, b));
    } else if (ph == 1) draw_wheel_scene(st + 0.0f);
    else if (ph == 2) draw_polygon_scene(st);
    else draw_letsgo(st);
    cv_text_right(&C, W - 30, H - 24, "A  skip intro", 24, rgb(0xffffff, 0.55f));
}


/* ---------------------------------------------------------------- main views */
static int dash_on = 1;
static int subject = 0; /* 0 menu, 1 pi, 2 golden ratio, 3 primes, 4 doubling */
static int menu_enabled = 1;
static int waiting_start = 0;
static int gen_started = 0;
static int started_for[5];
static int g_owner = 0;
static double saved_shown[5];
static int saved_view[5];
static int menu_sel = 0;
static int view_mode = 0;   /* 0 digit trail spiral, 1 pi walk, 2 digit river */
#define NTRAIL 48
/* displayed digit index (fractional) so digits glide even when they arrive in bursts */
static double shown = 0;
static double pace_target, pace_batch_t, pace_interval, pace_rate = 900;
static int pace_subject = -1;
static void pace_release(double target, double dt) {
    double now = now_s();
    if (pace_subject != subject) {
        pace_subject = subject;
        pace_target = 0;
        pace_batch_t = now;
        pace_interval = 0;
        pace_rate = 900;
    }
    if (target + 0.5 < pace_target) { /* generator restarted */
        pace_target = 0;
        pace_interval = 0;
        pace_batch_t = now;
    }
    if (target > pace_target + 0.5) {
        double interval = now - pace_batch_t;
        if (pace_target > 0 && interval > 0.05) pace_interval = interval;
        pace_batch_t = now;
        double backlog = target - shown;
        if (backlog < 0) backlog = 0;
        double predicted = pace_interval > 0 ? pace_interval * 4.2 : 0.55;
        if (predicted < 0.40) predicted = 0.40;
        pace_rate = backlog / predicted;
        if (pace_rate < 8.0 && backlog > 0) pace_rate = 8.0;
        pace_target = target;
    }
    if (shown < target) {
        shown += pace_rate * dt;
        if (shown > target) shown = target;
    }
}


/* Time machine: reveal rate follows a computer era. Top steps are the Pi itself. */
typedef struct { const char *name, *year, *fact; double rate; int helpers; int approx; } era_t;
static const era_t ERAS[] = {
    { "Pen and paper", "by hand", "A person working with a pen and paper.", 527.0 / (20.0 * 365.25 * 86400.0), 0, 1 },
    { "ENIAC", "1949", "Filled a room and used thousands of valves.", 2037.0 / (70.0 * 3600.0), 1, 0 },
    { "IBM 704", "1958", "A mainframe of tall cabinets and tape drives.", 10000.0 / (1.7 * 3600.0), 1, 0 },
    { "IBM 7090", "1961", "Worked out 100,265 digits of pi in 8.7 hours.", 100265.0 / (8.7 * 3600.0), 1, 0 },
    { "CDC 7600", "1973", "One of the fastest computers of its day.", 1001250.0 / (23.3 * 3600.0), 1, 0 },
    { "BBC Micro", "1980s", "A home micro many children learned on.", 20.0, 1, 1 },
    { "1990s PC", "1990s", "A beige desktop computer with a chunky monitor.", 400.0, 1, 1 },
    { "2000s laptop", "2000s", "A portable computer that fits in a school bag.", 4000.0, 1, 1 },
    { "Raspberry Pi 5", "today", "1 helper, full speed.", 9400.0, 1, 1 },
    { "Raspberry Pi 5", "today", "2 helpers, full speed.", 15500.0, 2, 1 },
};
static int era = 2; /* IBM 704, 1958. Pen and paper and ENIAC are slower steps below. */
static int era_count = 10;
static int era_full(void) { return era >= era_count - 2; }
static double dbl_human_rate(int digits);
static int dbl_shown_digits(void);
static double era_rate(void) {
    if (era == 0) {
        if (subject == 3) return 0.25;   /* about one prime check every 4 seconds */
        if (subject == 4) return dbl_human_rate(dbl_shown_digits());
        return ERAS[0].rate;             /* Shanks: about 527 correct digits over about 20 years */
    }
    return ERAS[era].rate;
}


/* ---------------------------------------------------------------- menu and golden ratio */
static void draw_menu(float t) {
    draw_background(t, 0);
    cv_text_center(&C, W / 2, 110, "Choose a number to explore", 56, rgb(0xffffff, 1));
    const char *names[4] = { "Pi Forever", "Golden ratio & Fibonacci", "Prime Numbers", "Doubling" };
    const char *subs[4] = { "How many diameters fit around a circle?", "Rabbits, sunflowers, and a special spiral", "Numbers with exactly two factors", "1, 2, 4, 8, 16, and on forever" };
    for (int i = 0; i < 4; i++) {
        float y = 150 + i * 124;
        col bg = menu_sel == i ? rgb(0xffd93d, 0.22f) : rgb(0x05061a, 0.55f);
        cv_rrect(&C, 220, y, 840, 108, 24, bg);
        cv_rrect_line(&C, 220, y, 840, 108, 24, menu_sel == i ? 4 : 2, menu_sel == i ? rgb(0xffd93d, 1) : rgb(0xffffff, 0.2f));
        cv_text_center(&C, W / 2, y + 48, names[i], 40, rgb(0xffffff, 1));
        cv_text_center(&C, W / 2, y + 84, subs[i], 22, rgb(0xc9d6ff, 0.9f));
    }
    cv_text_center(&C, W / 2, 690, "Up/Down  choose      A  start      B or Back  quit", 22, rgb(0xffffff, 0.78f));
}

static void draw_bunny(float x, float y, float s, float a) {
    col fur = rgb(0xf4efe6, a), ear = rgb(0xffb6c8, a), eye = rgb(0x1a1a2e, a);
    cv_circle(&C, x - 10 * s, y - 28 * s, 8 * s, fur);
    cv_circle(&C, x + 10 * s, y - 28 * s, 8 * s, fur);
    cv_circle(&C, x - 10 * s, y - 30 * s, 4 * s, ear);
    cv_circle(&C, x + 10 * s, y - 30 * s, 4 * s, ear);
    cv_circle(&C, x, y, 22 * s, fur);
    cv_circle(&C, x - 7 * s, y - 4 * s, 2.4f * s, eye);
    cv_circle(&C, x + 7 * s, y - 4 * s, 2.4f * s, eye);
    cv_circle(&C, x, y + 4 * s, 2.2f * s, rgb(0xff8fa0, a));
}

static void draw_golden_intro(float it) {
    draw_background(it, 0);
    float a = clampf(it * 1.1f, 0, 1);
    cv_text_center(&C, W / 2, 70, "Golden ratio & Fibonacci", 58, rgb(0xffffff, a));
    cv_text_center(&C, W / 2, 120, "A rabbit story: each month, grown-up pairs have a new pair", 28, rgb(0xfff1a8, a));
    /* months of rabbit pairs: 1, 1, 2, 3, 5, 8 */
    const int pairs[] = { 1, 1, 2, 3, 5, 8 };
    int months = 1 + (int)clampf((it - 1.5f) * 0.7f, 0, 5);
    for (int m = 0; m < months; m++) {
        float x = 120 + m * 190;
        cv_text_center(&C, x, 175, m == 0 ? "month 1" : "", 20, rgb(0xc9d6ff, 0));
        char lab[32]; snprintf(lab, sizeof lab, "month %d", m + 1);
        cv_text_center(&C, x, 168, lab, 22, rgb(0xc9d6ff, a));
        int n = pairs[m];
        for (int k = 0; k < n; k++) {
            float bx = x + ((k % 4) - (n < 4 ? (n - 1) / 2.0f : 1.5f)) * 36;
            float by = 230 + (k / 4) * 42;
            draw_bunny(bx, by, 0.72f, a);
        }
        char cnt[16]; snprintf(cnt, sizeof cnt, "%d", n);
        cv_text_center(&C, x, 330, cnt, 36, rgb(0xffd93d, a));
    }
    float b = clampf((it - 9.0f) * 0.7f, 0, 1);
    cv_text_center(&C, W / 2, 400, "1, 1, 2, 3, 5, 8, 13, 21, ...   each number adds the two before it", 28, rgb(0xffffff, b));
    float c = clampf((it - 12.0f) * 0.7f, 0, 1);
    /* golden split */
    float x0 = 220, x1 = 1060, y = 490;
    float cut = x0 + (x1 - x0) * 0.618034f;
    cv_line(&C, x0, y, cut, y, 10, rgb(0xffd93d, c));
    cv_line(&C, cut, y, x1, y, 10, rgb(0xff7bd5, c));
    cv_circle(&C, cut, y, 9, rgb(0xffffff, c));
    cv_text_center(&C, (x0 + cut) / 2, y - 22, "long part", 24, rgb(0xffd93d, c));
    cv_text_center(&C, (cut + x1) / 2, y - 22, "short part", 24, rgb(0xff7bd5, c));
    cv_text_center(&C, W / 2, 545, "The whole line is to the long part as the long part is to the short part.", 26, rgb(0xfff1a8, c));
    float d = clampf((it - 15.0f) * 0.7f, 0, 1);
    cv_text_center(&C, W / 2, 610, "Divide neighbouring Fibonacci numbers and you get closer to 1.6180339887...", 28, rgb(0xffffff, d));
    cv_text_right(&C, W - 30, H - 24, "A  skip intro", 24, rgb(0xffffff, 0.55f));
}

#include "fib_spiral.h"

static void draw_sunflower(const snap *s, float t) {
    draw_background(t, 0);
    float cx = dash_on ? 450 : 640, cy = 430;
    int seeds = 80 + (int)shown * 2;
    if (seeds > 700) seeds = 700;
    if (seeds > (int)s->n * 3 + 40) seeds = (int)s->n * 3 + 40;
    const float ga = 2.39996323f; /* golden angle, about 137.5 degrees */
    /* Keep the flower below the title and above the controls, even at 700 seeds. */
    float scale = dash_on ? 8.2f : 8.6f;
    for (int i = 0; i < seeds; i++) {
        float r = scale * sqrtf((float)i + 0.5f);
        float ang = i * ga + t * 0.05f;
        float x = cx + cosf(ang) * r;
        float y = cy + sinf(ang) * r;
        float sz = 4.5f + 2.5f * (float)i / (float)seeds;
        int d = s->n ? SNAP[i % (int)s->n] : 0;
        cv_circle(&C, x, y, sz, dcol(d, 0.9f));
    }
    cv_text_center(&C, cx, 108, "Sunflower seeds follow the golden angle", 36, rgb(0xffffff, 0.95f));
    cv_text_center(&C, cx, 142, "each new seed turns about 137.5 degrees from the one before", 22, rgb(0xc9d6ff, 0.85f));
}

static void draw_digit_str(float x, float y, int d, float size, float a, int center) {
    char ch[2] = { (char)('0' + d), 0 };
    col k = dcol(d, a);
    if (center) { float w = text_width(ch, size); x -= w / 2; }
    /* glow */
    col g = dcol(d, a * 0.18f);
    cv_text_center(&C, x + text_width(ch, size) / 2, y, ch, size * 1.04f, g);
    cv_text(&C, x, y, ch, size, k);
}

/* trail curve: arc length L (px) from the first trailing slot -> position. Starts left of the newest digit and
 * sweeps up and to the left, bending gradually. */
static void trail_curve(float L, float hx, float hy, float spread, float *x, float *y) {
    float k = 0.0013f / spread;                  /* curvature */
    float th = 0.12f + k * L;
    if (th > 1.25f) th = 1.25f;
    /* integrate numerically (cheap: fixed steps) */
    float x0 = hx - 150.0f * spread, y0 = hy - 10.0f;
    int n = 24; float dl = L / n;
    for (int i = 0; i < n; i++) {
        float t = 0.12f + k * (i + 0.5f) * dl; if (t > 1.25f) t = 1.25f;
        x0 -= cosf(t) * dl; y0 -= sinf(t) * dl;
    }
    *x = x0; *y = y0;
    (void)th;
}
static float trail_size(float fi) { return 124.0f / (1.0f + fi * 0.085f); }
static void spiral_point(float age, float cx, float cy, float spread, float *x, float *y, float *persp) {
    /* Vortex: age 0 is the newest digit, big on the outer edge.
       Older digits wind inwards, opposite the previous outward direction,
       into tighter loops that shrink toward the centre vanishing point. */
    if (age < 0) age = 0;
    const float turns = 5.8f;
    const float count = 250.0f;
    const float R = 292.0f;
    const float Rin = 7.0f;
    float span = turns * 6.2831853f;
    float b = logf(R / Rin) / span;
    float theta = -0.55f - age * (span / count);
    float radius = R * expf(-b * age * (span / count));
    if (age > count) {
        radius = Rin * expf(-0.08f * (age - count));
    }
    *persp = radius / R;
    *x = cx + cosf(theta) * radius * spread;
    *y = cy + sinf(theta) * radius * spread * 0.78f;
}
#include "vortex.h"
static void draw_trail(const snap *s, float t) {
    draw_background(t, 0);
    double head = VX.head;
    long newest = (long)VX.born - 1;
    float cx = dash_on ? 455 : 640, cy = 348;
    float spread = dash_on ? 0.92f : 1.08f;
    enum { NT = 270 };
    static float blur_amt;
    float want_blur = vortex_blur_target();
    blur_amt += (want_blur - blur_amt) * 0.08f;
    if (blur_amt < 0.01f) blur_amt = 0;
    /* Faint spiral guide only while the digits are readable. */
    if (blur_amt < 0.98f) {
        float guide = 1.0f - blur_amt;
        float gx = 0, gy = 0;
        for (int k = 0; k <= 520; k++) {
            float age = (float)k / 520.0f * (float)NT;
            float x, y, p;
            spiral_point(age, cx, cy, spread, &x, &y, &p);
            float fade = clampf(p * 1.4f, 0.04f, 1.0f) * guide;
            if (k) cv_line(&C, gx, gy, x, y, 1.6f, rgb(0xdde6ff, 0.16f * fade));
            gx = x; gy = y;
        }
    }
    vortex_shimmer(cx, cy, spread, 1.0f, head, t, blur_amt, (float)NT);
    for (int i = NT; i >= 0; i--) {
        long vk = newest - i;
        if (vk < 0) continue;
        float age = (float)(head - (double)(vk + 1));
        if (age < 0 || age > (float)NT) continue;
        const vortex_item *v = &VX.item[(uint64_t)vk % VORTEX_CAP];
        if (v->index >= s->n) continue;
        float x, y, p, size, fog, glow;
        spiral_point(age, cx, cy, spread, &x, &y, &p);
        vortex_style(age, 70.0f, 0.55f, (float)NT, &size, &fog, &glow);
        if (getenv("PF_VORTEX_TRACE"))
            fprintf(stderr, "V %ld %llu %.6f %.6f %.6f %.6f\n", vk, (unsigned long long)v->index, age, 292.0f*p, size, fog);
        if (size < 3.0f || fog <= 0.002f) continue;
        float vis = 1.0f - blur_amt;
        vis *= vis;
        fog *= vis;
        glow *= vis;
        if (fog <= 0.002f) continue;
        int d = SNAP[v->index] % 10;
        if (glow > 0.002f) cv_glow(&C, x, y, size * 0.95f, dcol(d, 0.34f * glow));
        char ch[2] = { (char)('0' + d), 0 };
        if (glow > 0.002f) cv_text_center(&C, x, y + size * 0.36f, ch, size * 1.04f, dcol(d, fog * 0.18f * glow));
        cv_text_center(&C, x, y + size * 0.36f, ch, size, dcol(d, fog));
    }
    /* Decimal point sits between the leading 3 and the next digit, and travels
       inward with them. It is not a fixed centre glyph. */
    if (blur_amt < 0.55f && newest >= 0) {
        long lead = -1;
        for (long vk = newest; vk >= 0 && vk > newest - (long)VORTEX_CAP; vk--) {
            const vortex_item *v = &VX.item[(uint64_t)vk % VORTEX_CAP];
            if (v->index == 0) { lead = vk; break; }
            if (v->index < 0) break;
        }
        if (lead >= 0) {
            float age = (float)(head - (double)(lead + 1)) - 0.5f;
            if (age >= 0 && age <= (float)NT) {
                float x, y, p, size, fog, glow;
                spiral_point(age, cx, cy, spread, &x, &y, &p);
                vortex_style(age, 70.0f, 0.55f, (float)NT, &size, &fog, &glow);
                fog *= 1.0f - blur_amt;
                if (size >= 3.0f && fog > 0.02f) {
                    float dot = fmaxf(2.2f, size * 0.16f);
                    cv_circle(&C, x, y + size * 0.28f, dot, rgb(0xfff6c8, fog));
                }
            }
        }
    }
    if (newest >= 0) {
        char buf[64], num[32];
        fmt_commas(num, (uint64_t)shown);
        snprintf(buf, sizeof buf, "digit %s", num);
        cv_text_center(&C, cx, 668, buf, 30, rgb(0xffffff, 0.9f));
    }
    cv_text(&C, 36, 650, "Pi Forever", 36, rgb(0xffffff, 0.8f));
    (void)s; (void)t;
}

/* pi walk: turtle walks, turning by digit*36 degrees, coloured by digit */
#define WALK_MAX 6000
static float walk_x[WALK_MAX], walk_y[WALK_MAX];
static int walk_n = 0;
static void walk_build(uint64_t upto) {
    if ((uint64_t)walk_n > upto) walk_n = 0;
    if (walk_n == 0) { walk_x[0] = 0; walk_y[0] = 0; walk_n = 1; }
    while ((uint64_t)walk_n <= upto && walk_n < WALK_MAX) {
        int d = SNAP[walk_n - 1];
        float ang = d * 3.14159265f / 5.0f + walk_n * 0.0f;
        /* heading accumulates */
        static float heading; if (walk_n == 1) heading = 0;
        heading += d * 3.14159265f / 5.0f;
        (void)ang;
        walk_x[walk_n] = walk_x[walk_n - 1] + cosf(heading) * 10;
        walk_y[walk_n] = walk_y[walk_n - 1] + sinf(heading) * 10;
        walk_n++;
    }
}
static col age_colour(float age, float alpha) {
    /* old: deep violet/blue, middle: teal, new: warm gold */
    col c0 = rgb(0x5a4bd8, alpha), c1 = rgb(0x2ed8c3, alpha), c2 = rgb(0xffd93d, alpha), c3 = rgb(0xff7bd5, alpha);
    if (age < 0.4f) return mixc(c0, c1, age / 0.4f);
    if (age < 0.8f) return mixc(c1, c2, (age - 0.4f) / 0.4f);
    return mixc(c2, c3, (age - 0.8f) / 0.2f);
}
static void draw_walk(const snap *s, float t) {
    draw_background(t, 0);
    uint64_t upto = (uint64_t)shown;
    if (upto > WALK_MAX - 1) upto = WALK_MAX - 1;
    walk_build(upto);
    int n = walk_n;
    /* show only the newest stretch so the path stays large and readable */
    int first = n > 220 ? n - 220 : 0;
    if (n < 2) return;
    float mnx = 1e9, mny = 1e9, mxx = -1e9, mxy = -1e9;
    for (int i = first; i < n; i++) { mnx = fminf(mnx, walk_x[i]); mxx = fmaxf(mxx, walk_x[i]); mny = fminf(mny, walk_y[i]); mxy = fmaxf(mxy, walk_y[i]); }
    float bw = dash_on ? 820 : 1120, bh = 540;
    float cx = dash_on ? 470 : 640;
    float sc = fminf(bw / fmaxf(mxx - mnx, 1), bh / fmaxf(mxy - mny, 1)); if (sc > 4.5f) sc = 4.5f;
    float ox = cx - (mnx + mxx) / 2 * sc, oy = 400 - (mny + mxy) / 2 * sc;
    for (int i = first + 1; i < n; i++) {
        float age = (float)(i - first) / (float)(n - first);
        float alpha = 0.45f + 0.55f * age;
        float th = 1.6f + 1.6f * age;
        cv_line(&C, ox + walk_x[i-1] * sc, oy + walk_y[i-1] * sc, ox + walk_x[i] * sc, oy + walk_y[i] * sc, th, age_colour(age, alpha));
    }
    float hx = ox + walk_x[n-1] * sc, hy = oy + walk_y[n-1] * sc;
    int d = SNAP[n - 2 >= 0 ? n - 2 : 0];
    cv_glow(&C, hx, hy, 44, dcol(d, 0.5f));
    cv_circle(&C, hx, hy, 24, rgb(0xffffff, 0.95f));
    draw_digit_str(hx, hy + 15, d, 40, 1, 1);
    cv_text_center(&C, cx, 118, "The pi walk: each digit turns the turtle", 34, rgb(0xffffff, 0.9f));
    cv_text_center(&C, cx, 150, "the newest 220 steps: older ones blue and thin, newer ones gold and bright", 22, rgb(0xc9d6ff, 0.8f));
    (void)s; (void)t;
}

static void draw_river(const snap *s, float t) {
    draw_background(t, 0);
    /* big digits flowing in from the right, newest large in the middle */
    double head = shown;
    long newest = (long)floor(head) - 1;
    float frac = (float)(head - floor(head));
    float cx = dash_on ? 455 : 640, cy = 420;
    float step = dash_on ? 62.0f : 78.0f;
    float right_limit = dash_on ? 930.0f : (float)W + 80.0f;
    for (int i = -6; i <= 14; i++) {
        long idx = newest - i;
        if (idx < 0 || (uint64_t)idx >= s->n) continue;
        float fi = i + frac;
        float x = cx - fi * step;
        float size = i == 0 ? (dash_on ? 210.0f : 260.0f) : (dash_on ? 88.0f : 110.0f) / (1 + fabsf(fi) * 0.05f);
        if (x < -80 || x - size * 0.45f > right_limit) continue;
        float a = i == 0 ? 1 : clampf(1 - fabsf(fi) / 12.0f, 0.15f, 0.85f);
        /* Fade digits that would run under the dashboard. */
        if (dash_on && x + size * 0.42f > 940.0f) {
            float over = (x + size * 0.42f - 940.0f) / (size * 0.7f);
            a *= clampf(1.0f - over, 0.0f, 1.0f);
            if (a < 0.02f) continue;
        }
        float y = cy + (i == 0 ? 0 : 40);
        if (i == 0) cv_glow(&C, x, y - 80, dash_on ? 190 : 240, dcol(SNAP[idx], 0.35f));
        draw_digit_str(x, y, SNAP[idx], size, a, 1);
    }
    cv_line(&C, 60, cy + 70, dash_on ? 930 : W - 60, cy + 70, 3, rgb(0xffffff, 0.2f));
    (void)t;
}

/* ---------------------------------------------------------------- dashboard */
static void cpu_sample(float *total_pct, float *proc_pct, int cores[4], float core_pct[4]);
static void draw_dashboard(const snap *real, float t, int power) {
    static uint64_t seen, counts[10];
    static int run_d, run_l, best_r, best_d;
    static uint64_t best_p;
    uint64_t visible = (uint64_t)shown;
    if (visible > real->n) visible = real->n;
    if (visible < seen) {
        seen = 0; memset(counts, 0, sizeof counts);
        run_d = run_l = best_r = best_d = 0; best_p = 0;
    }
    for (; seen < visible; seen++) {
        int d = SNAP[seen] % 10;
        counts[d]++;
        if (run_l && d == run_d) run_l++; else { run_d = d; run_l = 1; }
        if (run_l > best_r) { best_r = run_l; best_d = d; best_p = seen - run_l + 2; }
    }
    snap revealed = *real;
    revealed.n = visible;
    memcpy(revealed.count, counts, sizeof counts);
    revealed.best_run = best_r; revealed.best_digit = best_d; revealed.best_pos = best_p;
    const snap *s = &revealed;
    float x = 960, y = 20, w = 305, h = 680;
    cv_rrect(&C, x, y, w, h, 26, rgb(0x05061a, 0.62f));
    cv_rrect_line(&C, x, y, w, h, 26, 2, rgb(0xffffff, 0.18f));
    char buf[96], num[40];
    cv_text(&C, x + 22, y + 46, "Dashboard", 34, rgb(0xffffff, 0.95f));
    float yy = y + 92;
    cv_text(&C, x + 22, yy, "Digits counted", 22, rgb(0xaebcff, 1));
    fmt_commas(num, s->n); cv_text_right(&C, x + w - 22, yy + 36, num, 42, rgb(0xfff1a8, 1));
    { char nb[40], sb[64]; fmt_commas(nb, real->n); snprintf(sb, sizeof sb, "worked out behind: %s", nb);
      cv_text_right(&C, x + w - 22, yy + 60, sb, 18, rgb(0xaebcff, 0.85f)); }
    yy += 78;
    cv_text(&C, x + 22, yy, "Digits per second", 22, rgb(0xaebcff, 1));
    { double rate = era_rate(); if (era_full() && s->dps > 0) rate = s->dps; else if (s->paused) rate = s->slow_stop ? 0 : fmin(rate, s->dps);
      if (rate >= 1000) fmt_commas(buf, (uint64_t)llround(rate));
      else snprintf(buf, sizeof buf, rate >= 100 ? "%.0f" : rate >= 1 ? "%.1f" : "%.3f", rate); }
    cv_text_right(&C, x + w - 22, yy + 34, buf, 38, rgb(0x6bdc6b, 1));
    yy += 70;
    cv_text(&C, x + 22, yy, "Time running", 22, rgb(0xaebcff, 1));
    fmt_time(buf, s->elapsed); cv_text_right(&C, x + w - 22, yy + 32, buf, 34, rgb(0xffffff, 1));
    yy += 62;
    cv_text(&C, x + 22, yy, "How often each digit appears", 22, rgb(0xaebcff, 1));
    /* bar chart */
    float bx = x + 22, bw = w - 44, by = yy + 16, bh = 84;
    uint64_t mx = 1; for (int d = 0; d < 10; d++) if (s->count[d] > mx) mx = s->count[d];
    float expect = s->n / 10.0f;
    for (int d = 0; d < 10; d++) {
        float bwid = bw / 10 - 5;
        float hgt = bh * (float)s->count[d] / (mx * 1.08f);
        cv_rrect(&C, bx + d * (bw / 10) + 2, by + bh - hgt, bwid, hgt, 4, dcol(d, 0.95f));
        char ch[2] = { (char)('0' + d), 0 };
        cv_text_center(&C, bx + d * (bw / 10) + 2 + bwid / 2, by + bh + 20, ch, 18, rgb(0xffffff, 0.8f));
    }
    if (s->n > 50) { float ey = by + bh - bh * expect / (mx * 1.08f); cv_line(&C, bx, ey, bx + bw, ey, 2, rgb(0xffffff, 0.6f)); }
    yy += 144;
    cv_text(&C, x + 22, yy, "Longest run of repeats", 22, rgb(0xaebcff, 1));
    if (s->best_run > 0) {
        char run[16]; for (int i = 0; i < s->best_run && i < 12; i++) run[i] = (char)('0' + s->best_digit); run[s->best_run < 12 ? s->best_run : 12] = 0;
        cv_text(&C, x + 22, yy + 34, run, 32, dcol(s->best_digit, 1));
        fmt_commas(num, s->best_pos); snprintf(buf, sizeof buf, "at %s", num); cv_text_right(&C, x + w - 22, yy + 32, buf, 24, rgb(0xffffff, 0.8f));
    }
    if (s->best_run >= 6 && s->best_digit == 9) {
        const char *fn = (s->best_pos >= 762 && s->best_pos <= 764) ? "the Feynman point!" : "six or more 9s in a row!";
        cv_text(&C, x + 22, yy + 60, fn, 22, rgb(0xfff1a8, 0.95f));
        yy += 26;
    }
    yy += 66;
    /* power + cores */
    cv_text(&C, x + 22, yy, "Helpers", 22, rgb(0xaebcff, 1));
    for (int i = 0; i < 2; i++) {
        float px = x + 150 + i * 52;
        cv_rrect(&C, px, yy - 20, 42, 24, 6, i < ERAS[era].helpers ? rgb(0xffd93d, 0.95f) : rgb(0xffffff, 0.15f));
    }
    yy += 34;
    cv_text(&C, x + 22, yy, "Core activity", 18, rgb(0xaebcff, 0.9f));
    yy += 22;
    float tot, proc; float cp[4]; int cc[4];
    cpu_sample(&tot, &proc, cc, cp);
    for (int i = 0; i < 4; i++) {
        float px = x + 22 + i * 68;
        cv_rrect(&C, px, yy, 56, 14, 5, rgb(0xffffff, 0.12f));
        cv_rrect(&C, px, yy, 56 * clampf(cp[i] / 100, 0, 1), 14, 5, rgb(0x4aa8ff, 0.95f));
        snprintf(buf, sizeof buf, "core %d", i + 1); cv_text_center(&C, px + 28, yy + 34, buf, 16, rgb(0xffffff, 0.7f));
    }
    yy += 62;
    cv_text(&C, x + 22, yy, "Memory used", 22, rgb(0xaebcff, 1));
    snprintf(buf, sizeof buf, "%.1f MB", s->mem / 1048576.0); cv_text_right(&C, x + w - 22, yy, buf, 26, rgb(0xffffff, 1));
    yy += 30;
    snprintf(buf, sizeof buf, "%s %s", ERAS[era].name, ERAS[era].year); cv_text(&C, x + 22, yy, buf, 20, rgb(0xffffff, 0.85f)); (void)proc;
    if (s->paused) cv_text(&C, x + 22, yy + 28, subject == 2 ? "Memory limit: keeping every digit" : "Memory limit: finding digits slowly", 16, rgb(0xffd93d, 1));
    (void)t;
}

/* CPU usage from /proc/stat and /proc/self/stat */
static long long cpu_prev_idle[5], cpu_prev_tot[5];
static long long proc_prev; static double proc_prev_t;
static long long read_self_ticks(void) {
    FILE *f = fopen("/proc/self/stat", "r"); if (!f) return 0;
    char buf[1024]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
    char *p = strrchr(buf, ')'); if (!p) return 0;
    long long v[20]; int k = 0; p += 2;
    char *tok = strtok(p, " ");
    int idx = 2;
    while (tok && k < 15) { if (idx == 13 || idx == 14) v[k++] = atoll(tok); tok = strtok(0, " "); idx++; }
    return v[0] + v[1];
}
static double cpu_last_t;
static float cpu_core[4], cpu_proc, cpu_tot;
static void cpu_sample(float *total_pct, float *proc_pct, int cores[4], float core_pct[4]) {
    double t = now_s();
    if (t - cpu_last_t > 0.5) {
        cpu_last_t = t;
        FILE *f = fopen("/proc/stat", "r");
        if (f) {
            char line[256]; int ci = 0;
            while (fgets(line, sizeof line, f)) {
                if (strncmp(line, "cpu", 3)) break;
                long long u, n, sy, id, io, ir, si, st;
                char name[8];
                if (sscanf(line, "%s %lld %lld %lld %lld %lld %lld %lld %lld", name, &u, &n, &sy, &id, &io, &ir, &si, &st) < 5) continue;
                int k = name[3] ? atoi(name + 3) + 1 : 0;
                if (k > 4) continue;
                long long idle = id + io, tot = u + n + sy + id + io + ir + si + st;
                long long di = idle - cpu_prev_idle[k], dt = tot - cpu_prev_tot[k];
                float pct = dt > 0 ? 100.0f * (dt - di) / dt : 0;
                if (k == 0) cpu_tot = pct; else cpu_core[k - 1] = pct;
                cpu_prev_idle[k] = idle; cpu_prev_tot[k] = tot;
                ci++;
            }
            fclose(f);
        }
        long long pt = read_self_ticks();
        if (proc_prev_t > 0) cpu_proc = (float)((pt - proc_prev) / (double)sysconf(_SC_CLK_TCK) / (t - proc_prev_t) * 100.0);
        proc_prev = pt; proc_prev_t = t;
    }
    *total_pct = cpu_tot; *proc_pct = cpu_proc;
    for (int i = 0; i < 4; i++) { core_pct[i] = cpu_core[i]; cores[i] = i; }
}

/* ---------------------------------------------------------------- settings / power */
static int settings_on = 0;
static int power = 1;          /* 1..4 */
static int mem_cap_idx = 0;    /* 0 = no cap */
static const size_t MEM_CAPS[4] = { 0, 64u << 20, 256u << 20, 1024u << 20 };
static int settings_row = 0;
static void draw_era_icon(int e, float cx, float cy, float sc) {
    if (e == 0) { /* pen and paper */
        cv_rrect(&C, cx - 62*sc, cy - 52*sc, 104*sc, 104*sc, 6, rgb(0xf4efe2, 1));
        for (int i = 0; i < 5; i++) cv_line(&C, cx - 48*sc, cy - 32*sc + i*17*sc, cx + 28*sc, cy - 32*sc + i*17*sc, 2, rgb(0x8ea0d8, 0.85f));
        cv_line(&C, cx + 6*sc, cy + 46*sc, cx + 70*sc, cy - 46*sc, 9*sc, rgb(0xffd93d, 1));
        cv_line(&C, cx + 2*sc, cy + 52*sc, cx + 8*sc, cy + 44*sc, 5*sc, rgb(0x3a3a4a, 1));
        cv_circle(&C, cx + 70*sc, cy - 46*sc, 5*sc, rgb(0xff9f43, 1));
        return;
    }
    e--; /* later icons keep their original era numbers */
    col ink = rgb(0xdde6ff, 0.95f), dim = rgb(0x8ea0d8, 0.9f), glow = rgb(0xffd93d, 0.9f);
    if (e == 0) { /* room-sized valve machine */
        cv_rrect(&C, cx - 90*sc, cy - 40*sc, 180*sc, 80*sc, 6, dim);
        for (int i = 0; i < 6; i++) cv_rrect(&C, cx - 78*sc + i*26*sc, cy - 28*sc, 16*sc, 56*sc, 3, ink);
        for (int i = 0; i < 6; i++) cv_circle(&C, cx - 70*sc + i*26*sc, cy - 16*sc, 4*sc, glow);
    } else if (e <= 3) { /* mainframe cabinets */
        int n = e == 1 ? 3 : e == 2 ? 4 : 5;
        for (int i = 0; i < n; i++) {
            float x = cx - n*16*sc + i*32*sc;
            cv_rrect(&C, x, cy - 46*sc, 26*sc, 92*sc, 4, ink);
            cv_rrect(&C, x + 5*sc, cy - 34*sc, 16*sc, 10*sc, 2, glow);
            cv_circle(&C, x + 13*sc, cy + 10*sc, 5*sc, dim);
        }
    } else if (e == 4) { /* home micro */
        cv_rrect(&C, cx - 70*sc, cy - 8*sc, 140*sc, 36*sc, 6, ink);
        cv_rrect(&C, cx - 48*sc, cy - 52*sc, 96*sc, 42*sc, 6, dim);
        cv_rrect(&C, cx - 40*sc, cy - 46*sc, 80*sc, 30*sc, 3, rgb(0x102040, 1));
    } else if (e == 6) { /* laptop */
        cv_rrect(&C, cx - 62*sc, cy - 48*sc, 124*sc, 80*sc, 6, ink);
        cv_rrect(&C, cx - 52*sc, cy - 39*sc, 104*sc, 61*sc, 3, rgb(0x16325a, 1));
        float base[] = { cx-62*sc, cy+32*sc, cx+62*sc, cy+32*sc, cx+82*sc, cy+45*sc, cx-82*sc, cy+45*sc };
        cv_poly(&C, base, 4, dim);
    } else if (e == 5) { /* beige PC */
        cv_rrect(&C, cx - 78*sc, cy - 50*sc, 100*sc, 78*sc, 6, ink);
        cv_rrect(&C, cx - 68*sc, cy - 42*sc, 80*sc, 52*sc, 3, rgb(0x16325a, 1));
        cv_rrect(&C, cx + 32*sc, cy - 30*sc, 42*sc, 70*sc, 4, dim);
        cv_circle(&C, cx + 53*sc, cy - 8*sc, 5*sc, glow);
    } else { /* Raspberry Pi board */
        cv_rrect(&C, cx - 70*sc, cy - 42*sc, 140*sc, 84*sc, 8, rgb(0x1f8a4c, 1));
        cv_rrect(&C, cx - 18*sc, cy - 16*sc, 36*sc, 32*sc, 3, rgb(0x202020, 1));
        for (int i = 0; i < 8; i++) cv_circle(&C, cx - 56*sc + i*16*sc, cy - 30*sc, 3.5f*sc, glow);
        cv_rrect(&C, cx + 48*sc, cy + 8*sc, 18*sc, 22*sc, 2, dim);
    }
}
static void draw_settings(void) {
    float x = 190, y = 80, w = 900, h = 560;
    cv_rrect(&C, x, y, w, h, 30, rgb(0x05061a, 1.0f));
    cv_rrect_line(&C, x, y, w, h, 30, 3, rgb(0xffd93d, 0.6f));
    cv_text_center(&C, x + w / 2, y + 58, "Time machine", 52, rgb(0xffffff, 1));
    cv_text_center(&C, x + w / 2, y + 98, subject == 3 ? "Travel through computer history and change how fast the primes appear" : subject == 4 ? "Travel through computer history and change how fast the doublings appear" : subject == 2 ? "Travel through computer history and change how fast the digits appear" : "Travel through computer history and change how fast the digits appear", 24, rgb(0xaebcff, 1));
    draw_era_icon(era, x + 200, y + 280, 1.15f);
    char buf[96];
    snprintf(buf, sizeof buf, "%s  %s", ERAS[era].name, ERAS[era].year);
    cv_text(&C, x + 380, y + 210, buf, 40, rgb(0xfff1a8, 1));
    cv_text(&C, x + 380, y + 258, ERAS[era].fact, 22, rgb(0xffffff, 0.9f));
    double rate = era_rate();
    const char *unit = subject == 3 ? "primes" : subject == 4 ? "doublings" : "digits";
    if (era == 0) {
        if (subject == 3) snprintf(buf, sizeof buf, "about one prime every 4 seconds");
        else if (subject == 4) {
            double secs = rate > 0 ? 1.0 / rate : 3.0;
            snprintf(buf, sizeof buf, "about one doubling every %.0f seconds", secs);
        } else snprintf(buf, sizeof buf, "about one digit every 14 days");
    } else if (era_full()) snprintf(buf, sizeof buf, "full speed, about %.0f %s a second", ERAS[era].rate, unit);
    else if (ERAS[era].approx) snprintf(buf, sizeof buf, rate >= 100 ? "about %.0f %s a second" : "about %.1f %s a second", rate, unit);
    else if (rate < 1) snprintf(buf, sizeof buf, "%.3f %s a second (one every %.0f s)", rate, unit, 1.0/rate);
    else snprintf(buf, sizeof buf, "%.1f %s a second", rate, unit);
    cv_text(&C, x + 380, y + 310, buf, 28, rgb(0x6bdc6b, 1));
    if (era == 0) {
        if (subject == 3) snprintf(buf, sizeof buf, "Checking numbers by hand, one at a time.");
        else if (subject == 4) snprintf(buf, sizeof buf, "Each doubling is written out by hand, slower as numbers grow.");
        else snprintf(buf, sizeof buf, "Shanks: 527 correct digits of pi, over about 20 years.");
    } else if (era_full()) snprintf(buf, sizeof buf, "%d helper%s", ERAS[era].helpers, ERAS[era].helpers == 1 ? "" : "s");
    else snprintf(buf, sizeof buf, "%s are revealed at this era's pace", unit);
    cv_text(&C, x + 380, y + 352, buf, 22, rgb(0xc9d6ff, 0.9f));
    for (int i = 0; i < era_count; i++) {
        float px = x + 55 + i * 78;
        cv_circle(&C, px, y + 450, i == era ? 12 : 7, i == era ? rgb(0xffd93d, 1) : rgb(0xffffff, 0.25f));
    }
    if (settings_row == 1) cv_text(&C, x + 80, y + 510, "Memory limit", 24, rgb(0xffffff, 0.9f));
    else cv_text(&C, x + 80, y + 510, "D-pad or LB/RB  change era", 24, rgb(0xffffff, 0.75f));
    {
        char mb[40];
        if (mem_cap_idx == 0) snprintf(mb, sizeof mb, "Memory limit: automatic");
        else snprintf(mb, sizeof mb, "Memory limit: %zu MB", MEM_CAPS[mem_cap_idx] >> 20);
        cv_text_right(&C, x + w - 60, y + 510, mb, 24, rgb(0x6bdc6b, 1));
    }
    cv_text_center(&C, x + w / 2, y + h - 18, "Up/Down  era or memory limit     Left/Right  change     X or B  close", 20, rgb(0xffffff, 0.65f));
}


static void mile_set(const char *fmt, ...);
/* ---------------------------------------------------------------- sand line */
typedef struct { const char *name; double metres; int height; const char *phrase; const char *dist; } sand_mark;
static const sand_mark SAND[] = {
    { "a hamster", 0.08, 1, "as tall as a hamster!" },
    { "a cat", 0.25, 1, "as tall as a cat!" },
    { "a dog", 0.50, 1, "as tall as a dog!" },
    { "a person", 1.70, 1, "as tall as a person!" },
    { "a lamp post", 4.0, 1, "as tall as a lamp post!" },
    { "a double-decker bus", 4.4, 1, "as tall as a double-decker bus!" },
    { "a block of flats", 18.0, 1, "as tall as a block of flats!" },
    { "an office tower", 100.0, 1, "as tall as an office tower!" },
    { "a skyscraper", 300.0, 1, "as tall as a skyscraper!" },
    { "Tring", 48557.8, 0, "as far as Tring!" },
    { "Paris", 343556.5, 0, "as far as Paris!" },
    { "Dubai", 5473437.3, 0, "as far as Dubai!" },
    { "Hong Kong", 9623009.4, 0, "as far as Hong Kong!", 0 },
    { "Wellington", 18814034.4, 0, "as far as Wellington!", 0 },
    { "the Moon", 384400000.0, 0, "as far as the Moon!", 0 },
    { "the Sun", 149600000000.0, 0, "as far as the Sun, about 149.6 million km away!", "about 149.6 million km" },
    { "Jupiter", 778000000000.0, 0, "as far as Jupiter, about 778 million km away!", "about 778 million km" },
    { "Voyager 2", 21784907388345.0, 0, "as far as Voyager 2, about 145.6 AU from Earth on 31 December 2026!", "about 145.6 AU, 31 Dec 2026" },
    { "Proxima Centauri", 40113497203742592.0, 0, "as far as Proxima Centauri, about 4.24 light-years away!", "about 4.24 light-years" },
};
static int sand_n = 19;
static int sand_seen = -1;
static uint64_t sand_dbl_exp(double sh) { return sh >= 1.0 ? (uint64_t)floor(sh) - 1 : 0; }
static double sand_metres_for(double sh) {
    if (subject == 4) {
        uint64_t e = sand_dbl_exp(sh);
        if (e > 900) return 1e270;
        return ldexp(0.0005, (int)e);
    }
    return floor(sh) * 0.0005;
}
static void sand_dbl_grains_text(char *buf, size_t n, uint64_t e) {
    if (e <= 19) {
        char c[32]; fmt_commas(c, 1ULL << e);
        snprintf(buf, n, "2^%llu grains (%s)", (unsigned long long)e, c);
    } else if (e < 30) {
        snprintf(buf, n, "2^%llu grains, about %.1f million", (unsigned long long)e, ldexp(1.0, (int)e) / 1e6);
    } else if (e < 40) {
        snprintf(buf, n, "2^%llu grains, about %.1f billion", (unsigned long long)e, ldexp(1.0, (int)e) / 1e9);
    } else if (e < 50) {
        snprintf(buf, n, "2^%llu grains, about %.1f trillion", (unsigned long long)e, ldexp(1.0, (int)e) / 1e12);
    } else if (e < 60) {
        snprintf(buf, n, "2^%llu grains, about %.1f quadrillion", (unsigned long long)e, ldexp(1.0, (int)e) / 1e15);
    } else if (e < 70) {
        snprintf(buf, n, "2^%llu grains, about %.1f quintillion", (unsigned long long)e, ldexp(1.0, (int)e) / 1e18);
    } else {
        uint64_t digs = (uint64_t)floor((double)e * 0.3010299956639812) + 1;
        char c[32]; fmt_commas(c, digs);
        snprintf(buf, n, "2^%llu grains (%s digits)", (unsigned long long)e, c);
    }
}
static void sand_length_text(char *buf, size_t n, double metres) {
    if (metres < 0.01) snprintf(buf, n, "%.1f mm", metres * 1000.0);
    else if (metres < 1.0) snprintf(buf, n, "%.1f cm", metres * 100.0);
    else if (metres < 1000.0) snprintf(buf, n, "%.1f m", metres);
    else if (metres < 1000000.0) snprintf(buf, n, "%.1f km", metres / 1000.0);
    else if (metres < 1e12) {
        double km = metres / 1000.0;
        if (km >= 1000000.0) snprintf(buf, n, "about %.0f million km", km / 1000000.0);
        else {
            char c[32];
            fmt_commas(c, (uint64_t)llround(km));
            snprintf(buf, n, "%s km", c);
        }
    }
    else if (metres < 9.461e15) snprintf(buf, n, "%.1f million km", metres / 1e9);
    else if (metres < 9.461e21) snprintf(buf, n, "%.1f light-years", metres / 9.461e15);
    else snprintf(buf, n, "beyond the Milky Way!");
}
static void sand_eta_text(char *buf, size_t n, double seconds) {
    if (!isfinite(seconds) || seconds < 0) { snprintf(buf, n, "a very long time"); return; }
    if (seconds < 1.5) snprintf(buf, n, "any moment now");
    else if (seconds < 90) snprintf(buf, n, "about %.0f seconds", seconds);
    else if (seconds < 5400) snprintf(buf, n, "about %.0f minutes", seconds / 60.0);
    else if (seconds < 172800) snprintf(buf, n, "about %.0f hours", seconds / 3600.0);
    else if (seconds < 86400.0 * 60) snprintf(buf, n, "about %.0f days", seconds / 86400.0);
    else {
        double years = seconds / (86400.0 * 365.25);
        if (years < 1000) snprintf(buf, n, "about %.0f years", years);
        else if (years < 1e6) snprintf(buf, n, "about %.0f thousand years", years / 1e3);
        else if (years < 1e9) snprintf(buf, n, "about %.1f million years", years / 1e6);
        else if (years < 1e12) snprintf(buf, n, "about %.1f billion years", years / 1e9);
        else {
            double lg = log10(years);
            int e10 = (int)floor(lg);
            snprintf(buf, n, "about %.1f x 10^%d years", pow(10.0, lg - e10), e10);
        }
    }
}
static void sand_count_text(char *buf, size_t n, double count) {
    if (!isfinite(count) || count < 0) { snprintf(buf, n, "a huge number"); return; }
    if (count < 1e15) {
        fmt_commas(buf, (uint64_t)ceil(count - 1e-6));
        return;
    }
    double lg = log10(count);
    int e10 = (int)floor(lg);
    snprintf(buf, n, "%.2f x 10^%d", pow(10.0, lg - e10), e10);
}
static void sand_need_text(char *buf, size_t n, int i) {
    if (SAND[i].dist) snprintf(buf, n, "%s", SAND[i].dist);
    else sand_length_text(buf, n, SAND[i].metres);
}
static void check_sand(void) {
    double metres = sand_metres_for(shown);
    int passed = -1;
    for (int i = 0; i < sand_n; i++) if (metres >= SAND[i].metres) passed = i;
    if (passed > sand_seen) {
        sand_seen = passed;
        mile_set("The sand is %s", SAND[passed].phrase);
    }
}
#include "sand_art.h"
static void draw_sand(const snap *s, float t) {
    draw_background(t, 0);
    double digits = floor(shown);
    uint64_t dbl_exp = sand_dbl_exp(shown);
    double metres = sand_metres_for(shown);
    int passed = -1;
    for (int i = 0; i < sand_n; i++) if (metres >= SAND[i].metres) passed = i;
    int next = passed + 1;
    int done = next >= sand_n;
    if (done) next = sand_n - 1;
    int show = passed >= 0 ? passed : 0;
    cv_text_center(&C, W / 2, 128, "How long is your line of sand?", 42, rgb(0xffffff, 0.96f));
    cv_text_center(&C, W / 2, 164, subject == 4 ? "Start with 1 grain (0.5 mm) and double the sand every step: 2^n grains!" : subject == 3 ? "If each prime were a grain of sand, about half a millimetre... this is how far you'd get." : "If each digit were a grain of sand, about half a millimetre... this is how far you'd get.", 23, rgb(0xc9d6ff, 0.9f));
    char len[64], line[224], num[40];
    sand_length_text(len, sizeof len, metres);
    if (subject == 4) {
        char gtxt[96]; sand_dbl_grains_text(gtxt, sizeof gtxt, dbl_exp);
        if (done) snprintf(line, sizeof line, "%s  -  %s", gtxt, dbl_exp >= 101 ? "wider than the observable universe!" : "past Proxima Centauri!");
        else if (passed >= 0) snprintf(line, sizeof line, "%s (%s)  -  %s", gtxt, len, SAND[passed].phrase);
        else snprintf(line, sizeof line, "%s (%s)  -  shorter than a hamster", gtxt, len);
    } else {
        if (passed >= 0) snprintf(line, sizeof line, "%s  -  %s", len, SAND[passed].phrase);
        else snprintf(line, sizeof line, "%s  -  shorter than a hamster", len);
    }
    float hs = 34;
    while (hs > 18 && text_width(line, hs) > W - 80) hs -= 1;
    cv_text_center(&C, W / 2, 212, line, hs, rgb(0xfff1a8, 1));

    double prev_m = passed >= 0 ? SAND[passed].metres : 0;
    double target_m = SAND[next].metres;
    float frac = done ? 1 : clampf((float)((metres - prev_m) / (target_m - prev_m)), 0, 1);
    float ground = 550;
    static double zoom_range = 0;
    static float zoom_t = -1;
    static int zoom_height = -1;
    int is_height = SAND[next].height;
    /* Keep the linear map well-behaved once doubling races past the Moon. */
    double vis_metres = (done && metres > SAND[sand_n - 1].metres) ? SAND[sand_n - 1].metres : metres;
    double wanted = fmax(target_m, vis_metres);
    float zdt = zoom_t < 0 ? 0 : t - zoom_t;
    zoom_t = t;
    if (zoom_range <= 0 || zoom_height != is_height || zdt < 0) zoom_range = wanted;
    else {
        if (zdt > .25f) zdt = .25f;
        double e = 1.0 - exp(-zdt / .25);
        zoom_range = exp(log(zoom_range) + (log(wanted) - log(zoom_range)) * e);
        if (vis_metres > zoom_range) zoom_range = vis_metres;
    }
    zoom_height = is_height;

    const float panel_top = 245, panel_h = ground - panel_top;
    cv_rrect(&C, 40, panel_top, 585, 360, 22, rgb(0x05061a, .25f));
    if (is_height) {
        /* One linear scale and one baseline for sand and every silhouette. */
        double scale = panel_h * .85 / zoom_range;
        float colw = 76;
        float left = 165, right = 610;
        int ids[2], count = 0;
        if (passed >= 0) ids[count++] = passed;
        if (!done) ids[count++] = next;
        const char *names[19]={"hamster","cat","dog","person","lamp post","bus","flats","office tower","skyscraper",
                               "Tring","Paris","Dubai","Hong Kong","Wellington","Moon",
                               "Sun","Jupiter","Voyager 2","Proxima"};
        double total=0;
        for(int j=0;j<count;j++)total+=fmax(2*SAND_HALF_WIDTH[ids[j]]*SAND[ids[j]].metres*scale,text_width(names[ids[j]],20));
        double available=right-left-12*(count+1);
        for(int pass=0;pass<12 && total>available;pass++){
            scale*=.94;
            total=0;
            for(int j=0;j<count;j++)total+=fmax(2*SAND_HALF_WIDTH[ids[j]]*SAND[ids[j]].metres*scale,text_width(names[ids[j]],20));
        }

        float colx=110;
        float colh=(float)(metres*scale);
        if(colh>0) {
            cv_rect(&C,colx-colw/2,ground-colh,colw,colh,rgb(0xe2c27a,.95f));
            for(int i=0;i<45;i++){
                float gy=ground-3-(float)((i*37)%263)/263.0f*fmaxf(0,colh-5);
                float gx=colx-31+(float)((i*19)%62);
                if(colh>8 && gy>ground-colh+2)cv_circle(&C,gx,gy,1.4f,rgb(0xa77e3d,.65f));
            }
            /* A level guide makes the height comparison easy to read. */
            for(float xx=colx+colw/2+5;xx<right;xx+=16)
                cv_line(&C,xx,ground-colh,fminf(xx+8,right),ground-colh,1,rgb(0xffe6a8,.32f));
        }
        total=0;
        for(int j=0;j<count;j++)total+=fmax(2*SAND_HALF_WIDTH[ids[j]]*SAND[ids[j]].metres*scale,text_width(names[ids[j]],20));
        float gap=(float)(right-left-total)/(count+1);
        float cursor=left+gap;
        for(int j=0;j<count;j++){
            int id=ids[j];
            float h=(float)(SAND[id].metres*scale);
            float slot=(float)fmax(2*SAND_HALF_WIDTH[id]*h,text_width(names[id],20));
            float x=cursor+slot/2;
            int future=!done && id==next;
            draw_sand_silhouette_style(id,x,ground,h,future);
            cv_text_center(&C,x,ground+29,names[id],20,rgb(0xffffff,future?.67f:.9f));
            cursor+=slot+gap;
        }
        cv_text_center(&C,colx,ground+29,"your sand",20,rgb(0xffe6a8,.95f));
        cv_line(&C,60,ground+1,605,ground+1,2,rgb(0xc9d6ff,.45f));
        if (!done) {
            char nh[48], label[100];
            sand_length_text(nh,sizeof nh,target_m);
            snprintf(label,sizeof label,"Faint outline: next stop, %s",nh);
            cv_text_center(&C,332,269,label,18,rgb(0xc9d6ff,.75f));
        }
    } else if (passed >= 14) {
        /* Space journey: log scale from the Moon to Proxima Centauri, so the huge jump stays readable. */
        float x0=100, x1=550;
        float road=440;
        double lo = log(SAND[14].metres);
        double hi = log(SAND[sand_n - 1].metres);
        cv_text_center(&C,332,278,"A journey beyond the Moon",24,rgb(0xc9d6ff,.95f));
        for(int j=0;j<5;j++){
            float yy=310+j*43;
            cv_line(&C,65,yy,600,yy,1,rgb(0xc9d6ff,.07f));
        }
        cv_rrect(&C,x0,road-7,x1-x0,14,7,rgb(0xc9d6ff,.15f));
        double sand_m = vis_metres;
        if (sand_m < SAND[14].metres) sand_m = SAND[14].metres;
        if (sand_m > SAND[sand_n - 1].metres) sand_m = SAND[sand_n - 1].metres;
        double su = (log(sand_m) - lo) / (hi - lo);
        if (su < 0) su = 0;
        if (su > 1) su = 1;
        float sandx=x0+(float)(su*(x1-x0));
        if(sandx>x0)cv_rect(&C,x0,road-7,sandx-x0,14,rgb(0xe2c27a,1));
        cv_circle(&C,sandx,road,10,rgb(0xffe6a8,1));
        cv_circle(&C,x0,road,7,rgb(0x83b7bd,1));
        cv_text_center(&C,x0,road+35,"Moon",20,rgb(0xc9d6ff,1));

        for(int id=14; id<sand_n; id++){
            double u = (log(SAND[id].metres) - lo) / (hi - lo);
            if (u < 0) u = 0;
            if (u > 1) u = 1;
            float x=x0+(float)(u*(x1-x0));
            int future = !done && id > passed;
            int reached = id <= passed;
            float ih=52;
            /* Stagger neighbouring space icons so the Sun and Jupiter stay distinct. */
            float icon_base=road-16 - ((id & 1) ? 58.0f : 0.0f);
            if(x >= 40 && x <= 615) {
                draw_sand_silhouette_style(id,x,icon_base,ih,future && id==next);
                cv_circle(&C,x,road,5,reached?rgb(0x83b7bd,1):rgb(0xb8c8f0,.75f));
            }
        }
        int ids[2],count=0;
        if(passed>=14)ids[count++]=passed;
        if(!done)ids[count++]=next;
        if(done && count==0)ids[count++]=sand_n-1;
        for(int j=0;j<count;j++){
            int id=ids[j];
            double u = (log(SAND[id].metres) - lo) / (hi - lo);
            if (u < 0) u = 0;
            if (u > 1) u = 1;
            float x=x0+(float)(u*(x1-x0));
            int future=!done && id==next;
            float label_y= (j==0 && count==2) ? 510 : (done ? 512 : 540);
            if(x >= 40 && x <= 615) cv_line(&C,x,road+10,x,label_y-25,1,rgb(0xc9d6ff,.22f));
            char label[120];
            snprintf(label,sizeof label,"%s%s",future?"Next: ":"Reached: ",SAND[id].name);
            float half=text_width(label,20)/2;
            cv_text_center(&C,clampf(x,55+half,610-half),label_y,label,20,rgb(0xffffff,future?.7f:.95f));
        }
        cv_text_center(&C,332,583,"Space distances use a log scale; landmark icons are symbols",16,rgb(0xc9d6ff,.6f));
    } else {
        /* Distance stage: horizontal map with the same linear scale throughout. */
        float x0=100, x1=550;
        double scale=(x1-x0)*.92/zoom_range;
        float road=440;
        cv_text_center(&C,332,278,"A journey from London",24,rgb(0xc9d6ff,.95f));
        for(int j=0;j<5;j++){
            float yy=310+j*43;
            cv_line(&C,65,yy,600,yy,1,rgb(0xc9d6ff,.07f));
        }
        for(int j=0;j<11;j++){
            float xx=65+j*53.5f;
            cv_line(&C,xx,305,xx,485,1,rgb(0xc9d6ff,.07f));
        }
        cv_rrect(&C,x0,road-7,x1-x0,14,7,rgb(0xc9d6ff,.15f));
        float sandx=x0+(float)(vis_metres*scale);
        if(sandx>x0)cv_rect(&C,x0,road-7,sandx-x0,14,rgb(0xe2c27a,1));
        cv_circle(&C,sandx,road,10,rgb(0xffe6a8,1));
        cv_circle(&C,x0,road,7,rgb(0x83b7bd,1));
        cv_text_center(&C,x0,road+35,"London",20,rgb(0xc9d6ff,1));

        int ids[2],count=0;
        if(passed>=0 && !SAND[passed].height)ids[count++]=passed;
        if(!done)ids[count++]=next;
        if(done && count==0)ids[count++]=sand_n-1;
        for(int j=0;j<count;j++){
            int id=ids[j];
            float x=x0+(float)(SAND[id].metres*scale);
            int future=!done && id==next;
            float ih=92;
            /* Landmarks are map symbols; their positions encode distance. */
            float icon_base=road-16;
            if(x <= 615) {
                draw_sand_silhouette_style(id,x,icon_base,ih,future);
                cv_circle(&C,x,road,5,future?rgb(0xb8c8f0,.75f):rgb(0x83b7bd,1));
            }
            float label_y= j==0 && count==2 ? 510 : 552;
            if(x <= 615) cv_line(&C,x,road+10,x,label_y-25,1,rgb(0xc9d6ff,.22f));
            char label[100];
            snprintf(label,sizeof label,"%s%s",future?"Next: ":"Reached: ",SAND[id].name);
            float half=text_width(label,20)/2;
            cv_text_center(&C,clampf(x,55+half,610-half),label_y,label,20,rgb(0xffffff,future?.7f:.95f));
        }
        cv_text_center(&C,332,583,"Map positions are to scale; landmark icons are symbols",16,rgb(0xc9d6ff,.6f));
    }

    float px = 670;
    cv_rrect(&C, px - 30, 245, 590, 310, 24, rgb(0x05061a, 0.48f));
    cv_text(&C, px, 285, done ? "You reached" : "Next stop", 24, rgb(0xaebcff, 1));
    cv_text(&C, px, 330, SAND[next].name, 38, rgb(0xffffff, 1));
    char need[80]; sand_need_text(need, sizeof need, next);
    uint64_t need_exp = (uint64_t)ceil(log2(SAND[next].metres / 0.0005) - 1e-9);
    sand_count_text(num, sizeof num, SAND[next].metres / 0.0005);
    if (subject == 4) snprintf(line, sizeof line, "%s  (at 2^%llu, %llu doublings)", need, (unsigned long long)need_exp, (unsigned long long)need_exp);
    else snprintf(line, sizeof line, subject == 3 ? "%s  (%s primes)" : "%s  (%s digits)", need, num);
    cv_text(&C, px, 367, line, 23, rgb(0xc9d6ff, 0.9f));
    cv_rrect(&C, px, 388, 510, 18, 9, rgb(0xffffff, 0.12f));
    if (frac > 0) cv_rrect(&C, px, 388, 510 * frac, 18, 9, rgb(0x6bdc6b, 0.95f));

    double rate = era_rate();
    if (era_full() && s->dps > 0) rate = s->dps;
    if (s->paused) rate = s->slow_stop ? 0 : fmin(rate, s->dps);
    double need_steps = subject == 4 ? fmax(0.0, (double)need_exp - (double)dbl_exp) : fmax(0, SAND[next].metres / 0.0005 - digits);
    char eta[64];
    if (done) snprintf(line, sizeof line, subject == 4 ? "Reached Proxima Centauri at 2^67!" : "All the way to Proxima Centauri!");
    else if (rate <= 0) snprintf(line, sizeof line, "%s: no time estimate right now", SAND[next].name);
    else {
        sand_eta_text(eta, sizeof eta, need_steps / rate);
        if (strcmp(eta, "any moment now") == 0)
            snprintf(line, sizeof line, "%s: any moment now", SAND[next].name);
        else
            snprintf(line, sizeof line, "%s in %s", SAND[next].name, eta);
        if (line[0] >= 'a' && line[0] <= 'z') line[0] -= 'a' - 'A';
    }
    float es = 26;
    while (es > 15 && text_width(line, es) > 510) es -= 1;
    cv_text(&C, px, 452, line, es, rgb(0xfff1a8, 0.95f));
    if (!done) {
        snprintf(line, sizeof line, "if %s speed stayed the same", ERAS[era].name);
        cv_text(&C, px, 486, line, 20, rgb(0xc9d6ff, 0.85f));
    } else {
        cv_text(&C, px, 486, "Every milestone on this journey is behind us.", 20, rgb(0xc9d6ff, 0.85f));
    }
    if (subject == 4) cv_text(&C, px, 526, "Each doubling doubles the grains - Moon at 2^40, Sun at 2^49!", 20, rgb(0xc9d6ff, 0.85f));
    else if (!SAND[next].height) cv_text(&C, px, 526, "A far next stop: too big for this Pi's memory", 20, rgb(0xffd0a0, 0.9f));
    else cv_text(&C, px, 526, subject == 3 ? "The search keeps going, and only recent primes are kept" : "Bigger rounds get slower as the digits grow", 20, rgb(0xc9d6ff, 0.75f));

    if (s->paused) {
        cv_text_center(&C, W / 2, 632, subject == 2 ? "Memory limit reached. Every digit so far is safe, and we have stopped finding more." : "Memory limit reached. Every digit is safe; pi now continues more slowly.", 22, rgb(0xffd93d, 0.95f));
    } else {
        cv_text_center(&C, W / 2, 632, subject == 4 ? "Doubling races on: 2^40 reach the Moon, 2^49 the Sun, 2^51 Jupiter, 2^56 Voyager 2, 2^67 Proxima Centauri!" : subject == 3 ? "Each prime is one grain. The line grows as more primes are found." : subject == 2 ? "Each digit of the golden ratio is one grain of sand." : "This Pi can hold all the height milestones. Tring alone needs 97 million digits.", 21, rgb(0xc9d6ff, 0.8f));
        cv_text_center(&C, W / 2, 660, subject == 4 ? "Every single doubling doubles the entire line of sand." : subject == 3 ? "Only recent primes are kept, so the search can carry on." : subject == 2 ? "The golden ratio keeps going, and so does the line of sand." : "Those digits take 97 MB to store, and working them out needs much more memory.", 20, rgb(0xc9d6ff, 0.7f));
    }
}

/* ---------------------------------------------------------------- milestones */
static char mile_text[160]; static float mile_t;
static uint64_t mile_checked;
static void milestone(const char *fmt, ...) { (void)fmt; }
#include <stdarg.h>
static void mile_set(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vsnprintf(mile_text, sizeof mile_text, fmt, ap); va_end(ap); mile_t = 6.0f; }
#include "prime_views.h"
#include "doubling_views.h"
static int find_seq(const snap *s, const char *seq, uint64_t from) {
    /* Incremental search over numeric digits; cache a match once found. */
    static int slot_found[2];
    static uint64_t slot_next[2];
    int slot = seq[0] == '1' ? 0 : 1;
    if (slot_found[slot]) return slot_found[slot];
    size_t L = strlen(seq);
    uint8_t want[16];
    for (size_t j = 0; j < L; j++) want[j] = (uint8_t)(seq[j] - '0');
    uint64_t i = slot_next[slot] > from ? slot_next[slot] : from;
    for (; i + L <= s->n; i++) {
        if (SNAP[i] == want[0] && !memcmp(SNAP + i, want, L)) {
            slot_found[slot] = (int)(i + 1);
            return slot_found[slot];
        }
    }
    slot_next[slot] = i;
    return -1;
}
static uint64_t mile_next_pow = 100;
static int found_feynman, found_archie, found_holly;
static void check_milestones(const snap *s) {
    if (shown >= mile_next_pow) {
        char num[32]; fmt_commas(num, mile_next_pow);
        if (mile_next_pow == 100) mile_set("100 digits! More than a whole page of a book!");
        else mile_set("%s digits! Wow!", num);
        mile_next_pow *= 10;
    }
    if (!found_feynman && shown >= 768) { found_feynman = 1; mile_set("The Feynman point: six 9s in a row at digit 762!"); }
    if (!found_archie && s->n > 1) { int p = find_seq(s, "1202", 1); if (p > 0 && shown >= p) { char d[32]; fmt_commas(d, (uint64_t)p); found_archie = 1; mile_set("Found 1202 at digit %s: Archie's birthday, 12 February!", d); } }
    if (!found_holly && s->n > 1) { int p = find_seq(s, "0204", 1); if (p > 0 && shown >= p) { char d[32]; fmt_commas(d, (uint64_t)p); found_holly = 1; mile_set("Found 0204 at digit %s: that's a birthday, 2 April!", d); } }
    mile_checked = s->n;
}
static void draw_milestone(float dt) {
    if (mile_t <= 0) return;
    mile_t -= dt;
    float a = clampf(mile_t, 0, 1) * clampf((6.0f - mile_t) * 3, 0, 1);
    float size = 32;
    float cx = (view_mode == 3 || settings_on || !dash_on) ? 640 : 470;
    float maxw = (dash_on && view_mode != 3 && !settings_on) ? 860 : 1120;
    while (size > 20 && text_width(mile_text, size) + 80 > maxw) size -= 1;
    float w = text_width(mile_text, size) + 80;
    if (w > maxw) w = maxw;
    cv_rrect(&C, cx - w / 2, 18, w, 58, 28, rgb(0x05061a, 0.78f * a));
    cv_text_center(&C, cx, 56, mile_text, size, rgb(0xfff1a8, a));
}

/* ---------------------------------------------------------------- controls hint */
static float hint_t = 12;
static void draw_hints(float dt) {
    if (hint_t <= 0) return;
    hint_t -= dt;
    float a = clampf(hint_t, 0, 1) * 0.85f;
    cv_text(&C, 30, H - 24, "LB/RB  change view     Y  dashboard     X  time machine     Start  mute     Back  quit", 22, rgb(0xffffff, a));
}

/* ---------------------------------------------------------------- GL present */
static GLuint prog, tex, vao, hfbo, htex;
static void gl_setup(void) {
    const char *vs[] = { "#version 310 es\nout vec2 uv;\nvoid main(){ vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); uv = vec2(p.x, p.y); gl_Position = vec4(p * 2.0 - 1.0, 0, 1); }\n", 0 };
    const char *fs[] = { "#version 310 es\nprecision mediump float;\nin vec2 uv; out vec4 o; uniform sampler2D t;\nvoid main(){ o = vec4(texture(t, uv).rgb, 1); }\n", 0 };
    prog = mgs_gl_program("blit", vs, fs);
    glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glGenVertexArrays(1, &vao);
    /* surfaceless contexts have no default framebuffer: draw into our own */
    glGenTextures(1, &htex); glBindTexture(GL_TEXTURE_2D, htex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glGenFramebuffers(1, &hfbo); glBindFramebuffer(GL_FRAMEBUFFER, hfbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, htex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* ---- SDF text from a smooth distance field baked from high-res Fredoka outlines ---- */
#include "font_sdf.h"
#define SDF_PAD 6
static GLuint sdf_tex, sdf_prog, sdf_vao, sdf_vbo;
static int sdf_w = SDF_AW, sdf_h = SDF_AH;
static float out_sx = 1, out_sy = 1;

static const sdf_glyph *sdf_glyph_find(unsigned cp) {
    for (size_t i = 0; i < sizeof SDF_GLYPHS / sizeof SDF_GLYPHS[0]; i++) if (SDF_GLYPHS[i].cp == cp) return &SDF_GLYPHS[i];
    return &SDF_GLYPHS[0];
}

static void sdf_build(void) {
    int w = sdf_w, h = sdf_h;
    glGenTextures(1, &sdf_tex);
    glBindTexture(GL_TEXTURE_2D, sdf_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, SDF_ALPHA);
    const char *vs[] = {
        "#version 310 es\nlayout(location=0) in vec2 p; layout(location=1) in vec2 t; layout(location=2) in vec4 c;\n"
        "uniform vec2 res; out vec2 uv; out vec4 col;\n"
        "void main(){ uv=t; col=c; gl_Position=vec4(p.x/res.x*2.0-1.0, p.y/res.y*2.0-1.0, 0, 1); }\n", 0 };
    const char *fs[] = {
        "#version 310 es\nprecision mediump float; in vec2 uv; in vec4 col; out vec4 o; uniform sampler2D sdf;\n"
        "void main(){ float d=texture(sdf, uv).r; float w=fwidth(d); float a=smoothstep(0.5-w, 0.5+w, d); o=vec4(col.rgb, col.a*a); }\n", 0 };
    sdf_prog = mgs_gl_program("sdf", vs, fs);
    glGenVertexArrays(1, &sdf_vao);
    glGenBuffers(1, &sdf_vbo);
    glBindVertexArray(sdf_vao);
    glBindBuffer(GL_ARRAY_BUFFER, sdf_vbo);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void *)(2 * sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void *)(4 * sizeof(float)));
    glBindVertexArray(0);
    (void)SDF_PAD;
}

static void sdf_draw_cmds(int dw, int dh) {
    if (!text_n) return;
    out_sx = (float)dw / (float)W;
    out_sy = (float)dh / (float)H;
    float scu = out_sx; /* uniform scale from design pixels to output */
    if (out_sy < scu) scu = out_sy;
    /* use independent x/y only if aspect matches; design is 16:9 and output should be too */
    int verts = 0;
    static float *buf; static int bufcap;
    int need = text_n * 6 * 8 * 80;
    if (need > bufcap) { bufcap = need; buf = realloc(buf, (size_t)bufcap * sizeof(float)); }
    for (int n = 0; n < text_n; n++) {
        text_cmd *tc = &text_cmds[n];
        float sc = tc->size / FONT_PX;
        float x = tc->x;
        const char *s = tc->s;
        while (*s) {
            unsigned cp = utf8_next(&s);
            const sdf_glyph *g = sdf_glyph_find(cp);
            if (g->w && g->h) {
                float gx = x + g->bx * sc;
                float gy = tc->y - FONT_ASC * sc + g->by * sc;
                float x0 = gx * out_sx, y0 = gy * out_sy;
                float x1 = (gx + g->w * sc) * out_sx, y1 = (gy + g->h * sc) * out_sy;
                float u0 = g->x / (float)sdf_w, v0 = g->y / (float)sdf_h;
                float u1 = (g->x + g->w) / (float)sdf_w, v1 = (g->y + g->h) / (float)sdf_h;
                float q[6][8] = {
                    {x0,y0,u0,v0,tc->k.r,tc->k.g,tc->k.b,tc->k.a},
                    {x1,y0,u1,v0,tc->k.r,tc->k.g,tc->k.b,tc->k.a},
                    {x0,y1,u0,v1,tc->k.r,tc->k.g,tc->k.b,tc->k.a},
                    {x1,y0,u1,v0,tc->k.r,tc->k.g,tc->k.b,tc->k.a},
                    {x1,y1,u1,v1,tc->k.r,tc->k.g,tc->k.b,tc->k.a},
                    {x0,y1,u0,v1,tc->k.r,tc->k.g,tc->k.b,tc->k.a},
                };
                memcpy(buf + verts * 8, q, sizeof q);
                verts += 6;
            }
            x += g->adv * sc;
        }
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(sdf_prog);
    glUniform2f(glGetUniformLocation(sdf_prog, "res"), (float)dw, (float)dh);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sdf_tex);
    glUniform1i(glGetUniformLocation(sdf_prog, "sdf"), 0);
    glBindVertexArray(sdf_vao);
    glBindBuffer(GL_ARRAY_BUFFER, sdf_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)verts * 8 * sizeof(float), buf, GL_STREAM_DRAW);
    if (!getenv("SDF_NODRAW")) glDrawArrays(GL_TRIANGLES, 0, verts);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    text_n = 0;
    (void)scu;
}

static void gl_present(mgs_gl *g) {
    glBindFramebuffer(GL_FRAMEBUFFER, g->headless ? hfbo : mgs_gl_target(g));
    int dw = g->headless ? W : g->w, dh = g->headless ? H : g->h;
    glViewport(0, 0, dw, dh);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glStencilMask(0xff);
    glClearColor(0.035f, 0.055f, 0.16f, 1.0f);
    glClearDepthf(1.0f);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, C.p);
    glUseProgram(prog); glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    if (getenv("DUMP_BEFORE")) {
        uint8_t *rgba = malloc((size_t)W * H * 4);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        FILE *f = fopen("/tmp/before.ppm", "wb");
        fprintf(f, "P6\n%d %d\n255\n", W, H);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) fwrite(rgba + ((size_t)y * W + x) * 4, 1, 3, f);
        fclose(f); free(rgba);
    }
    if (!getenv("NO_SDF")) sdf_draw_cmds(dw, dh);
}
static int save_ppm(mgs_gl *g, const char *path) {
    glBindFramebuffer(GL_FRAMEBUFFER, g->headless ? hfbo : mgs_gl_target(g));
    uint8_t *rgba = malloc((size_t)W * H * 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    FILE *f = fopen(path, "wb"); if (!f) { perror(path); return -1; }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++) {
        int srcy = g->headless ? y : (H - 1 - y);
        for (int x = 0; x < W; x++) fwrite(rgba + ((size_t)srcy * W + x) * 4, 1, 3, f);
    }
    free(rgba);
    fclose(f); return 0;
}


/* Steady, activity-independent pentatonic melody + soft pad.
 * Each subject has its own ring buffer seeded with its real opening digits and
 * topped up as new digits are computed. The audio thread advances its own
 * playhead at a fixed tempo regardless of compute speed, era, view, or CPU load. */
#define MUSIC_BUF_CAP 4096
static uint8_t music_buf[5][MUSIC_BUF_CAP];
static atomic_uint_fast64_t music_buf_n[5];
static atomic_int music_subject = 1;
static float pad_ph[3];

static void music_init_buffers(void) {
    static const uint8_t pi_seed[64] = {
        3,1,4,1,5,9,2,6,5,3,5,8,9,7,9,3,2,3,8,4,6,2,6,4,3,3,8,3,2,7,9,5,
        0,2,8,8,4,1,9,7,1,6,9,3,9,9,3,7,5,1,0,5,8,2,0,9,7,4,9,4,4,5,9,2
    };
    static const uint8_t phi_seed[64] = {
        1,6,1,8,0,3,3,9,8,8,7,4,9,8,9,4,8,4,8,2,0,4,5,8,6,8,3,4,3,6,5,6,
        3,8,1,1,7,7,2,0,3,0,9,1,7,9,8,0,5,7,6,2,8,6,2,1,3,5,4,4,8,6,2,2
    };
    static const uint8_t prime_seed[64] = {
        2,3,5,7,1,3,7,9,3,9,1,7,1,3,7,3,9,1,7,1,3,9,3,9,7,1,3,7,9,3,7,1,
        7,9,9,1,7,3,7,3,9,1,1,3,7,9,3,7,7,9,3,9,1,1,7,3,9,1,7,1,3,9,7,1
    };
    for (int i = 0; i < 64; i++) {
        music_buf[0][i] = pi_seed[i];
        music_buf[1][i] = pi_seed[i];
        music_buf[2][i] = phi_seed[i];
        music_buf[3][i] = prime_seed[i];
        music_buf[4][i] = (uint8_t)(i % 8);
    }
    for (int k = 0; k < 5; k++) atomic_store(&music_buf_n[k], 64);
}

static void music_push_digit(int subj, int d) {
    if (subj < 1 || subj > 4) return;
    uint64_t n = atomic_load_explicit(&music_buf_n[subj], memory_order_relaxed);
    music_buf[subj][n % MUSIC_BUF_CAP] = (uint8_t)(d % 10);
    atomic_store_explicit(&music_buf_n[subj], n + 1, memory_order_release);
}

static void music_note(float freq, float amp, float dur, float delay) {
    mgs_voice *v = mgs_voice_new();
    v->src = MGS_OSC; v->filt = MGS_F_NONE;
    v->delay = delay > 0 ? delay : 0;
    v->f0 = freq; v->f1 = freq;
    v->dur = dur; v->att = 0.04f; v->rel = dur * 0.7f; v->decay = 0.4f;
    v->amp = amp; v->pan = 0; v->rev = 0.35f; v->h2 = 0.15f;
}

static void music_tick(float dt) {
    static double acc = 0;
    static uint64_t play_pos[5];
    static int last_ms = -1;
    int ms = atomic_load_explicit(&music_subject, memory_order_relaxed);
    if (ms < 0 || ms > 4) ms = 1;
    if (ms != last_ms) { last_ms = ms; }
    double step = ms == 2 ? 0.62 : ms == 3 ? 0.72 : ms == 4 ? 0.50 : 0.48;
    double elapsed = acc;
    acc += (double)dt;
    while (acc >= step) {
        float delay = (float)(step - elapsed);
        if (delay < 0) delay = 0;
        if (delay >= dt) delay = dt - 1.0f / MGS_SR;
        acc -= step;
        elapsed -= step;

        uint64_t total = atomic_load_explicit(&music_buf_n[ms], memory_order_acquire);
        uint64_t avail = total < MUSIC_BUF_CAP ? total : MUSIC_BUF_CAP;
        if (avail == 0) avail = 1;
        uint64_t pos = play_pos[ms]++;
        int d = music_buf[ms][pos % avail] % 10;

        int golden = ms == 2;
        int primes = ms == 3;
        static const int pent[5] = {0, 2, 4, 7, 9};
        static const int soft[5] = {0, 3, 5, 7, 10}; /* gentler minor colour for the golden ratio */
        static const int prime_scale[5] = {0, 2, 5, 7, 9};
        const int *scale = primes ? prime_scale : golden ? soft : pent;
        int semi = scale[d % 5] + 12 * (d / 5);
        if (golden) semi -= 5;
        if (primes) semi -= 2;
        float freq = 261.63f * powf(2.0f, semi / 12.0f);
        if (ms != 4) {
            music_note(freq, primes ? 0.06f : golden ? 0.07f : 0.10f, primes ? 2.1f : golden ? 1.8f : 1.3f, delay);
            if ((d & 1) == 0) music_note(freq * 0.5f, golden || primes ? 0.03f : 0.04f, 1.8f, delay);
        }
        if (primes && (pos % 8) == 7) {
            /* Gentle, regular harmonic chime on every 8th beat, independent of compute speed. */
            music_note(freq * 2.0f, 0.04f, 1.4f, delay);
        }
        if (ms == 4) {
            /* Gentle rising octave: each beat lifts the note, then it settles back. */
            static const int climb[8] = {0, 2, 4, 5, 7, 9, 11, 12};
            int semis = climb[pos % 8];
            float f = 196.00f * powf(2.0f, semis / 12.0f);
            music_note(f, 0.055f, 1.6f, delay);
            if (semis == 12) music_note(f * 0.5f, 0.03f, 2.0f, delay);
        }
    }
}
static void music_bed(float *l, float *r, int n) {
    static const float pf[3] = {130.81f, 196.00f, 246.94f};
    for (int i = 0; i < n; i++) {
        float s = 0;
        for (int k = 0; k < 3; k++) {
            pad_ph[k] += pf[k] / MGS_SR;
            if (pad_ph[k] > 1) pad_ph[k] -= 1;
            s += sinf(pad_ph[k] * 6.2831853f);
        }
        s *= 0.025f;
        l[i] += s; r[i] += s;
    }
}
static const mgs_audio_cb music_cb = { music_tick, 0, music_bed };

int main(int argc, char **argv) {
    int headless = 0, shot_frame = 90; double seconds = 0; const char *shot = 0; const char *wav = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--headless")) headless = 1;
        else if (!strcmp(a, "--seconds") && v) { seconds = atof(v); i++; }
        else if (!strcmp(a, "--shot") && v) { shot = v; i++; }
        else if (!strcmp(a, "--shot-frame") && v) { shot_frame = atoi(v); i++; }
        else if (!strcmp(a, "--wav") && v) { wav = v; i++; }
    }
    {
        struct sigaction sa; memset(&sa, 0, sizeof sa);
        sa.sa_handler = on_quit;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0; /* no SA_RESTART: wake blocking waits so the loop can quit */
        sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0); sigaction(SIGHUP, &sa, 0);
        sa.sa_handler = on_crash;
        sigaction(SIGSEGV, &sa, 0); sigaction(SIGABRT, &sa, 0); sigaction(SIGFPE, &sa, 0); sigaction(SIGBUS, &sa, 0);
    }
    setvbuf(stdout, 0, _IOLBF, 0);
    vortex_prime_value = vortex_get_prime;
    vortex_doubling_label = vortex_save_doubling;
    C.w = W; C.h = H; C.p = malloc((size_t)W * H * 4);
    text_defer = 1;
    stars_init();
    mgs_gl_set_default_res(0, 0); /* native display resolution */
    mgs_gl g;
    if (mgs_gl_open(&g, headless, 0)) return 1; /* native display resolution, no plane upscale */
    gl_setup();
    sdf_build();
    mgs_input in; memset(&in, 0, sizeof in);
    if (!headless) mgs_input_init(&in);
    if (getenv("PF_SUBJECT")) subject = atoi(getenv("PF_SUBJECT"));
    else if (headless && !getenv("PF_MENU")) subject = 1; /* tests of pi stay on pi */
    if (subject >= 1 && subject <= 4) { G.subject = subject; atomic_store(&music_subject, subject); if ((headless && !getenv("PF_WAIT")) || getenv("PF_AUTOSTART")) { if (subject == 3) primes_start(&PG); else if (subject == 4) doubling_start(&DG); else { gen_start(&G); g_owner = subject; } started_for[subject] = 1; gen_started = 1; waiting_start = 0; } else waiting_start = 1; }
    music_init_buffers();
    mgs_audio_init((headless || getenv("MGS_MUTE")) ? 0 : 1, &music_cb, 7);
    printf("pi-forever: ready. A skip intro, LB/RB view, Y dashboard, X time machine, Start mute, Back/Guide quit\n");

    const double DT = 1.0 / 60.0;
    double intro_t = 0; int intro = 1;
    if (getenv("PF_SKIP")) { intro = 0; }
    if (getenv("PF_VIEW")) view_mode = atoi(getenv("PF_VIEW"));
    if (getenv("PF_ERA")) { era = atoi(getenv("PF_ERA")); if (era < 0) era = 0; if (era >= era_count) era = era_count - 1; power = ERAS[era].helpers; }
    if (getenv("PF_SETTINGS")) settings_on = 1;
    if (getenv("PF_DASH")) dash_on = atoi(getenv("PF_DASH"));
    double start = now_s(), prev = start, acc = 0, stat_t = start;
    long frame = 0, sframes = 0, glerr = 0;
    float sim_t = 0;
    int shot_list = getenv("PF_SHOTS") != 0;
    while (!g_quit && !in.quit) {
        if (subject == 0) {
            double now = now_s();
            if (!headless) mgs_input_poll(&in, now);
            if (in.pressed & (MGS_BACK | MGS_GUIDE | MGS_B)) g_quit = 1;
            if (in.pressed & MGS_UP) menu_sel = (menu_sel + 3) % 4;
            if (in.pressed & MGS_DOWN) menu_sel = (menu_sel + 1) % 4;
            if (in.pressed & MGS_A) {
                subject = menu_sel + 1;
                atomic_store(&music_subject, subject);
                view_mode = saved_view[subject];
                shown = saved_shown[subject];
                memset(&VX, 0, sizeof VX);
                if (started_for[subject] && !((subject == 1 || subject == 2) && g_owner && g_owner != subject)) {
                    waiting_start = 0;
                    gen_started = 1;
                } else waiting_start = 1;
                intro = getenv("PF_SKIP") ? 0 : 1; intro_t = 0;
                start = now_s(); prev = start;
            }
            in.pressed = 0;
            draw_menu((float)now_s());
            gl_present(&g);
            frame++;
            if (shot && frame == shot_frame) save_ppm(&g, shot);
            if (!headless) mgs_gl_swap(&g);
            if (!headless) {
                static double menu_next30;
                double tn = now_s();
                if (menu_next30 == 0) menu_next30 = tn;
                menu_next30 += 1.0 / 30.0;
                if (menu_next30 < tn) menu_next30 = tn;
                double wait = menu_next30 - tn;
                if (wait > 0.0005) {
                    struct timespec ts = { (time_t)wait, (long)((wait - (time_t)wait) * 1e9) };
                    nanosleep(&ts, 0);
                }
            }
            if (seconds > 0 && now_s() - start >= seconds) break;
            continue;
        }
        double now = now_s();
        double frame_dt = headless ? DT : fmax(0, now - prev);
        if (headless) acc += DT; else { double d = now - prev; acc += d > 0.25 ? 0.25 : d; }
        prev = now;
        if (!headless) mgs_input_poll(&in, now);
        while (acc >= DT) {
            if (in.pressed & (MGS_BACK | MGS_GUIDE)) g_quit = 1;
            if (in.pressed & MGS_START) mgs_audio_toggle_mute();
            if (intro && (in.pressed & (MGS_A | MGS_B))) intro = 0;
            if (!intro && waiting_start && (in.pressed & MGS_B)) {
                subject = 0;
                waiting_start = 0;
                settings_on = 0;
            }
            if (!intro && waiting_start && (in.pressed & MGS_A)) {
                waiting_start = 0;
                if (!started_for[subject]) {
                    if ((subject == 1 || subject == 2) && g_owner && g_owner != subject) {
                        atomic_store(&G.stop, 1);
                        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 1;
                        if (pthread_timedjoin_np(G.th, 0, &ts) == 0) {
                            free(G.dig);
                            pthread_mutex_destroy(&G.mx);
                            int keep_subject = subject;
                            memset(&G, 0, sizeof G);
                            G.subject = keep_subject;
                            started_for[g_owner] = 0;
                            g_owner = 0;
                        } else {
                            waiting_start = 1;
                        }
                    }
                    if (!waiting_start && !started_for[subject]) {
                        if (subject == 3) { primes_start(&PG); atomic_store(&PG.power, 1); }
                        else if (subject == 4) { DG.mem_cap = MEM_CAPS[mem_cap_idx]; doubling_start(&DG); }
                        else { G.subject = subject; G.mem_cap = MEM_CAPS[mem_cap_idx]; gen_start(&G); atomic_store(&G.power, ERAS[era].helpers); g_owner = subject; }
                        started_for[subject] = 1;
                        gen_started = 1;
                        shown = 0;
                    }
                }
            }
            if (!intro && !waiting_start && (in.pressed & MGS_B)) {
                if (settings_on) settings_on = 0;
                else {
                    saved_shown[subject] = shown;
                    saved_view[subject] = view_mode;
                    subject = 0;
                }
            }
            if (!intro) {
                if (!settings_on && (in.pressed & MGS_RB)) view_mode = (view_mode + 1) % 4;
                if (!settings_on && (in.pressed & MGS_LB)) view_mode = (view_mode + 3) % 4;
                if (in.pressed & MGS_Y) dash_on = !dash_on;
                if (in.pressed & MGS_X) settings_on = !settings_on;
                if (settings_on) {
                    if (in.pressed & MGS_UP) settings_row = 0;
                    if (in.pressed & MGS_DOWN) settings_row = 1;
                    int step = 0;
                    if (in.pressed & (MGS_RIGHT | MGS_RB)) step = 1;
                    if (in.pressed & (MGS_LEFT | MGS_LB)) step = -1;
                    if (in.pressed & MGS_A) settings_on = 0;
                    if (settings_row == 0 && step) { era += step; if (era < 0) era = 0; if (era >= era_count) era = era_count - 1; }
                    if (settings_row == 1 && step) { mem_cap_idx = (mem_cap_idx + (step > 0 ? 1 : 3)) % 4; }
                    G.mem_cap = MEM_CAPS[mem_cap_idx];
                    pthread_mutex_lock(&DG.mx); DG.mem_cap = MEM_CAPS[mem_cap_idx]; pthread_mutex_unlock(&DG.mx);
                    power = ERAS[era].helpers;
                    atomic_store(&G.power, power);
                }
            }
            in.pressed = 0;
            if (intro) { intro_t += DT; double intro_len = subject == 3 ? 26.0 : subject == 4 ? 20.0 : PH_END[0] + PH_END[1] + PH_END[2] + PH_END[3]; if (intro_t >= intro_len) intro = 0; }
            sim_t += DT;
            acc -= DT;
        }
        snap s;
        if (subject == 0) continue;
        if (subject == 3) {
            memset(&s, 0, sizeof s);
            pthread_mutex_lock(&PG.mx);
            s.n = PG.n; s.dps = PG.dps; s.mem = PG.mem;
            pthread_mutex_unlock(&PG.mx);
            s.elapsed = PG.ready ? pr_now() - PG.t_start : 0;
        } else if (subject == 4) {
            memset(&s, 0, sizeof s);
            pthread_mutex_lock(&DG.mx);
            s.n = DG.n; s.dps = DG.dps; s.mem = DG.mem; s.paused = DG.paused;
            pthread_mutex_unlock(&DG.mx);
        } else take_snap(&s);
        /* Reveal and count digits at the chosen era's rate. */
        double target = (double)s.n;
        if (!intro && !waiting_start && shown < target) {
            if (era_full() && (subject == 1 || subject == 2)) {
                /* Chudnovsky publishes a whole round at once, then works on the next,
                   larger round. Jumping to the new total made the count and vortex
                   sit still for a long time, which looked like a crash at Pi speed.
                   Release the batch across the expected wait for the next round. */
                pace_release(target, frame_dt);
            } else if (era_full()) shown = target; /* primes and doubling arrive steadily */
            else {
                shown += era_rate() * frame_dt;
                if (shown > target) shown = target;
            }
        } else if (!intro && !waiting_start && era_full() && (subject == 1 || subject == 2)) {
            pace_release(target, frame_dt);
        }
        {
            static uint64_t fed_n[5] = { 64, 64, 64, 64, 64 };
            if (subject == 4) {
                atomic_store(&DG.revealed, (uint64_t)shown);
            } else if (subject == 3) {
                atomic_store(&PG.revealed, (uint64_t)shown);
                if (s.n > fed_n[3]) {
                    uint64_t end = s.n;
                    uint64_t start_i = fed_n[3];
                    if (end - start_i > 64) start_i = end - 64;
                    for (uint64_t k = start_i; k < end; k++) {
                        pr_item mit;
                        if (prime_item(k + 1, &mit)) music_push_digit(3, (int)(mit.p % 10));
                    }
                    fed_n[3] = end;
                }
            } else if ((subject == 1 || subject == 2) && s.n > fed_n[subject]) {
                uint64_t end = s.n;
                uint64_t start_i = fed_n[subject];
                if (end - start_i > 64) start_i = end - 64;
                for (uint64_t k = start_i; k < end; k++) music_push_digit(subject, SNAP[k]);
                fed_n[subject] = end;
            }
        }
        if (!intro && !waiting_start) vortex_update(frame_dt);
        if (!intro && !waiting_start && subject == 2) fib_update(frame_dt);
        text_n = 0;
        if (!intro && !waiting_start && subject == 1) check_milestones(&s);
        if (!intro && !waiting_start && subject == 3) check_prime_milestones();
        if (!intro && !waiting_start && subject == 4) check_doubling_milestones();
        if (!intro && !waiting_start) check_sand();
        if (!intro && waiting_start) {
            draw_background(sim_t, 0);
            cv_text_center(&C, W / 2, 250, subject == 4 ? "1" : subject == 2 ? "1." : subject == 3 ? "2" : "3.", 220, rgb(0xfff1a8, 1));
            cv_text_center(&C, W / 2, 470, subject == 4 ? "Press A to start doubling forever!" : subject == 3 ? "Press A to start finding primes forever!" : subject == 2 ? "Press A to start finding the golden ratio's digits!" : "Press A to start finding pi's digits!", 42, rgb(0xffffff, 0.95f));
            cv_text_center(&C, W / 2, 530, "The count starts at 0", 28, rgb(0xc9d6ff, 0.85f));
            cv_text_center(&C, W / 2, 575, "A  start      B  back to the menu", 24, rgb(0xffffff, 0.7f));
        } else if (intro && subject == 4) draw_doubling_intro((float)intro_t);
        else if (intro && subject == 3) draw_prime_intro((float)intro_t);
        else if (intro && subject == 2) draw_golden_intro((float)intro_t);
        else if (intro) draw_intro((float)intro_t);
        else if (subject == 4) {
            if (settings_on) draw_background(sim_t, 0);
            else if (view_mode == 0) draw_doubling_vortex(sim_t);
            else if (view_mode == 1) draw_doubling_binary(sim_t);
            else if (view_mode == 2) draw_doubling_growth(sim_t);
            else draw_sand(&s, sim_t);
            if (dash_on && !settings_on && view_mode != 3) draw_doubling_dashboard();
            draw_milestone((float)DT);
            draw_hints((float)DT);
            if (settings_on) draw_settings();
        } else if (subject == 3) {
            if (settings_on) draw_background(sim_t, 0);
            else if (view_mode == 0) draw_prime_stream(sim_t);
            else if (view_mode == 1) draw_ulam(sim_t);
            else if (view_mode == 2) draw_prime_gaps(sim_t);
            else draw_sand(&s, sim_t);
            if (dash_on && !settings_on && view_mode != 3) draw_prime_dashboard(sim_t);
            draw_milestone((float)DT);
            draw_hints((float)DT);
            if (settings_on) draw_settings();
        } else if (subject == 2) {
            if (settings_on) draw_background(sim_t, 0);
            else if (view_mode == 0) draw_golden_spiral(&s, sim_t);
            else if (view_mode == 1) draw_sunflower(&s, sim_t);
            else if (view_mode == 2) draw_ratios(&s, sim_t);
            else draw_sand(&s, sim_t);
            if (dash_on && !settings_on && view_mode != 3) draw_dashboard(&s, sim_t, power);
            draw_milestone((float)DT);
            draw_hints((float)DT);
            if (settings_on) draw_settings();
        } else {
            if (settings_on) { draw_background(sim_t, 0); }
            else if (view_mode == 0) draw_trail(&s, sim_t);
            else if (view_mode == 1) draw_walk(&s, sim_t);
            else if (view_mode == 2) draw_river(&s, sim_t);
            else draw_sand(&s, sim_t);
            if (dash_on && !settings_on && view_mode != 3) draw_dashboard(&s, sim_t, power);
            draw_milestone((float)DT);
            draw_hints((float)DT);
            if (settings_on) draw_settings();
            if (s.n == 0) cv_text_center(&C, 480, 380, "Warming up...", 48, rgb(0xffffff, 0.8f));
        }
        gl_present(&g);
        if (shot) {
            size_t len = strlen(shot); int ppm = len > 4 && !strcmp(shot + len - 4, ".ppm");
            if (ppm && frame == shot_frame) { if (save_ppm(&g, shot) == 0) printf("screenshot: %s (frame %ld)\n", shot, frame); if (seconds <= 0) g_quit = 1; }
            if (!ppm && shot_list) { char p[512]; snprintf(p, sizeof p, "%s/frame_%05ld.ppm", shot, frame); save_ppm(&g, p); }
        }
        if (!headless) {
            mgs_gl_swap(&g);
            /* lock 30 fps: sleep until the next 1/30 s boundary, aligned to the clock */
            static double next30;
            double tn = now_s();
            if (next30 == 0) next30 = tn;
            next30 += 1.0 / 30.0;
            if (next30 < tn - 1.0 / 30.0) next30 = tn; /* already late: do not add another 1/30 s */
            double wait = next30 - tn;
            if (wait > 0.0005) {
                struct timespec ts = { (time_t)wait, (long)((wait - (time_t)wait) * 1e9) };
                nanosleep(&ts, 0);
            }
        }
        mgs_gl_tick();
        for (GLenum e; (e = glGetError()) != GL_NO_ERROR;) { if (glerr < 5) fprintf(stderr, "pi-forever: GL error 0x%x\n", e); glerr++; }
        frame++; sframes++;
        double t = now_s();
        if (t - stat_t >= 2.0) {
            printf("pi-forever: %.1f fps, %llu digits, %.1f digits/s, %.2f MB, intro %d view %d\n", sframes / (t - stat_t), (unsigned long long)s.n, s.dps, s.mem / 1048576.0, intro, view_mode);
            stat_t = t; sframes = 0;
        }
        double elapsed = headless ? frame * DT : t - start;
        if (seconds > 0 && elapsed >= seconds) break;
    }
    if (wav) {
        int frames_a = (int)(frame * DT * 48000);
        int16_t *ab = malloc((size_t)frames_a * 4);
        mgs_audio_render(ab, frames_a);
        FILE *wf = fopen(wav, "wb");
        if (wf) {
            uint32_t dl = (uint32_t)frames_a * 4, riff = 36 + dl, sr = 48000, br = 48000 * 4;
            uint16_t fmt = 1, ch = 2, ba = 4, bits = 16; uint32_t fsz = 16;
            fwrite("RIFF",1,4,wf); fwrite(&riff,4,1,wf); fwrite("WAVEfmt ",1,8,wf);
            fwrite(&fsz,4,1,wf); fwrite(&fmt,2,1,wf); fwrite(&ch,2,1,wf); fwrite(&sr,4,1,wf); fwrite(&br,4,1,wf); fwrite(&ba,2,1,wf); fwrite(&bits,2,1,wf);
            fwrite("data",1,4,wf); fwrite(&dl,4,1,wf); fwrite(ab,4,(size_t)frames_a,wf); fclose(wf);
        }
        free(ab);
    }
    double wall = now_s() - start;
    printf("pi-forever: %ld frames in %.1f s (%.1f fps), %ld GL errors, %llu digits\n", frame, wall, frame / wall, glerr, (unsigned long long)G.n);
    mgs_audio_close();
    if (!headless) mgs_input_close(&in);
    mgs_gl_close(&g);   /* restore DRM and KD_TEXT before waiting on the generator */
    atomic_store(&G.stop, 1);
    /* a Chudnovsky round cannot be interrupted; do not hang the VT waiting for it */
    {
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 1;
        if (G.th && pthread_timedjoin_np(G.th, 0, &ts)) {
            printf("pi-forever: generator still finishing a round; exiting anyway\n");
            fflush(stdout);
            _exit(0);
        }
    }
    free(G.dig);
    return 0;
}
