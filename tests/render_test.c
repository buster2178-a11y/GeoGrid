/* Host-side render check for draw.c.
 *
 * Implements the RDP calls as a recording software rasterizer, sets up a
 * representative game frame (ship, every enemy archetype, bullets, particles,
 * grid waves, HUD) and writes it out as a PPM so the layout can be inspected
 * without an emulator screenshot.
 */
#include "gw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "libdragon.h"

const rdpq_trifmt_t TRIFMT_FILL = { 1, -1, -1 };

void draw_frame(void);

/* Save indicator state used by the title-screen renders below. */
static int mock_save_ok = 1;
bool save_available(void) { return mock_save_ok != 0; }

/* --------------------------------------------------------------- capture */
typedef struct { float x[3], y[3]; color_t c; } rec_tri_t;
typedef struct { int x0, y0, x1, y1; color_t c; } rec_rect_t;

#define MAX_TRI 20000
#define MAX_RECT 8000

static int n_tri;
static int n_rect;

static color_t current = { 0, 0, 0, 0 };
static int fill_mode = 0;

static void raster_tri(const rec_tri_t *t);
static void raster_rect(int x0, int y0, int x1, int y1, color_t c);

void rdpq_set_mode_standard(void) { fill_mode = 0; }
void rdpq_mode_combiner(int comb) { (void)comb; }
void rdpq_set_prim_color(color_t c) { current = c; }
void rdpq_set_mode_fill(color_t c) { fill_mode = 1; current = c; }
void rdpq_set_fill_color(color_t c) { current = c; }

/* Rasterize in submission order so fill-mode overlays hide earlier geometry
 * exactly as they do on the RDP. */
void rdpq_triangle(const rdpq_trifmt_t *fmt, const float *v1, const float *v2, const float *v3)
{
    (void)fmt;
    if (n_tri >= MAX_TRI) return;
    n_tri++;
    rec_tri_t t;
    t.x[0] = v1[0]; t.y[0] = v1[1];
    t.x[1] = v2[0]; t.y[1] = v2[1];
    t.x[2] = v3[0]; t.y[2] = v3[1];
    t.c = current;
    raster_tri(&t);
}

void rdpq_fill_rectangle(int x0, int y0, int x1, int y1)
{
    if (n_rect >= MAX_RECT) return;
    n_rect++;
    raster_rect(x0, y0, x1, y1, current);
}

/* ------------------------------------------------------------ rasterizer */
#define W SCREEN_W
#define H SCREEN_H
static unsigned char fb[H][W][3];

static void put(int x, int y, color_t c)
{
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    fb[y][x][0] = c.r;
    fb[y][x][1] = c.g;
    fb[y][x][2] = c.b;
}

static void fill_tri(rec_tri_t *t)
{
    float minx = t->x[0], maxx = t->x[0], miny = t->y[0], maxy = t->y[0];
    for (int i = 1; i < 3; i++) {
        if (t->x[i] < minx) minx = t->x[i];
        if (t->x[i] > maxx) maxx = t->x[i];
        if (t->y[i] < miny) miny = t->y[i];
        if (t->y[i] > maxy) maxy = t->y[i];
    }
    int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx);
    int y0 = (int)floorf(miny), y1 = (int)ceilf(maxy);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W - 1) x1 = W - 1;
    if (y1 > H - 1) y1 = H - 1;

    float ax = t->x[0], ay = t->y[0];
    float bx = t->x[1], by = t->y[1];
    float cx = t->x[2], cy = t->y[2];
    float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (fabsf(area) < 0.0001f) return;
    float sign = area > 0 ? 1.0f : -1.0f;

    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float w0 = ((bx - ax) * (py - ay) - (by - ay) * (px - ax)) * sign;
            float w1 = ((cx - bx) * (py - by) - (cy - by) * (px - bx)) * sign;
            float w2 = ((ax - cx) * (py - cy) - (ay - cy) * (px - cx)) * sign;
            if (w0 >= 0 && w1 >= 0 && w2 >= 0) put(x, y, t->c);
        }
    }
}

static void raster_tri(const rec_tri_t *t)
{
    rec_tri_t copy = *t;
    fill_tri(&copy);
}

static void raster_rect(int x0, int y0, int x1, int y1, color_t c)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            put(x, y, c);
}

