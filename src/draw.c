/* Geo Grid (N64) - renderer.
 *
 * Everything is a lit vector primitive on black: the deforming grid, the
 * eight enemy silhouettes, the ship, bullets, particles and a 5x7 HUD font.
 * Triangles in RDP standard mode, rectangles in fill mode.
 */
#include <libdragon.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

#include "gw.h"

/* --------------------------------------------------------------- palette */
static color_t C(int r, int g, int b) { return RGBA32(r, g, b, 255); }

#define COL_GRID      C(28, 108, 255)
#define COL_GRID_HOT  C(80, 195, 255)
#define COL_PLAYER    C(185, 250, 255)
#define COL_PLAYER_C  C(255, 255, 255)
#define COL_BULLET    C(255, 238, 170)
#define COL_TEXT      C(200, 235, 255)
#define COL_TEXT_DIM  C(70, 130, 200)

static color_t scale_color(color_t c, float f)
{
    int r = (int)((float)c.r * f);
    int g = (int)((float)c.g * f);
    int b = (int)((float)c.b * f);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return C(r, g, b);
}

static inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}
#define COL_SAVE_OK   C(120, 235, 160)
#define COL_SAVE_NO   C(235, 120, 100)

/* ---------------------------------------------------------------- transform */
static float cam_x, cam_y;

static inline float sx(float wx) { return wx - cam_x; }
static inline float sy(float wy) { return wy - cam_y; }

/* --------------------------------------------------------------- primitives */
static inline void tri(float ax, float ay, float bx, float by, float cx, float cy)
{
    float v1[2] = { ax, ay };
    float v2[2] = { bx, by };
    float v3[2] = { cx, cy };
    rdpq_triangle(&TRIFMT_FILL, v1, v2, v3);
}

static inline void quad(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy)
{
    tri(ax, ay, bx, by, cx, cy);
    tri(ax, ay, cx, cy, dx, dy);
}

static void line_thick(float x0, float y0, float x1, float y1, float w)
{
    float dx = x1 - x0, dy = y1 - y0;
    float l = sqrtf(dx * dx + dy * dy);
    if (l < 0.0001f) return;
    float nx = -dy / l * w * 0.5f;
    float ny = dx / l * w * 0.5f;
    quad(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny);
}

static void ngon(float cx, float cy, float r, int n, float rot)
{
    for (int i = 0; i < n; i++) {
        float a0 = rot + 6.2831853f * (float)i / (float)n;
        float a1 = rot + 6.2831853f * (float)(i + 1) / (float)n;
        tri(cx, cy, cx + cosf(a0) * r, cy + sinf(a0) * r,
            cx + cosf(a1) * r, cy + sinf(a1) * r);
    }
}

static void ring(float cx, float cy, float r, int n, float rot, float thickness)
{
    for (int i = 0; i < n; i++) {
        float a0 = rot + 6.2831853f * (float)i / (float)n;
        float a1 = rot + 6.2831853f * (float)(i + 1) / (float)n;
        float x0 = cx + cosf(a0) * r, y0 = cy + sinf(a0) * r;
        float x1 = cx + cosf(a1) * r, y1 = cy + sinf(a1) * r;
        line_thick(x0, y0, x1, y1, thickness);
    }
}

/* ------------------------------------------------------------------- font */
/* 5x7 bitmap glyphs, ASCII 32..90. */
static const uint8_t FONT5x7[59][7] = {
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* space */
    { 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0, 0b00100 },                /* ! */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* " */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* # */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* $ */
    { 0b11001, 0b11010, 0b00100, 0b01000, 0b10110, 0b00110, 0 },               /* % */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* & */
    { 0b00100, 0b00100, 0, 0, 0, 0, 0 },                                       /* ' */
    { 0b00010, 0b00100, 0b01000, 0b01000, 0b01000, 0b00100, 0b00010 },         /* ( */
    { 0b01000, 0b00100, 0b00010, 0b00010, 0b00010, 0b00100, 0b01000 },         /* ) */
    { 0, 0b10101, 0b01110, 0b11111, 0b01110, 0b10101, 0 },                     /* * */
    { 0, 0b00100, 0b00100, 0b11111, 0b00100, 0b00100, 0 },                     /* + */
    { 0, 0, 0, 0, 0, 0b00110, 0b01100 },                                       /* , */
    { 0, 0, 0, 0b11111, 0, 0, 0 },                                             /* - */
    { 0, 0, 0, 0, 0, 0b00110, 0b00110 },                                       /* . */
    { 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0, 0 },                     /* / */
    { 0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110 },         /* 0 */
    { 0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110 },         /* 1 */
    { 0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111 },         /* 2 */
    { 0b11111, 0b00010, 0b00100, 0b00010, 0b00001, 0b10001, 0b01110 },         /* 3 */
    { 0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010 },         /* 4 */
    { 0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110 },         /* 5 */
    { 0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110 },         /* 6 */
    { 0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000 },         /* 7 */
    { 0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110 },         /* 8 */
    { 0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100 },         /* 9 */
    { 0, 0b00100, 0b00100, 0, 0b00100, 0b00100, 0 },                           /* : */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* ; */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* < */
    { 0, 0, 0b11111, 0, 0b11111, 0, 0 },                                       /* = */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* > */
    { 0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0, 0b00100 },               /* ? */
    { 0, 0, 0, 0, 0, 0, 0 },                                                   /* @ */
    { 0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001 },         /* A */
    { 0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110 },         /* B */
    { 0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110 },         /* C */
    { 0b11110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b11110 },         /* D */
    { 0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111 },         /* E */
    { 0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000 },         /* F */
    { 0b01110, 0b10001, 0b10000, 0b10111, 0b10001, 0b10001, 0b01111 },         /* G */
    { 0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001 },         /* H */
    { 0b01110, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110 },         /* I */
    { 0b00111, 0b00010, 0b00010, 0b00010, 0b00010, 0b10010, 0b01100 },         /* J */
    { 0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001 },         /* K */
    { 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111 },         /* L */
    { 0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001 },         /* M */
    { 0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001 },         /* N */
    { 0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110 },         /* O */
    { 0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000 },         /* P */
    { 0b01110, 0b10001, 0b10001, 0b10001, 0b10101, 0b10010, 0b01101 },         /* Q */
    { 0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001 },         /* R */
    { 0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110 },         /* S */
    { 0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100 },         /* T */
    { 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110 },         /* U */
    { 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01010, 0b00100 },         /* V */
    { 0b10001, 0b10001, 0b10001, 0b10101, 0b10101, 0b11011, 0b10001 },         /* W */
    { 0b10001, 0b10001, 0b01010, 0b00100, 0b01010, 0b10001, 0b10001 },         /* X */
    { 0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100, 0b00100 },         /* Y */
    { 0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b11111 },         /* Z */
};

