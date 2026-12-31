/* canvas.c - tiny software 2D canvas (RGBA8) with anti-aliased shapes, drawn on the CPU and shown through a GL texture.
 * Everything is procedural: no images. Text comes from the baked Fredoka alpha atlas (font_atlas.h). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "font_atlas.h"

typedef struct { int w, h; uint8_t *p; } cv;
typedef struct { float r, g, b, a; } col;   /* 0..1, straight alpha */

static col rgb(unsigned hex, float a) { return (col){ ((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, a }; }
static col mixc(col a, col b, float t) { return (col){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t }; }
static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float smoothf(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }

static inline void cv_blend(cv *c, int x, int y, col k, float cov) {
    if ((unsigned)x >= (unsigned)c->w || (unsigned)y >= (unsigned)c->h) return;
    float a = k.a * cov; if (a <= 0.002f) return; if (a > 1) a = 1;
    uint8_t *d = c->p + ((size_t)y * c->w + x) * 4;
    float ia = 1 - a;
    d[0] = (uint8_t)(k.r * 255 * a + d[0] * ia + 0.5f);
    d[1] = (uint8_t)(k.g * 255 * a + d[1] * ia + 0.5f);
    d[2] = (uint8_t)(k.b * 255 * a + d[2] * ia + 0.5f);
    d[3] = 255;
}
static void cv_clear(cv *c, col k) {
    for (int i = 0; i < c->w * c->h; i++) { uint8_t *d = c->p + i * 4; d[0] = k.r * 255; d[1] = k.g * 255; d[2] = k.b * 255; d[3] = 255; }
}
/* vertical gradient with a soft radial glow */
static void cv_background(cv *c, col top, col bot, float gx, float gy, float gr, col glow, float t) {
    for (int y = 0; y < c->h; y++) {
        float fy = (float)y / c->h;
        col base = mixc(top, bot, fy);
        for (int x = 0; x < c->w; x++) {
            float dx = x - gx, dy = y - gy, d = sqrtf(dx * dx + dy * dy) / gr;
            float g = glow.a * expf(-d * d * 1.6f);
            uint8_t *p = c->p + ((size_t)y * c->w + x) * 4;
            p[0] = (uint8_t)(255 * (base.r + (glow.r - base.r) * g));
            p[1] = (uint8_t)(255 * (base.g + (glow.g - base.g) * g));
            p[2] = (uint8_t)(255 * (base.b + (glow.b - base.b) * g));
            p[3] = 255;
        }
    }
    (void)t;
}
static void cv_rect(cv *c, float x, float y, float w, float h, col k) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y), x1 = (int)ceilf(x + w), y1 = (int)ceilf(y + h);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float cx = clampf(fminf(i + 1, x + w) - fmaxf(i, x), 0, 1), cy = clampf(fminf(j + 1, y + h) - fmaxf(j, y), 0, 1);
        cv_blend(c, i, j, k, cx * cy);
    }
}
/* signed distance to rounded rectangle centred at (cx, cy) */
static float sd_rrect(float px, float py, float cx, float cy, float hw, float hh, float r) {
    float qx = fabsf(px - cx) - hw + r, qy = fabsf(py - cy) - hh + r;
    float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;
}
static void cv_rrect(cv *c, float x, float y, float w, float h, float r, col k) {
    int x0 = (int)floorf(x - 1), y0 = (int)floorf(y - 1), x1 = (int)ceilf(x + w + 1), y1 = (int)ceilf(y + h + 1);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float d = sd_rrect(i + 0.5f, j + 0.5f, x + w / 2, y + h / 2, w / 2, h / 2, r);
        cv_blend(c, i, j, k, clampf(0.5f - d, 0, 1));
    }
}
static void cv_rrect_line(cv *c, float x, float y, float w, float h, float r, float th, col k) {
    int x0 = (int)floorf(x - th - 1), y0 = (int)floorf(y - th - 1), x1 = (int)ceilf(x + w + th + 1), y1 = (int)ceilf(y + h + th + 1);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float d = fabsf(sd_rrect(i + 0.5f, j + 0.5f, x + w / 2, y + h / 2, w / 2, h / 2, r)) - th / 2;
        cv_blend(c, i, j, k, clampf(0.5f - d, 0, 1));
    }
}
static void cv_circle(cv *c, float cx, float cy, float r, col k) {
    int x0 = (int)floorf(cx - r - 1), y0 = (int)floorf(cy - r - 1), x1 = (int)ceilf(cx + r + 1), y1 = (int)ceilf(cy + r + 1);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
        cv_blend(c, i, j, k, clampf(r - sqrtf(dx * dx + dy * dy) + 0.5f, 0, 1));
    }
}
/* soft glow: alpha falls off smoothly from the centre */
static void cv_glow(cv *c, float cx, float cy, float r, col k) {
    int x0 = (int)floorf(cx - r), y0 = (int)floorf(cy - r), x1 = (int)ceilf(cx + r), y1 = (int)ceilf(cy + r);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float dx = i + 0.5f - cx, dy = j + 0.5f - cy, d = sqrtf(dx * dx + dy * dy) / r;
        if (d >= 1) continue;
        float f = (1 - d); f = f * f;
        cv_blend(c, i, j, k, f);
    }
}
static void cv_ring(cv *c, float cx, float cy, float r, float th, col k) {
    int x0 = (int)floorf(cx - r - th - 1), y0 = (int)floorf(cy - r - th - 1), x1 = (int)ceilf(cx + r + th + 1), y1 = (int)ceilf(cy + r + th + 1);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
        float d = fabsf(sqrtf(dx * dx + dy * dy) - r) - th / 2;
        cv_blend(c, i, j, k, clampf(0.5f - d, 0, 1));
    }
}
/* arc from angle a0 to a1 (radians, clockwise on screen if a1 > a0 going through positive), centred cx,cy */
static void cv_arc(cv *c, float cx, float cy, float r, float th, float a0, float a1, col k) {
    float ext = r + th + 2;
    int x0 = (int)floorf(cx - ext), y0 = (int)floorf(cy - ext), x1 = (int)ceilf(cx + ext), y1 = (int)ceilf(cy + ext);
    while (a1 < a0) a1 += 6.2831853f;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
        float d = fabsf(sqrtf(dx * dx + dy * dy) - r) - th / 2;
        float cov = clampf(0.5f - d, 0, 1);
        if (cov <= 0) continue;
        float a = atan2f(dy, dx);
        while (a < a0) a += 6.2831853f;
        if (a > a1) {   /* round caps */
            float e0x = cx + cosf(a0) * r, e0y = cy + sinf(a0) * r, e1x = cx + cosf(a1) * r, e1y = cy + sinf(a1) * r;
            float d0 = hypotf(i + 0.5f - e0x, j + 0.5f - e0y), d1 = hypotf(i + 0.5f - e1x, j + 0.5f - e1y);
            cov = clampf(th / 2 - fminf(d0, d1) + 0.5f, 0, 1);
        }
        cv_blend(c, i, j, k, cov);
    }
}
static float sd_seg(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    float t = (vx * vx + vy * vy) > 0 ? clampf((wx * vx + wy * vy) / (vx * vx + vy * vy), 0, 1) : 0;
    return hypotf(wx - vx * t, wy - vy * t);
}
static void cv_line(cv *c, float ax, float ay, float bx, float by, float th, col k) {
    int x0 = (int)floorf(fminf(ax, bx) - th - 1), y0 = (int)floorf(fminf(ay, by) - th - 1);
    int x1 = (int)ceilf(fmaxf(ax, bx) + th + 1), y1 = (int)ceilf(fmaxf(ay, by) + th + 1);
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++)
        cv_blend(c, i, j, k, clampf(th / 2 - sd_seg(i + 0.5f, j + 0.5f, ax, ay, bx, by) + 0.5f, 0, 1));
}
/* filled convex polygon, anti-aliased by 4x4 supersampling of the edge pixels only (simple: 3x3) */
static void cv_poly(cv *c, const float *xy, int n, col k) {
    float mnx = 1e9, mny = 1e9, mxx = -1e9, mxy = -1e9;
    for (int i = 0; i < n; i++) { mnx = fminf(mnx, xy[2*i]); mxx = fmaxf(mxx, xy[2*i]); mny = fminf(mny, xy[2*i+1]); mxy = fmaxf(mxy, xy[2*i+1]); }
    /* orientation */
    float area = 0; for (int i = 0; i < n; i++) { int j = (i + 1) % n; area += xy[2*i] * xy[2*j+1] - xy[2*j] * xy[2*i+1]; }
    float sgn = area >= 0 ? 1 : -1;
    for (int j = (int)floorf(mny - 1); j <= (int)ceilf(mxy + 1); j++) for (int i = (int)floorf(mnx - 1); i <= (int)ceilf(mxx + 1); i++) {
        int inside = 0; const int S = 3;
        for (int sy = 0; sy < S; sy++) for (int sx = 0; sx < S; sx++) {
            float px = i + (sx + 0.5f) / S, py = j + (sy + 0.5f) / S; int in = 1;
            for (int e = 0; e < n && in; e++) {
                int f = (e + 1) % n;
                float cr = (xy[2*f] - xy[2*e]) * (py - xy[2*e+1]) - (xy[2*f+1] - xy[2*e+1]) * (px - xy[2*e]);
                if (cr * sgn < 0) in = 0;
            }
            inside += in;
        }
        if (inside) cv_blend(c, i, j, k, inside / (float)(S * S));
    }
}


