/* Shared inward vortex. Each item keeps its identity until it fades out. */
#define VORTEX_CAP 512
#define VORTEX_MAX_SPEED 15.0

typedef struct {
    uint64_t index;
    uint64_t prime;
    char dbl_label[28];
    unsigned char dbl_last;
    unsigned char dbl_ok;
} vortex_item;

static struct {
    double head, velocity, previous, source_rate;
    uint64_t born, next;
    int sampled;
    vortex_item item[VORTEX_CAP];
} VX;

static uint64_t (*vortex_prime_value)(uint64_t index1);
static void (*vortex_doubling_label)(vortex_item *v, uint64_t index);

static void vortex_update(double dt) {
    if (dt <= 0) return;
    dt = fmin(dt, 0.25);
    double delta = fmax(0, shown - VX.previous);
    VX.previous = shown;
    VX.source_rate += (delta / dt - VX.source_rate) * (1.0 - exp(-dt / 0.30));

    uint64_t available = (uint64_t)floor(shown);
    uint64_t pending = available > VX.next ? available - VX.next : 0;
    int full = era >= era_count - 2;
    double rate = full ? VORTEX_MAX_SPEED : era_rate();
    int high = full || rate > VORTEX_MAX_SPEED;

    double offset = (double)VX.next - (double)VX.born;
    double goal = shown - offset;
    double gap = goal - VX.head;

    if (high && pending > 2) VX.sampled = 1;
    if (!high && VX.sampled && pending <= 2 && gap >= -0.02) VX.sampled = 0;

    double desired;
    if (high && VX.sampled) {
        desired = VORTEX_MAX_SPEED;
        if (pending == 0)
            desired = fmin(desired, fmax(0, (double)(VX.born + 1) - VX.head) * 4.0);
    } else {
        desired = fmin(rate, VX.source_rate) + 3.0 * gap;
        if (VX.sampled) {
            /* Still waiting for the slower source to line up after sampling.
               Keep existing items moving gently through the current interval. */
            double remain = fmax(0, (double)(VX.born + 1) - VX.head);
            desired = fmin(rate, remain * 3.0 + (pending ? rate : 0));
        }
    }

    desired = fmax(0.0, fmin(VORTEX_MAX_SPEED, desired));
    VX.velocity += (desired - VX.velocity) * (1.0 - exp(-dt / 0.14));
    double step = VX.velocity * dt;

    double limit = (double)VX.born + (double)pending + 1.0 - 0.000001;
    if (!VX.sampled && goal < limit) limit = fmax(VX.head, goal);
    if (VX.head + step > limit) step = fmax(0.0, limit - VX.head);
    VX.head += step;

    while ((double)(VX.born + 1) <= VX.head) {
        if (VX.next >= available) {
            VX.head = (double)(VX.born + 1) - 0.000001;
            break;
        }
        uint64_t idx = VX.next;
        /* Keep the opening digits consecutive so the trail starts 3.14159... */
        if (VX.born >= 16 && VX.sampled && available - 1 > idx) {
            /* Keep a few recent items in reserve so bursts don't interrupt the flow. */
            uint64_t reserve = high ? 6 : 0;
            uint64_t candidate = available > reserve ? available - 1 - reserve : 0;
            if (candidate > idx) idx = candidate;
        }
        vortex_item *v = &VX.item[VX.born % VORTEX_CAP];
        v->index = idx;
        v->prime = 0;
        v->dbl_ok = 0;
        if (subject == 3 && vortex_prime_value) v->prime = vortex_prime_value(idx + 1);
        if (subject == 4 && vortex_doubling_label) vortex_doubling_label(v, idx);
        VX.next = idx + 1;
        VX.born++;
    }
}

static void vortex_style(float age, float base, float emphasis, float end,
                         float *size, float *alpha, float *glow) {
    float x, y, p;
    spiral_point(age, 0, 0, 1, &x, &y, &p);
    *size = base * p * (1.0f + emphasis * expf(-0.7f * age));
    float enter = smoothf(0.0f, 0.65f, age);
    float fade = clampf(0.10f + 0.90f * p, 0.05f, 1.0f);
    if (age > end - 18.0f) fade *= clampf((end - age) / 18.0f, 0, 1);
    *alpha = enter * fade;
    *glow = enter * expf(-1.2f * age);
}

/* Soft inward shimmer used when the number stream is too fast to read.
   Particles travel along the spiral toward the centre. No chords, no digits. */
static float vortex_blur_target(void) {
    if (VX.source_rate <= 15.0) return 0;
    float b = (float)((VX.source_rate - 15.0) / 90.0);
    if (b > 1) b = 1;
    return b;
}
static void vortex_shimmer(float cx, float cy, float spread, float yscale, double head, float t, float blur, float span) {
    if (blur <= 0.01f) return;
    float rush = 0.55f + blur * 1.8f;
    int smears = 70 + (int)(blur * 90.0f);
    for (int k = 0; k < smears; k++) {
        float age = fmodf((float)k * span / (float)smears + (float)head * rush, span);
        float tw = 0.55f + 0.45f * sinf(t * (2.2f + blur * 3.5f) + (float)k * 1.7f);
        int d = (k * 3 + (int)(t * 4.0f) + k / 3) % 10;
        float prevx = 0, prevy = 0;
        for (int s = 0; s < 5; s++) {
            float a = age + (float)s * (1.1f + blur * 1.6f);
            if (a > span) break;
            float x, y, p;
            spiral_point(a, cx, cy, spread, &x, &y, &p);
            y = cy + (y - cy) * yscale;
            float fade = blur * tw * clampf(p * 1.5f, 0.06f, 1.0f) * (1.0f - (float)s * 0.16f);
            float rad = (7.0f + 16.0f * blur) * (0.55f + p);
            cv_glow(&C, x, y, rad, dcol(d, 0.72f * fade));
            if (s == 0 && tw > 0.82f)
                cv_glow(&C, x, y, rad * 0.45f, rgb(0xfff6d8, 0.55f * fade));
            prevx = x; prevy = y;
        }
        (void)prevx; (void)prevy;
    }
    /* Gentle rotating haze, strongest toward the centre. */
    int haze = 10 + (int)(blur * 8.0f);
    for (int k = 0; k < haze; k++) {
        float age = span * (0.42f + 0.55f * (float)k / (float)haze);
        float x, y, p;
        spiral_point(age, cx, cy, spread, &x, &y, &p);
        y = cy + (y - cy) * yscale;
        float ang = t * (0.35f + blur * 0.8f) + (float)k * 0.7f;
        x += cosf(ang) * (6.0f + 10.0f * blur);
        y += sinf(ang) * (4.0f + 7.0f * blur);
        float fade = blur * (0.22f + 0.28f * p);
        cv_glow(&C, x, y, 28.0f + 52.0f * blur * (0.4f + p), dcol((k * 2) % 10, fade));
    }
}