static void fill_rect(color_t c, float x, float y, float w, float h)
{
    if (w <= 0 || h <= 0) return;
    rdpq_set_fill_color(c);
    rdpq_fill_rectangle((int)x, (int)y, (int)(x + w), (int)(y + h));
}

static void draw_char(char ch, float x, float y, int scale, color_t c)
{
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    int idx = (int)ch - 32;
    if (idx < 0 || idx >= 59) idx = 0;
    const uint8_t *g5 = FONT5x7[idx];
    rdpq_set_fill_color(c);
    for (int row = 0; row < 7; row++) {
        uint8_t bits = g5[row];
        if (!bits) continue;
        /* Merge adjacent lit pixels into one rectangle per run. */
        int run = -1;
        for (int col = 0; col <= 5; col++) {
            bool lit = col < 5 && (bits & (1 << (4 - col)));
            if (lit && run < 0) run = col;
            if (!lit && run >= 0) {
                float px = x + run * scale;
                float py = y + row * scale;
                rdpq_fill_rectangle((int)px, (int)py,
                                    (int)(px + (col - run) * scale),
                                    (int)(py + scale));
                run = -1;
            }
        }
    }
}

static void draw_text(float x, float y, int scale, color_t c, const char *s)
{
    while (*s) {
        if (*s != ' ') draw_char(*s, x, y, scale, c);
        x += 6 * scale;
        s++;
    }
}

static float text_w(const char *s, int scale)
{
    int n = (int)strlen(s);
    return (float)(n * 6 * scale) - scale;
}

static void draw_text_centered(float y, int scale, color_t c, const char *s)
{
    draw_text((SCREEN_W - text_w(s, scale)) * 0.5f, y, scale, c, s);
}

/* Neon sign treatment: a dim copy behind and below the solid glyphs. */
static void draw_text_centered_glow(float y, int scale, color_t c, const char *s)
{
    float x = (SCREEN_W - text_w(s, scale)) * 0.5f;
    color_t g = scale_color(c, 0.30f);
    draw_text(x - 1, y, scale, g, s);
    draw_text(x + 1, y, scale, g, s);
    draw_text(x, y + 1, scale, g, s);
    draw_text(x, y, scale, c, s);
}