/* Text can be deferred and drawn later as resolution-independent SDF glyphs. */
static int text_defer = 0;
typedef struct { float x, y, size; col k; char s[192]; } text_cmd;
static text_cmd *text_cmds;
static int text_n, text_cap;
static void text_record(float x, float y, const char *s, float size, col k) {
    if (text_n == text_cap) { text_cap = text_cap ? text_cap * 2 : 128; text_cmds = realloc(text_cmds, (size_t)text_cap * sizeof *text_cmds); }
    text_cmd *c = &text_cmds[text_n++];
    c->x = x; c->y = y; c->size = size; c->k = k;
    snprintf(c->s, sizeof c->s, "%s", s);
}

/* ---------------- text ---------------- */
static const glyph *glyph_find(unsigned cp) {
    for (size_t i = 0; i < sizeof GLYPHS / sizeof GLYPHS[0]; i++) if (GLYPHS[i].cp == cp) return &GLYPHS[i];
    return &GLYPHS[0];
}
static unsigned utf8_next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p;
    if (c < 0x80) { *s += 1; return c; }
    if ((c & 0xE0) == 0xC0) { unsigned r = ((c & 0x1F) << 6) | (p[1] & 0x3F); *s += 2; return r; }
    if ((c & 0xF0) == 0xE0) { unsigned r = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); *s += 3; return r; }
    *s += 1; return '?';
}
static float text_width(const char *s, float size) {
    float w = 0, sc = size / FONT_PX;
    while (*s) { unsigned cp = utf8_next(&s); w += glyph_find(cp)->adv * sc; }
    return w;
}
static float glyph_alpha(const glyph *g, float u, float v) {   /* bilinear, u,v in glyph pixels */
    u -= 0.5f; v -= 0.5f;
    int x0 = (int)floorf(u), y0 = (int)floorf(v); float fx = u - x0, fy = v - y0;
    float acc = 0;
    for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
        int x = x0 + i, y = y0 + j;
        float a = 0;
        if (x >= 0 && y >= 0 && x < g->w && y < g->h) a = FONT_ALPHA[(g->y + y) * FONT_AW + g->x + x] / 255.0f;
        acc += a * (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
    }
    return acc;
}
/* draw text with baseline at y; returns advance */
static float cv_text(cv *c, float x, float y, const char *s, float size, col k) {
    if (text_defer) { text_record(x, y, s, size, k); return text_width(s, size); }
    float sc = size / FONT_PX, start = x;
    while (*s) {
        unsigned cp = utf8_next(&s); const glyph *g = glyph_find(cp);
        if (g->w && g->h) {
            float gx = x + g->bx * sc, gy = y - FONT_ASC * sc + g->by * sc;
            float dw = g->w * sc, dh = g->h * sc;
            for (int j = (int)floorf(gy); j <= (int)ceilf(gy + dh); j++) for (int i = (int)floorf(gx); i <= (int)ceilf(gx + dw); i++) {
                float u = (i + 0.5f - gx) / sc, v = (j + 0.5f - gy) / sc;
                float a = glyph_alpha(g, u, v);
                if (a > 0) cv_blend(c, i, j, k, a);
            }
        }
        x += g->adv * sc;
    }
    return x - start;
}
static void cv_text_center(cv *c, float cx, float y, const char *s, float size, col k) { cv_text(c, cx - text_width(s, size) / 2, y, s, size, k); }
static void cv_text_right(cv *c, float rx, float y, const char *s, float size, col k) { cv_text(c, rx - text_width(s, size), y, s, size, k); }
/* text with a soft dark shadow for readability */
static void cv_text_shadow(cv *c, float x, float y, const char *s, float size, col k, int center) {
    col sh = { 0, 0, 0.05f, 0.45f * k.a };
    float ox = size * 0.04f, oy = size * 0.06f;
    if (center) { cv_text_center(c, x + ox, y + oy, s, size, sh); cv_text_center(c, x, y, s, size, k); }
    else { cv_text(c, x + ox, y + oy, s, size, sh); cv_text(c, x, y, s, size, k); }
}