/* ------------------------------------------------------------ game frame */
static enemy_t *mk(etype_t type, float x, float y)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (g.enemies[i].alive) continue;
        enemy_t *e = &g.enemies[i];
        memset(e, 0, sizeof(*e));
        e->alive = true;
        e->type = type;
        e->x = x;
        e->y = y;
        e->radius = 6;
        e->angle = 0.6f;
        e->hp = 1;
        return e;
    }
    return NULL;
}

static void clear_frame(void)
{
    n_tri = 0;
    n_rect = 0;
    memset(fb, 0, sizeof(fb));
}

static int write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 0; }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(fb, 1, sizeof(fb), f);
    fclose(f);
    return 1;
}

int main(void)
{
    game_set_memory(true);   /* render the Expanded Pak status + 1,200 pool */
    game_init();
    if (g.particle_cap != MAX_PARTICLES) {
        printf("expanded pool missing: cap %d\n", g.particle_cap);
        return 1;
    }
    options_defaults();
    g.state = 1;
    g.score = 1284600;
    g.best = 9120750;
    g.mult = 7;
    g.lives = 3;
    g.bombs = 3;
    g.weapon_tier = 2;
    g.weapon_up = 1.0f;   /* show the upgrade flash */
    g.px = 200;
    g.py = 150;
    g.aimx = 0.94f;
    g.aimy = -0.34f;
    g.pvx = -60;
    g.pvy = 20;
    g.alive_count = 24;
    g.wave = 3;
    g.wave_theme = WAVE_BARRAGE;
    g.wave_banner = 2.0f;
    g.camx = -CAMERA_OVERSCAN;   /* arena walls sit inside the viewport */
    g.camy = -CAMERA_OVERSCAN;

    /* live rounds */
    for (int i = 0; i < 6; i++) {
        g.bullets[i].alive = true;
        g.bullets[i].x = 215 + (float)i * 9;
        g.bullets[i].y = 140 - (float)i * 3;
        g.bullets[i].vx = 280;
        g.bullets[i].vy = -100;
    }

    /* one of every archetype, spread across the visible arena */
    mk(E_WANDER, 100, 80);
    mk(E_GRUNT, 130, 190);
    mk(E_WEAVER, 290, 70);
    mk(E_SPINNER, 260, 130);
    mk(E_TINY, 280, 155);
    mk(E_WELL, 90, 220)->armed = true;
    mk(E_PROTON, 160, 60);
    mk(E_REPULSOR, 300, 200);
    mk(E_SHOOTER, 250, 95);
    enemy_t *snake = mk(E_SNAKE, 240, 210);
    if (snake) {
        snake->trail_n = MAX_TRAIL;
        for (int i = 0; i < MAX_TRAIL; i++) {
            snake->trail_x[i] = 240 - (float)i * 9;
            snake->trail_y[i] = 210 - (float)i * 3;
        }
    }

    /* particles + grid waves so the effects are visible */
    for (int i = 0; i < 60; i++) {
        g.particles[i].alive = true;
        g.particles[i].x = 200 + cosf((float)i) * 40;
        g.particles[i].y = 150 + sinf((float)i) * 40;
        g.particles[i].maxlife = 0.5f;
        g.particles[i].life = 0.3f + (float)(i % 10) * 0.02f;
        g.particles[i].size = 2.0f;
        g.particles[i].r = 255;
        g.particles[i].g = 140;
        g.particles[i].b = 60;
    }
    g.impulses[0].x = 200; g.impulses[0].y = 150;
    g.impulses[0].amp = 10; g.impulses[0].radius = 90;
    g.impulses[0].age = 0.02f; g.impulses[0].life = 0.5f;
    g.impulses[1].x = 90; g.impulses[1].y = 220;
    g.impulses[1].amp = 16; g.impulses[1].radius = 55;
    g.impulses[1].age = 0.01f; g.impulses[1].life = 0.5f;

    /* hostile fire: red orbs, deliberately unlike the player's white dashes */
    for (int i = 0; i < 3; i++) {
        g.ebullets[i].alive = true;
        g.ebullets[i].x = 238 + (float)i * 18;
        g.ebullets[i].y = 118 + (float)i * 14;
        g.ebullets[i].vx = -95;
        g.ebullets[i].vy = 40;
        g.ebullets[i].life = 4.0f;
        g.ebullets[i].radius = 2.6f;
    }

    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame.ppm")) return 1;
    printf("frame: %d triangles, %d rects -> build/frame.ppm\n", n_tri, n_rect);

    /* Bottom-camera frame: keep the lattice inside the bottom wall. */
    g.camy = WORLD_H - SCREEN_H + CAMERA_OVERSCAN;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_bottom.ppm")) return 1;
    printf("bottom boundary -> build/frame_bottom.ppm\n");

    /* Death shockwave frame. */
    g.camx = -CAMERA_OVERSCAN;
    g.camy = -CAMERA_OVERSCAN;
    g.dead = true;
    g.respawn_timer = 0.8f;
    g.px = 200; g.py = 150;
    g.impulses[0].x = g.px; g.impulses[0].y = g.py;
    g.impulses[0].amp = 40; g.impulses[0].radius = 170;
    g.impulses[0].age = 0.45f; g.impulses[0].life = 0.8f;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_death.ppm")) return 1;
    printf("death shockwave -> build/frame_death.ppm\n");
    g.dead = false;

    /* Demos and the game-over screen are separate top-level states. */
    g.state = GS_DEMO;
    g.demo = true;
    g.wave = 3;
    g.wave_theme = WAVE_BARRAGE;
    g.wave_banner = 2.0f;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_demo.ppm")) return 1;
    printf("demo mode -> build/frame_demo.ppm\n");
    g.demo = false;

    g.state = GS_GAMEOVER;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_gameover.ppm")) return 1;
    printf("game over -> build/frame_gameover.ppm\n");

    /* Title screen with the save indicator in both states. */
    g.state = GS_TITLE;
    g.score = 0;
    g.mult = 1;
    g.lives = 3;
    g.alive_count = 0;
    g.weapon_tier = 0;
    g.weapon_up = 0;
    g.wave = 0;
    g.wave_banner = 0;

    mock_save_ok = 1;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_title_save.ppm")) return 1;

    mock_save_ok = 0;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_title_nosave.ppm")) return 1;

    printf("title: save/no-save states -> build/frame_title_*.ppm\n");

    /* Pause overlay with its options hint. */
    g.state = 2;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_pause.ppm")) return 1;
    printf("pause -> build/frame_pause.ppm\n");

    /* Options screen with the flash row selected. */
    g.state = 4;
    g.menu_index = 3;
    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_options.ppm")) return 1;
    printf("options -> build/frame_options.ppm\n");

    /* Edge-entry telegraph at three stages: dim/early, mid, bright/late. */
    g.state = GS_PLAY;
    g.dead = false;
    g.wave = 0;
    g.wave_banner = 0.0f;
    g.score = 0;
    g.mult = 1;
    g.weapon_tier = 0;
    g.weapon_up = 0.0f;
    g.flash = 0.0f;
    g.shake = 0.0f;
    g.px = 200.0f;
    g.py = 150.0f;
    g.pvx = 0.0f;
    g.pvy = 0.0f;
    g.aimx = 1.0f;
    g.aimy = 0.0f;
    g.camx = -CAMERA_OVERSCAN;
    g.camy = -CAMERA_OVERSCAN;
    g.elapsed = 1.0f;

    memset(g.enemies, 0, sizeof(g.enemies));
    memset(g.bullets, 0, sizeof(g.bullets));
    memset(g.ebullets, 0, sizeof(g.ebullets));
    for (int i = 0; i < g.particle_cap; i++) g.particles[i].alive = false;
    for (int i = 0; i < MAX_IMPULSES; i++) g.impulses[i].age = 0.0f;

    g.alive_count = 3;
    enemy_t *t0 = mk(E_GRUNT, 24, 110);
    enemy_t *t1 = mk(E_SHOOTER, 24, 150);
    enemy_t *t2 = mk(E_SNAKE, 24, 190);
    if (t0) t0->spawn_timer = SPAWN_TELEGRAPH * 0.9f;
    if (t1) t1->spawn_timer = SPAWN_TELEGRAPH * 0.5f;
    if (t2) t2->spawn_timer = SPAWN_TELEGRAPH * 0.1f;

    clear_frame();
    draw_frame();
    if (!write_ppm("build/frame_telegraph.ppm")) return 1;
    printf("spawn telegraph -> build/frame_telegraph.ppm\n");

    return 0;
}