static void draw_number(float x, float y, int scale, color_t c, long v)
{
    char buf[16];
    int i = 0;
    if (v < 0) v = 0;
    if (v == 0) buf[i++] = '0';
    while (v > 0 && i < 15) {
        buf[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    buf[i] = 0;
    for (int a = 0, b = i - 1; a < b; a++, b--) {
        char t = buf[a]; buf[a] = buf[b]; buf[b] = t;
    }
    draw_text(x, y, scale, c, buf);
}

/* ------------------------------------------------------------------- grid */
static void grid_displace(float wx, float wy, float *ox, float *oy)
{
    *ox = 0;
    *oy = 0;

    /* The hull drags a small warp lens through the lattice.  It trails the
     * ship, grows with speed, and leaves the grid untouched at rest. */
    if ((g.state == GS_PLAY || g.state == GS_DEMO) && !g.dead) {
        float sp = sqrtf(g.pvx * g.pvx + g.pvy * g.pvy);
        if (sp > 3.0f) {
            float nx = g.pvx / sp, ny = g.pvy / sp;
            float cx = g.px - nx * 10.0f;
            float cy = g.py - ny * 10.0f;
            float dx = wx - cx, dy = wy - cy;
            float d2 = dx * dx + dy * dy;
            const float radius = 32.0f;
            if (d2 < radius * radius && d2 > 0.0001f) {
                float d = sqrtf(d2);
                float fall = 1.0f - d / radius;
                float amp = (sp / PLAYER_SPEED) * 2.8f * fall * fall;
                float ux = dx / d, uy = dy / d;
                /* radial bend plus a little forward push for a bow wave */
                *ox += ux * amp + nx * amp * 0.35f;
                *oy += uy * amp + ny * amp * 0.35f;
            }
        }
    }

    for (int i = 0; i < MAX_IMPULSES; i++) {
        impulse_t *im = &g.impulses[i];
        if (im->age <= 0) continue;
        float dx = wx - im->x;
        float dy = wy - im->y;
        float d = sqrtf(dx * dx + dy * dy);
        if (d > im->radius || d < 0.001f) continue;
        float t = im->age / im->life;
        float fall = 1.0f - d / im->radius;
        float amp = im->amp * fall * fall * (1.0f - t);
        *ox += (dx / d) * amp;
        *oy += (dy / d) * amp;
    }
}

/* ---------------------------------------------------------- background */
static void draw_background(float t)
{
    rdpq_set_mode_fill(C(0, 0, 0));

    /* deep indigo sky, darkest toward the bottom */
    for (int i = 0; i < 8; i++) {
        int b = 20 - i * 2;
        if (b < 0) b = 0;
        fill_rect(C(2, 5, b), 0, (float)i * 30.0f, SCREEN_W, 31);
    }

    /* sparse stars with a slow twinkle */
    for (int i = 0; i < 44; i++) {
        uint32_t h = hash32((uint32_t)i * 2654435761u + 17u);
        float x = (float)(h % SCREEN_W);
        float y = (float)((h >> 9) % SCREEN_H);
        float tw = sinf(t * 1.4f + (float)i * 0.9f);
        if (tw < -0.1f) continue;
        int v = 50 + (int)((tw + 1.0f) * 60.0f);
        fill_rect(C(v / 2, v / 2, v), x, y, 1, 1);
    }
}

/* Axis-aligned grid segment as a filled rectangle. Caller owns fill mode and
 * color. Outward rounding keeps adjacent segments from showing hairline gaps. */
static void fill_grid_segment(float x0, float y0, float x1, float y1, float w)
{
    if (fabsf(x1 - x0) < 0.5f) {
        float lo = y0 < y1 ? y0 : y1;
        float hi = y0 < y1 ? y1 : y0;
        rdpq_fill_rectangle((int)floorf(x0 - w * 0.5f), (int)floorf(lo),
                            (int)ceilf(x0 + w * 0.5f), (int)ceilf(hi));
    } else {
        float lo = x0 < x1 ? x0 : x1;
        float hi = x0 < x1 ? x1 : x0;
        rdpq_fill_rectangle((int)floorf(lo), (int)floorf(y0 - w * 0.5f),
                            (int)ceilf(hi), (int)ceilf(y0 + w * 0.5f));
    }
}

static void draw_grid(void)
{
    const float spacing = 40.0f;
    const float step = spacing;   /* one segment per cell keeps setup cost down */
    int hot = g.alive_count > 40;
    color_t base = hot ? COL_GRID_HOT : COL_GRID;
    float pulse = 1.0f + 0.10f * sinf((float)g.elapsed * 2.4f);
    float w = 1.8f * pulse;
    const float pad = w + 2.0f;

    /* Collect the visible lattice once. Most segments are still perfectly
     * axis-aligned, so they can be filled as rectangles; only the handful
     * touched by the ship wake or an impulse need two triangles. */
    enum { GRID_MAX = 200 };
    float x0[GRID_MAX], y0[GRID_MAX], x1[GRID_MAX], y1[GRID_MAX];
    int n = 0;

#define ADD_SEG(ax, ay, bx, by) do { \
        float _ax = (ax), _ay = (ay), _bx = (bx), _by = (by); \
        float _oax, _oay, _obx, _oby; \
        grid_displace(_ax, _ay, &_oax, &_oay); \
        grid_displace(_bx, _by, &_obx, &_oby); \
        _ax += _oax; _ay += _oay; \
        _bx += _obx; _by += _oby; \
        /* Warp is allowed to bend the lattice, never to push it through the walls. */ \
        if (_ax < 0) _ax = 0; else if (_ax > WORLD_W) _ax = WORLD_W; \
        if (_ay < 0) _ay = 0; else if (_ay > WORLD_H) _ay = WORLD_H; \
        if (_bx < 0) _bx = 0; else if (_bx > WORLD_W) _bx = WORLD_W; \
        if (_by < 0) _by = 0; else if (_by > WORLD_H) _by = WORLD_H; \
        float _x0 = sx(_ax), _y0 = sy(_ay); \
        float _x1 = sx(_bx), _y1 = sy(_by); \
        if ((_x0 < -pad && _x1 < -pad) || (_x0 > SCREEN_W + pad && _x1 > SCREEN_W + pad) || \
            (_y0 < -pad && _y1 < -pad) || (_y0 > SCREEN_H + pad && _y1 > SCREEN_H + pad)) \
            break; \
        if (n < GRID_MAX) { \
            x0[n] = _x0; y0[n] = _y0; x1[n] = _x1; y1[n] = _y1; n++; \
        } \
    } while (0)

    for (float gx = 0; gx <= WORLD_W + 0.1f; gx += spacing) {
        for (float gy = 0; gy < WORLD_H - 0.01f; gy += step) {
            float gy1 = gy + step;
            if (gy1 > WORLD_H) gy1 = WORLD_H;   /* never draw past the bottom wall */
            ADD_SEG(gx, gy, gx, gy1);
        }
    }
    for (float gy = 0; gy <= WORLD_H + 0.1f; gy += spacing) {
        for (float gx = 0; gx < WORLD_W - 0.01f; gx += step) {
            float gx1 = gx + step;
            if (gx1 > WORLD_W) gx1 = WORLD_W;   /* and never past the right wall */
            ADD_SEG(gx, gy, gx1, gy);
        }
    }
#undef ADD_SEG

    /* Straight segments: fill rectangles, no triangle setup at all. */
    if (n > 0) {
        rdpq_set_mode_fill(base);
        for (int style = 0; style < 2; style++) {
            rdpq_set_fill_color(style ? base : scale_color(base, 0.26f));
            float ww = style ? w : w * 2.2f;
            for (int i = 0; i < n; i++) {
                float dx = x1[i] - x0[i], dy = y1[i] - y0[i];
                if (fabsf(dx) < 0.5f || fabsf(dy) < 0.5f)
                    fill_grid_segment(x0[i], y0[i], x1[i], y1[i], ww);
            }
        }
    }

    /* Deformed segments: the original neon quads. */
    bool any_deformed = false;
    for (int i = 0; i < n; i++) {
        if (fabsf(x1[i] - x0[i]) >= 0.5f && fabsf(y1[i] - y0[i]) >= 0.5f) {
            any_deformed = true;
            break;
        }
    }
    if (any_deformed) {
        rdpq_set_mode_standard();
        rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
        for (int i = 0; i < n; i++) {
            if (fabsf(x1[i] - x0[i]) < 0.5f || fabsf(y1[i] - y0[i]) < 0.5f) continue;
            rdpq_set_prim_color(scale_color(base, 0.26f));
            line_thick(x0[i], y0[i], x1[i], y1[i], w * 2.2f);
            rdpq_set_prim_color(base);
            line_thick(x0[i], y0[i], x1[i], y1[i], w);
        }
    }

    /* The wall pass that follows expects standard triangle mode. */
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
}

/* ---------------------------------------------------------------- entities */
static color_t enemy_color(etype_t t)
{
    switch (t) {
    case E_WANDER:   return C(170, 90, 255);
    case E_GRUNT:    return C(110, 200, 255);
    case E_WEAVER:   return C(80, 230, 120);
    case E_SPINNER:
    case E_TINY:     return C(255, 90, 190);
    case E_WELL:     return C(240, 50, 60);
    case E_PROTON:   return C(190, 225, 255);
    case E_SNAKE:    return C(255, 150, 40);
    case E_REPULSOR: return C(255, 60, 90);
    case E_SHOOTER:  return C(255, 215, 70);
    default:         return C(255, 255, 255);
    }
}

/* A short edge-entry warning: a dim, contracting ring in the enemy's own hue.
 * The enemy is inert until the timer expires, so this is the only thing that
 * can be read as a threat while it is inside the spawn bubble. */
static void draw_spawn_telegraph(const enemy_t *e, float x, float y)
{
    float p = 1.0f - e->spawn_timer / SPAWN_TELEGRAPH;
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;

    color_t c = enemy_color(e->type);
    float pulse = 0.85f + 0.15f * sinf((float)g.elapsed * 34.0f);
    float r = 8.0f - 4.0f * p;

    rdpq_set_prim_color(scale_color(c, 0.22f));
    ring(x, y, r + 3.5f, 8, p * 2.2f, 3.8f * pulse);
    rdpq_set_prim_color(scale_color(c, 0.55f + 0.35f * p));
    ring(x, y, r, 8, -p * 2.2f, 1.4f);
    rdpq_set_prim_color(scale_color(c, 0.30f + 0.55f * p));
    ngon(x, y, 2.0f + 2.0f * p, 4, 0.785f + p);
}

static void draw_diamond(float x, float y, float r)
{
    quad(x, y - r, x + r, y, x, y + r, x - r, y);
}

static void draw_square(float x, float y, float r)
{
    quad(x - r, y - r, x + r, y - r, x + r, y + r, x - r, y + r);
}

static void draw_enemy_glow(const enemy_t *e, float x, float y, color_t c)
{
    float r = 8.6f;
    if (e->type == E_WELL) r = 11.5f;
    else if (e->type == E_SNAKE) r = 9.5f;
    else if (e->type == E_TINY) r = 6.4f;
    else if (e->type == E_SHOOTER) r = 9.2f;
    rdpq_set_prim_color(scale_color(c, 0.26f));
    ring(x, y, r, 6, e->angle, 2.8f);
}

static void draw_enemy(enemy_t *e)
{
    float x = sx(e->x), y = sy(e->y);

    if (x < -30 || y < -30 || x > SCREEN_W + 30 || y > SCREEN_H + 30) return;
    if (e->spawn_timer > 0.0f) {
        draw_spawn_telegraph(e, x, y);
        return;
    }

    color_t c = enemy_color(e->type);

    /* In a dense wave every enemy keeps its identifying silhouette but loses
     * the halo and inner facets. The shape/color read is what the player uses. */
    bool chaff = e->type == E_WANDER || e->type == E_GRUNT || e->type == E_WEAVER ||
                 e->type == E_SPINNER || e->type == E_TINY || e->type == E_PROTON;
    bool simple = (g.alive_count >= 28 && chaff) || g.alive_count >= 36;
    if (simple) {
        rdpq_set_prim_color(c);
        switch (e->type) {
        case E_WANDER:
            line_thick(x - 5, y, x + 5, y, 2.0f);
            line_thick(x, y - 5, x, y + 5, 2.0f);
            break;
        case E_GRUNT:
        case E_SHOOTER:
            draw_diamond(x, y, 6.4f);
            break;
        case E_PROTON:
            ngon(x, y, 3.2f, 6, 0.0f);
            break;
        case E_WELL:
            ring(x, y, 7.0f, 6, 0.3f, 1.8f);
            break;
        case E_SNAKE:
            for (int i = 6; i < e->trail_n; i += 6) {
                float bx = sx(e->trail_x[i]), by = sy(e->trail_y[i]);
                draw_square(bx, by, 3.6f);
            }
            draw_diamond(x, y, 6.5f);
            break;
        case E_REPULSOR:
            ngon(x, y, 7.0f, 6, e->angle);
            for (int i = -1; i <= 1; i++) {
                float a0 = e->angle + (float)i * 0.3f;
                float a1 = e->angle + (float)(i + 1) * 0.3f;
                line_thick(x + cosf(a0) * 9.0f, y + sinf(a0) * 9.0f,
                           x + cosf(a1) * 9.0f, y + sinf(a1) * 9.0f, 1.8f);
            }
            break;
        default:
            draw_square(x, y, e->type == E_TINY ? 3.4f : 5.6f);
            break;
        }
        return;
    }

    draw_enemy_glow(e, x, y, c);

    switch (e->type) {
    case E_WANDER:
        rdpq_set_prim_color(c);
        line_thick(x - 5, y, x + 5, y, 2.0f);
        line_thick(x, y - 5, x, y + 5, 2.0f);
        rdpq_set_prim_color(C(240, 210, 255));
        ngon(x, y, 1.8f, 6, 0.0f);
        break;

    case E_GRUNT:
        rdpq_set_prim_color(c);
        draw_diamond(x, y, 6.0f);
        rdpq_set_prim_color(C(210, 245, 255));
        draw_diamond(x, y, 2.6f);
        break;

    case E_WEAVER:
        rdpq_set_prim_color(c);
        draw_square(x, y, 5.2f);
        rdpq_set_prim_color(C(220, 255, 230));
        draw_square(x, y, 1.8f);
        break;

    case E_SPINNER:
        rdpq_set_prim_color(c);
        draw_square(x, y, 6.0f);
        rdpq_set_prim_color(C(255, 210, 235));
        draw_square(x, y, 2.0f);
        break;

    case E_TINY:
        rdpq_set_prim_color(c);
        draw_square(x, y, 3.4f);
        rdpq_set_prim_color(C(255, 220, 245));
        draw_square(x, y, 1.2f);
        break;

    case E_WELL: {
        float pulse = e->armed ? (1.0f + sinf((float)e->eaten + e->aux * 12.0f) * 0.12f) : 1.0f;
        rdpq_set_prim_color(c);
        ring(x, y, (e->armed ? 9.0f : 6.0f) * pulse, 8, 0.3f, 1.8f);
        rdpq_set_prim_color(C(120, 10, 20));
        ngon(x, y, 4.0f * pulse, 8, 0.3f);
        break;
    }

    case E_PROTON:
        rdpq_set_prim_color(c);
        ngon(x, y, 3.2f, 8, 0.0f);
        rdpq_set_prim_color(C(240, 250, 255));
        ngon(x, y, 1.4f, 6, 0.0f);
        break;

    case E_SNAKE: {
        /* body: segments that absorb fire; head: the only weak point */
        for (int i = 3; i < e->trail_n; i += 3) {
            float bx = sx(e->trail_x[i]), by = sy(e->trail_y[i]);
            rdpq_set_prim_color(C(170, 85, 20));
            draw_square(bx, by, 3.6f);
            rdpq_set_prim_color(C(255, 200, 110));
            draw_square(bx, by, 1.6f);
        }
        rdpq_set_prim_color(c);
        draw_diamond(x, y, 6.5f);
        rdpq_set_prim_color(C(255, 255, 235));
        draw_diamond(x, y, 2.4f);
        break;
    }

    case E_REPULSOR: {
        rdpq_set_prim_color(c);
        ngon(x, y, 7.0f, 8, e->angle);
        /* shield arc across the front face */
        rdpq_set_prim_color(C(255, 190, 200));
        for (int i = -2; i <= 2; i++) {
            float a0 = e->angle + (float)i * 0.26f;
            float a1 = e->angle + (float)(i + 1) * 0.26f;
            line_thick(x + cosf(a0) * 9.0f, y + sinf(a0) * 9.0f,
                       x + cosf(a1) * 9.0f, y + sinf(a1) * 9.0f, 1.8f);
        }
        break;
    }

    case E_SHOOTER: {
        rdpq_set_prim_color(c);
        draw_diamond(x, y, 6.8f);
        rdpq_set_prim_color(C(85, 60, 12));
        draw_diamond(x, y, 3.4f);
        rdpq_set_prim_color(C(255, 248, 190));
        draw_diamond(x, y, 1.4f);
        if (e->timer < 0.35f) {
            /* charge telegraph before the shot leaves */
            rdpq_set_prim_color(C(255, 205, 90));
            ring(x, y, 10.0f, 8, 0.0f, 1.4f);
        }
        break;
    }

    default:
        break;
    }
}

static void draw_player(void)
{
    if (g.dead) return;
    if (g.state == GS_GAMEOVER) return;
    if (g.invuln > 0 && ((int)(g.invuln * 20) & 1)) return;

    float x = sx(g.px), y = sy(g.py);
    float ax = g.aimx, ay = g.aimy;
    float l = sqrtf(ax * ax + ay * ay);
    if (l < 0.001f) { ax = 1; ay = 0; l = 1; }
    ax /= l; ay /= l;
    float px = -ay, py = ax;

    /* hull bump: a brief expanding ring marks a weapon re-spec */
    if (g.weapon_up > 0.0f) {
        float f = g.weapon_up > 1.0f ? 1.0f : g.weapon_up;
        float rr = 10.0f + (1.0f - f) * 9.0f;
        color_t wc = g.weapon_tier == 2 ? C(255, 225, 125) : C(120, 235, 255);
        rdpq_set_prim_color(scale_color(wc, 0.30f));
        ring(x, y, rr, 12, 0.0f, 2.2f);
        rdpq_set_prim_color(wc);
        ring(x, y, rr, 12, 0.0f, 0.8f);
    }

    /* the claw: two swept triangles plus a bright core */
    float nose_x = x + ax * 7.0f, nose_y = y + ay * 7.0f;
    float bl_x = x - ax * 6.0f + px * 6.0f, bl_y = y - ay * 6.0f + py * 6.0f;
    float br_x = x - ax * 6.0f - px * 6.0f, br_y = y - ay * 6.0f - py * 6.0f;
    float tail_x = x - ax * 3.5f, tail_y = y - ay * 3.5f;

    /* wide dim copy of the hull reads as a neon halo */
    const float gs = 1.9f;
    rdpq_set_prim_color(C(26, 120, 210));
    tri(x + (nose_x - x) * gs, y + (nose_y - y) * gs,
        x + (bl_x - x) * gs, y + (bl_y - y) * gs,
        x + (tail_x - x) * gs, y + (tail_y - y) * gs);
    tri(x + (nose_x - x) * gs, y + (nose_y - y) * gs,
        x + (tail_x - x) * gs, y + (tail_y - y) * gs,
        x + (br_x - x) * gs, y + (br_y - y) * gs);

    rdpq_set_prim_color(COL_PLAYER);
    tri(nose_x, nose_y, bl_x, bl_y, tail_x, tail_y);
    tri(nose_x, nose_y, tail_x, tail_y, br_x, br_y);

    rdpq_set_prim_color(COL_PLAYER_C);
    draw_square(x, y, 1.8f);
    rdpq_set_prim_color(C(120, 240, 255));
    ngon(x, y, 1.0f, 6, 0.0f);

    /* engine trail, opposite the strafe direction */
    float mx = g.pvx, my = g.pvy;
    float ml = sqrtf(mx * mx + my * my);
    if (ml > 1.0f) {
        mx /= ml; my /= ml;
        rdpq_set_prim_color(C(22, 82, 150));
        line_thick(x - mx * 7.0f, y - my * 7.0f, x - mx * 16.0f, y - my * 16.0f, 5.2f);
        rdpq_set_prim_color(C(110, 220, 255));
        line_thick(x - mx * 7.0f, y - my * 7.0f, x - mx * 13.0f, y - my * 13.0f, 1.8f);
        float pulse = 1.0f + 0.28f * sinf((float)g.elapsed * 18.0f);
        rdpq_set_prim_color(C(230, 255, 255));
        ngon(x - mx * 5.0f, y - my * 5.0f, 1.6f * pulse, 6, 0.0f);
    }
}

static void draw_enemy_bullets(void)
{
    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) {
        enemy_bullet_t *b = &g.ebullets[i];
        if (!b->alive) continue;
        float x = sx(b->x), y = sy(b->y);
        if (x < -12 || y < -12 || x > SCREEN_W + 12 || y > SCREEN_H + 12) continue;

        rdpq_set_prim_color(C(110, 20, 10));
        ngon(x, y, 6.0f, 8, 0.0f);
        rdpq_set_prim_color(C(255, 90, 45));
        ngon(x, y, 3.1f, 6, b->life * 2.0f);
        rdpq_set_prim_color(C(255, 235, 185));
        ngon(x, y, 1.2f, 6, 0.0f);
    }
}

static void draw_bullets(void)
{
    for (int i = 0; i < MAX_BULLETS; i++) {
        bullet_t *b = &g.bullets[i];
        if (!b->alive) continue;
        float x = sx(b->x), y = sy(b->y);
        float l = sqrtf(b->vx * b->vx + b->vy * b->vy);
        if (l < 0.001f) continue;
        float dx = b->vx / l, dy = b->vy / l;

        if (g.alive_count < 28) {
            rdpq_set_prim_color(scale_color(COL_BULLET, 0.28f));
            line_thick(x - dx * 6.0f, y - dy * 6.0f, x + dx * 2.5f, y + dy * 2.5f, 4.4f);
        }
        rdpq_set_prim_color(COL_BULLET);
        line_thick(x - dx * 4.0f, y - dy * 4.0f, x + dx * 2.0f, y + dy * 2.0f, 1.4f);
    }
}

static void draw_particles(void)
{
    for (int i = 0; i < g.particle_cap; i++) {
        particle_t *p = &g.particles[i];
        if (!p->alive) continue;
        float t = p->life / p->maxlife;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        int r = (int)(p->r * t);
        int gg = (int)(p->g * t);
        int b = (int)(p->b * t);
        float s = p->size * (0.5f + t * 0.5f);
        fill_rect(scale_color(C(r, gg, b), 0.30f),
                  sx(p->x) - s * 0.9f, sy(p->y) - s * 0.9f, s * 1.8f, s * 1.8f);
        fill_rect(C(r, gg, b), sx(p->x) - s * 0.5f, sy(p->y) - s * 0.5f, s, s);
    }
}

/* -------------------------------------------------------------------- HUD */
static void draw_ship_icon(float x, float y, color_t c)
{
    fill_rect(c, x, y, 2, 8);
    fill_rect(c, x + 2, y - 1, 2, 4);
    fill_rect(c, x + 4, y - 2, 3, 5);
}

static const char *weapon_name(int tier)
{
    return tier == 2 ? "RAPID" : tier == 1 ? "SPREAD" : "TWIN";
}

static void draw_world_border(void)
{
    float t = (float)g.elapsed;
    float pulse = 0.88f + 0.12f * sinf(t * 2.2f);
    float x0 = sx(0), y0 = sy(0), x1 = sx(WORLD_W), y1 = sy(WORLD_H);
    color_t edge = C(35, 155, 255);

    for (int pass = 0; pass < 3; pass++) {
        float w = (pass == 0) ? 9.0f : (pass == 1 ? 3.8f : 1.5f);
        color_t c = (pass == 0) ? scale_color(edge, 0.18f)
                  : (pass == 1 ? scale_color(edge, 0.60f) : C(120, 225, 255));
        rdpq_set_prim_color(c);
        line_thick(x0, y0, x1, y0, w * pulse);
        line_thick(x0, y1, x1, y1, w * pulse);
        line_thick(x0, y0, x0, y1, w * pulse);
        line_thick(x1, y0, x1, y1, w * pulse);
    }

    /* corner caps read as the end of the instrument, not a UI frame */
    rdpq_set_prim_color(C(180, 245, 255));
    const float cs = 7.0f;
    line_thick(x0, y0, x0 + cs, y0, 2.2f);
    line_thick(x0, y0, x0, y0 + cs, 2.2f);
    line_thick(x1, y0, x1 - cs, y0, 2.2f);
    line_thick(x1, y0, x1, y0 + cs, 2.2f);
    line_thick(x0, y1, x0 + cs, y1, 2.2f);
    line_thick(x0, y1, x0, y1 - cs, 2.2f);
    line_thick(x1, y1, x1 - cs, y1, 2.2f);
    line_thick(x1, y1, x1, y1 - cs, 2.2f);
}

static void draw_hud(void)
{
    color_t frame = C(26, 110, 220);
    color_t tick = C(90, 200, 255);
    fill_rect(frame, 0, 0, SCREEN_W, 1);
    fill_rect(frame, 0, SCREEN_H - 1, SCREEN_W, 1);
    fill_rect(frame, 0, 0, 1, SCREEN_H);
    fill_rect(frame, SCREEN_W - 1, 0, 1, SCREEN_H);
    fill_rect(tick, 0, 0, 18, 2);
    fill_rect(tick, 0, 0, 2, 18);
    fill_rect(tick, SCREEN_W - 18, 0, 18, 2);
    fill_rect(tick, SCREEN_W - 2, 0, 2, 18);
    fill_rect(tick, 0, SCREEN_H - 2, 18, 2);
    fill_rect(tick, 0, SCREEN_H - 18, 2, 18);
    fill_rect(tick, SCREEN_W - 18, SCREEN_H - 2, 18, 2);
    fill_rect(tick, SCREEN_W - 2, SCREEN_H - 18, 2, 18);

    draw_text(8, 8, 1, COL_TEXT_DIM, "SCORE");
    draw_number(8, 18, 2, COL_TEXT, g.score);

    draw_text(8, 36, 1, COL_TEXT_DIM, "X");
    draw_number(16, 36, 1, COL_TEXT, g.mult);

    /* current gun, with a brief non-blocking flash when it changes */
    const char *gun = weapon_name(g.weapon_tier);
    if (g.weapon_up > 0) {
        color_t wc = g.weapon_tier == 2 ? C(255, 225, 125) : C(120, 235, 255);
        draw_text(8, 48, 1, wc, gun);
        if (((int)(g.weapon_up * 18.0f) & 1) == 0)
            draw_text(8 + text_w(gun, 1) + 7, 48, 1, C(255, 235, 150), "UP");
    } else {
        draw_text(8, 48, 1, COL_TEXT_DIM, gun);
    }

    /* lives */
    float lx = 8;
    for (int i = 0; i < g.lives && i < 9; i++) {
        draw_ship_icon(lx, SCREEN_H - 16, COL_PLAYER);
        lx += 10;
    }
    /* bombs */
    float bx = 8;
    for (int i = 0; i < g.bombs && i < 9; i++) {
        fill_rect(C(255, 210, 120), bx, SCREEN_H - 30, 6, 6);
        bx += 9;
    }

    /* wave call sign, top-right */
    if (g.wave > 0) {
        char wbuf[16];
        snprintf(wbuf, sizeof wbuf, "WAVE %d", g.wave);
        int w = text_w(wbuf, 1);
        draw_text(SCREEN_W - w - 8, 8, 1, COL_TEXT_DIM, wbuf);
        const char *theme = wave_theme_name(g.wave_theme);
        draw_text(SCREEN_W - text_w(theme, 1) - 8, 18, 1, C(255, 205, 90), theme);
    }
}

/* ---------------------------------------------------------------- title */
/* HSV -> RGB for the animated neon accents; h wraps at 1.0. */
static color_t hsv_color(float h, float s, float v)
{
    h -= floorf(h);
    float c = v * s;
    float hp = h * 6.0f;
    float x = c * (1.0f - fabsf(fmodf(hp, 2.0f) - 1.0f));
    float r = 0, g = 0, b = 0;

    switch ((int)hp) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }

    float m = v - c;
    return C((int)((r + m) * 255.0f + 0.5f),
             (int)((g + m) * 255.0f + 0.5f),
             (int)((b + m) * 255.0f + 0.5f));
}

/* Rainbow wordmark: every letter gets its own hue and a slow bob, with
 * complementary ghosts either side for a chromatic neon edge. */
static void draw_neon_logo(float y, const char *s, float t)
{
    const int scale = 4;
    int n = (int)strlen(s);
    float x = (SCREEN_W - text_w(s, scale)) * 0.5f;

    for (int i = 0; i < n; i++) {
        if (s[i] != ' ') {
            float bob = sinf(t * 2.4f + (float)i * 0.55f) * 2.0f;
            float hue = t * 0.13f + (float)i * 0.09f;
            color_t main = hsv_color(hue, 0.55f, 1.0f);
            color_t left = hsv_color(hue + 0.42f, 0.9f, 0.55f);
            color_t right = hsv_color(hue + 0.72f, 0.9f, 0.55f);

            draw_char(s[i], x - 2.0f, y + bob, scale, left);
            draw_char(s[i], x + 2.0f, y + bob, scale, right);
            draw_char(s[i], x, y + bob, scale, main);
        }
        x += 6 * scale;
    }
}

/* Signature line: each glyph bobs on its own phase so the name rolls left to
 * right like a stadium wave, tinted by a slow rainbow drift. */
static void draw_wave_text(float x, float y, int scale, const char *s, float t)
{
    for (int i = 0; s[i]; i++) {
        if (s[i] != ' ') {
            float off = sinf(t * 3.0f - (float)i * 0.55f) * 2.0f;
            float hue = t * 0.10f + (float)i * 0.045f;
            draw_char(s[i], x + 1.0f, y + off + 1.0f, scale,
                      hsv_color(hue + 0.45f, 0.85f, 0.32f));
            draw_char(s[i], x, y + off, scale, hsv_color(hue, 0.45f, 1.0f));
        }
        x += 6 * scale;
    }
}

/* Title screen: an RGB neon frame around a rainbow wordmark, with a hue-lit
 * selection bar. Everything is rectangles so it stays in fill mode. */
static void draw_title_screen(float t)
{
    static const char *items[3] = { "START GAME", "RANKING", "OPTIONS" };
    char buf[48];
    bool save_on = save_available();

    rdpq_set_mode_fill(C(0, 0, 0));

    /* Deep indigo wash over a faint lattice, so the panel still reads as the
     * inside of the Geo Grid instead of a flat black card. */
    for (int i = 0; i < 12; i++) {
        float f = (float)i / 11.0f;
        fill_rect(C(4 + (int)(5 * f), 3 + (int)(4 * f), 20 + (int)(30 * f)),
                  0, (float)i * 20.0f, SCREEN_W, 21);
    }
    for (int x = 0; x < SCREEN_W; x += 32) {
        fill_rect(C(9, 15, 42), (float)x, 0, 1, SCREEN_H);
    }
    for (int y = 0; y < SCREEN_H; y += 32) {
        fill_rect(C(9, 15, 42), 0, (float)y, SCREEN_W, 1);
    }

    /* A slow scanning band keeps the backdrop alive behind the text. */
    float scan = fmodf(t * 26.0f, (float)SCREEN_H);
    fill_rect(hsv_color(t * 0.08f, 0.85f, 0.20f), 0, scan, SCREEN_W, 2);

    /* --- RGB neon border ---------------------------------------------- */
    /* Three nested frames, a third of the wheel apart, cycling together. */
    for (int k = 0; k < 3; k++) {
        float val = (k == 0) ? 1.0f : (k == 1 ? 0.45f : 0.25f);
        color_t c = hsv_color(t * 0.11f + (float)k * 0.33f, 0.9f, val);
        float in = 1.0f + (float)k * 3.0f;
        float x0 = in, y0 = in;
        float x1 = SCREEN_W - in, y1 = SCREEN_H - in;
        fill_rect(c, x0, y0, x1 - x0, 2);
        fill_rect(c, x0, y1 - 2, x1 - x0, 2);
        fill_rect(c, x0, y0, 2, y1 - y0);
        fill_rect(c, x1 - 2, y0, 2, y1 - y0);
    }

    /* Corner brackets breathe in the complementary hue. */
    float pulse = 0.65f + 0.35f * sinf(t * 3.4f);
    color_t bracket = hsv_color(t * 0.11f + 0.5f, 0.85f, pulse);
    const float bin = 13.0f, blen = 18.0f;
    fill_rect(bracket, bin, bin, blen, 2);
    fill_rect(bracket, bin, bin, 2, blen);
    fill_rect(bracket, SCREEN_W - bin - blen, bin, blen, 2);
    fill_rect(bracket, SCREEN_W - bin - 2, bin, 2, blen);
    fill_rect(bracket, bin, SCREEN_H - bin - 2, blen, 2);
    fill_rect(bracket, bin, SCREEN_H - bin - blen, 2, blen);
    fill_rect(bracket, SCREEN_W - bin - blen, SCREEN_H - bin - 2, blen, 2);
    fill_rect(bracket, SCREEN_W - bin - 2, SCREEN_H - bin - blen, 2, blen);

    /* Light pulses chase each other around the frame. */
    float px = fmodf(t * 58.0f, (float)SCREEN_W);
    float py = fmodf(t * 41.0f, (float)SCREEN_H);
    color_t pc = hsv_color(t * 0.45f + 0.5f, 0.55f, 1.0f);
    fill_rect(pc, px, 1, 20, 2);
    fill_rect(pc, SCREEN_W - px - 20, SCREEN_H - 3, 20, 2);
    fill_rect(pc, 1, py, 2, 16);
    fill_rect(pc, SCREEN_W - 3, SCREEN_H - py - 16, 2, 16);

    /* --- wordmark and menu -------------------------------------------- */
    draw_neon_logo(48.0f, "GEO GRID", t);

    for (int i = 0; i < 16; i++) {
        color_t c = hsv_color(t * 0.13f + (float)i * (1.0f / 16.0f), 0.9f, 0.75f);
        fill_rect(c, 80.0f + (float)i * 10.0f, 86, 8, 2);
    }

    draw_text_centered(96, 1, C(150, 205, 255), "NINTENDO 64 PORT");
    draw_text_centered(112, 1, C(195, 230, 255), "STICK  MOVE");
    draw_text_centered(124, 1, C(165, 205, 255), "C + D-PAD  AIM / FIRE");
    draw_text_centered(136, 1, C(165, 205, 255), "A / Z / L / R  BOMB");
    draw_text_centered(150, 1, C(100, 140, 205), "A / START SELECT    Z OPTIONS");

    for (int i = 0; i < 3; i++) {
        float y = 164.0f + (float)i * 14.0f;
        if (i == g.title_index) {
            float w = text_w(items[i], 1);
            float x = (SCREEN_W - w) * 0.5f;
            color_t c = hsv_color(t * 0.16f + (float)i * 0.2f, 0.65f, 1.0f);
            fill_rect(C(16, 20, 58), x - 28, y - 4, w + 56, 15);
            fill_rect(c, x - 28, y - 4, w + 56, 1);
            fill_rect(c, x - 28, y + 10, w + 56, 1);
            draw_text_centered_glow(y, 1, c, items[i]);

            float slide = sinf(t * 6.0f) * 2.5f;
            draw_text(x - 16.0f + slide, y, 1, c, ">");
            draw_text(x + w + 10.0f - slide, y, 1, c, "<");
        } else {
            draw_text_centered(y, 1, C(120, 155, 210), items[i]);
        }
    }

    snprintf(buf, sizeof buf, "BEST %ld", g.best);
    draw_text_centered(208, 1, C(255, 220, 120), buf);

    snprintf(buf, sizeof buf, "%s  EXPANSION PAK %s",
             save_on ? "SAVE OK" : "NO SAVE", g_expanded ? "ON" : "OFF");
    draw_text_centered(222, 1, g_expanded ? COL_SAVE_OK : COL_TEXT_DIM, buf);

    /* creator signature, waving in the bottom-right corner */
    const char *credit = "buster2178";
    draw_wave_text(SCREEN_W - text_w(credit, 1) - 16.0f,
                   SCREEN_H - 27.0f, 1, credit, t);
}

/* ------------------------------------------------------------------ frame */
void draw_frame(void)
{
    float sh = g.shake * ((float)g_opts.shake / 100.0f);
    float t = (float)g.elapsed;
    cam_x = g.camx + (sh > 0 ? sinf(t * 91.0f) * sh * 0.5f : 0);
    cam_y = g.camy + (sh > 0 ? cosf(t * 77.0f) * sh * 0.5f : 0);

    if (g.state == GS_TITLE) {
        draw_title_screen(t);
        return;
    }

    draw_background(t);

    draw_grid();
    draw_world_border();

    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g.enemies[i].alive) draw_enemy(&g.enemies[i]);
    }
    draw_enemy_bullets();
    draw_bullets();
    draw_player();

    rdpq_set_mode_fill(C(0, 0, 0));
    draw_particles();
    draw_hud();

    if (g.flash > 0.12f && g_opts.flash > 0) {
        int f = g_opts.flash;
        fill_rect(C(240 * f / 100, 250 * f / 100, 255 * f / 100),
                  0, 0, SCREEN_W, SCREEN_H);
    }

    if (g.state == GS_PLAY && g.wave_banner > 0) {
        char wbuf[24];
        snprintf(wbuf, sizeof wbuf, "WAVE %d", g.wave);
        draw_text_centered_glow(54, 1, C(255, 215, 90), wbuf);
        draw_text_centered(70, 1, C(180, 210, 255), wave_theme_name(g.wave_theme));
    }

    if (g.state == GS_PAUSE) {
        fill_rect(C(0, 0, 0), 0, 96, SCREEN_W, 56);
        draw_text_centered_glow(104, 2, COL_PLAYER, "PAUSED");
        draw_text_centered(128, 1, COL_TEXT_DIM, "PRESS START");
        draw_text_centered(140, 1, COL_TEXT, "Z OPTIONS");
    } else if (g.state == GS_GAMEOVER) {
        char buf[40];
        fill_rect(C(0, 0, 0), 0, 62, SCREEN_W, 126);
        draw_text_centered_glow(68, 3, C(255, 90, 140), "GAME OVER");
        draw_text_centered(100, 2, COL_TEXT, "SCORE");
        float w = text_w("0000000", 2);
        draw_number((SCREEN_W - w) * 0.5f, 116, 2, COL_PLAYER, g.score);

        color_t rc = COL_TEXT_DIM;
        if (g.demo) {
            snprintf(buf, sizeof buf, "DEMO RUN - NOT SAVED");
        } else if (g.rank_pos == 1) {
            snprintf(buf, sizeof buf, "NEW BEST");
            rc = C(255, 215, 90);
        } else if (g.rank_pos > 0) {
            snprintf(buf, sizeof buf,
                     save_available() ? "RANK %d OF %d - SAVED" : "RANK %d OF %d - NO SAVE",
                     g.rank_pos, GW_SAVE_RANKS);
            rc = COL_TEXT;
        } else {
            snprintf(buf, sizeof buf, "NOT IN TOP %d", GW_SAVE_RANKS);
        }
        draw_text_centered(142, 1, rc, buf);
        draw_text_centered(158, 1, COL_TEXT_DIM, "PRESS START FOR TITLE");
        snprintf(buf, sizeof buf, "BEST %ld", g.best);
        draw_text_centered(174, 1, COL_TEXT_DIM, buf);
    } else if (g.state == GS_OPTIONS) {
        static const char *names[6] = {
            "INVERT Y", "DEADZONE", "SHAKE", "FLASH", "MUSIC VOL", "SFX VOL"
        };

        fill_rect(C(0, 0, 0), 0, 0, SCREEN_W, SCREEN_H);
        draw_text_centered_glow(38, 2, COL_PLAYER, "OPTIONS");

        for (int i = 0; i < 6; i++) {
            float y = 70.0f + (float)i * 18.0f;
            color_t c = (i == g.menu_index) ? COL_PLAYER : COL_TEXT;
            char val[8];

            if (i == 0) snprintf(val, sizeof val, "%s", g_opts.invert_y ? "ON" : "OFF");
            else if (i == 1) snprintf(val, sizeof val, "%d%%", g_opts.deadzone);
            else if (i == 2) snprintf(val, sizeof val, "%d%%", g_opts.shake);
            else if (i == 3) snprintf(val, sizeof val, "%d%%", g_opts.flash);
            else if (i == 4) snprintf(val, sizeof val, "%d%%", g_opts.music_volume);
            else snprintf(val, sizeof val, "%d%%", g_opts.sfx_volume);

            if (i == g.menu_index) draw_text(40, y, 1, COL_PLAYER, ">");
            draw_text(56, y, 1, c, names[i]);
            draw_text(196, y, 1, c, val);
        }

        draw_text_centered(182, 1, COL_TEXT_DIM, "UP/DOWN SELECT   LEFT/RIGHT CHANGE");
        draw_text_centered(196, 1, COL_TEXT_DIM, "A TOGGLE   B BACK");
        draw_text_centered(224, 1, g_expanded ? COL_SAVE_OK : COL_TEXT_DIM,
                           g_expanded ? "8MB EXPANSION PAK" : "4MB BASE MEMORY");
    } else if (g.state == GS_RANKING) {
        fill_rect(C(0, 0, 0), 0, 0, SCREEN_W, SCREEN_H);
        draw_text_centered_glow(26, 2, COL_PLAYER, "RANKING");
        draw_text_centered(52, 1, COL_TEXT_DIM, "TOP FIVE RUNS");
        draw_text(64, 74, 1, COL_TEXT_DIM, "RANK");
        draw_text(196, 74, 1, COL_TEXT_DIM, "SCORE");

        for (int i = 0; i < GW_SAVE_RANKS; i++) {
            float y = 90.0f + (float)i * 18.0f;
            bool filled = g.rank[i] > 0;
            color_t c = !filled ? COL_TEXT_DIM
                      : (i == 0 ? C(255, 215, 90) : COL_TEXT);
            char buf[24];
            draw_number(64, y, 1, c, i + 1);
            if (filled) snprintf(buf, sizeof buf, "%ld", g.rank[i]);
            else snprintf(buf, sizeof buf, "--");
            draw_text(264 - text_w(buf, 1), y, 1, c, buf);
        }

        draw_text_centered(196, 1, COL_TEXT_DIM, "SAVED WHEN A RUN ENDS");
        draw_text_centered(214, 1, COL_TEXT, "A / B / START  BACK");
    } else if (g.state == GS_DEMO) {
        draw_text_centered_glow(54, 1, C(255, 195, 90), "DEMO");
        draw_text_centered_glow(70, 1, C(180, 220, 255), "PRESS START TO EXIT");
    }
}
