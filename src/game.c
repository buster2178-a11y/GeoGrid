/* Geo Grid (N64) - simulation.
 *
 * Implements the design document's Evolved mode: kill-chain multiplier,
 * weapon ladder, lives/bombs economy, spawn director with telegraphs and
 * the eight enemy archetypes. Rendered by draw.c.
 */
#include "gw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

game_t g;
options_t g_opts;
bool g_expanded;

#define BASE_PARTICLES 400
static int particle_budget = BASE_PARTICLES;

void game_set_memory(bool expanded)
{
    g_expanded = expanded;
    particle_budget = expanded ? MAX_PARTICLES : BASE_PARTICLES;
}

void sfx_push(int type, int arg)
{
    uint8_t next = (uint8_t)((g.sfx_head + 1) % SFX_QUEUE_LEN);
    if (next == g.sfx_tail) return;   /* queue full: drop, never stall the sim */
    g.sfx_q[g.sfx_head].type = (uint8_t)type;
    g.sfx_q[g.sfx_head].arg = (uint8_t)arg;
    g.sfx_head = next;
}

void options_defaults(void)
{
    g_opts.invert_y = false;
    g_opts.deadzone = 12;
    g_opts.shake = 100;
    g_opts.flash = 100;
    g_opts.music_volume = 100;
    g_opts.sfx_volume = 100;
}

static int iclamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* One adjustment step of the options screen (row 0 toggles). */
void options_adjust(int row, int delta)
{
    if (delta == 0) return;
    switch (row) {
    case 0: g_opts.invert_y = !g_opts.invert_y; break;
    case 1: g_opts.deadzone = iclamp(g_opts.deadzone + delta * 2, 0, 30); break;
    case 2: g_opts.shake = iclamp(g_opts.shake + delta * 5, 0, 100); break;
    case 3: g_opts.flash = iclamp(g_opts.flash + delta * 5, 0, 100); break;
    case 4: g_opts.music_volume = iclamp(g_opts.music_volume + delta * 5, 0, 100); break;
    case 5: g_opts.sfx_volume = iclamp(g_opts.sfx_volume + delta * 5, 0, 100); break;
    default: break;
    }
}

/* ------------------------------------------------------------------ rng */
static uint32_t rng_state = 0x9E3779B9u;

static uint32_t rnd(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return rng_state = x;
}

static float rndf(void) { return (float)(rnd() >> 8) * (1.0f / 16777216.0f); }
static float rndr(float a, float b) { return a + (b - a) * rndf(); }

static float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float len2(float x, float y) { return sqrtf(x * x + y * y); }

/* ------------------------------------------------------- small helpers */
static void add_impulse(float x, float y, float amp, float radius, float life)
{
    impulse_t *best = NULL;
    for (int i = 0; i < MAX_IMPULSES; i++) {
        if (!g.impulses[i].age || g.impulses[i].age >= g.impulses[i].life) {
            best = &g.impulses[i];
            break;
        }
    }
    if (!best) best = &g.impulses[0];
    best->x = x;
    best->y = y;
    best->amp = amp;
    best->radius = radius;
    best->age = 0.0001f;
    best->life = life;
}

static void burst(float x, float y, uint8_t r, uint8_t gg, uint8_t b, int count, float speed)
{
    for (int i = 0; i < count; i++) {
        for (int p = 0; p < g.particle_cap; p++) {
            if (g.particles[p].alive) continue;
            float a = rndf() * 6.2831853f;
            float s = speed * rndr(0.35f, 1.0f);
            g.particles[p].alive = true;
            g.particles[p].x = x;
            g.particles[p].y = y;
            g.particles[p].vx = cosf(a) * s;
            g.particles[p].vy = sinf(a) * s;
            g.particles[p].maxlife = rndr(0.18f, 0.45f);
            g.particles[p].life = g.particles[p].maxlife;
            g.particles[p].size = rndr(1.0f, 2.4f);
            g.particles[p].r = r;
            g.particles[p].g = gg;
            g.particles[p].b = b;
            break;
        }
    }
}

static enemy_t *enemy_alloc(void)
{
    int alive = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) if (g.enemies[i].alive) alive++;
    if (alive >= HARD_CAP) return NULL;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        if (!g.enemies[i].alive) {
            memset(&g.enemies[i], 0, sizeof(enemy_t));
            g.enemies[i].alive = true;
            g.enemies[i].hp = 1;
            return &g.enemies[i];
        }
    }
    return NULL;
}

static void bullet_spawn(float x, float y, float dirx, float diry, float life)
{
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (g.bullets[i].alive) continue;
        g.bullets[i].alive = true;
        g.bullets[i].x = x;
        g.bullets[i].y = y;
        g.bullets[i].vx = dirx * BULLET_SPEED;
        g.bullets[i].vy = diry * BULLET_SPEED;
        g.bullets[i].life = life;
        g.bullets[i].radius = 1.6f;
        return;
    }
}

static void enemy_bullet_spawn(float x, float y, float dirx, float diry)
{
    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) {
        if (g.ebullets[i].alive) continue;
        g.ebullets[i].alive = true;
        g.ebullets[i].x = x;
        g.ebullets[i].y = y;
        g.ebullets[i].vx = dirx * 95.0f;
        g.ebullets[i].vy = diry * 95.0f;
        g.ebullets[i].life = 4.0f;
        g.ebullets[i].radius = 2.6f;
        return;
    }
}

/* ------------------------------------------------------------- economy */
static const int MULT_KILLS[9] = { 25, 75, 175, 350, 600, 925, 1350, 1800, 2000 };

static void update_multiplier(void)
{
    int m = 1;
    for (int i = 0; i < 9; i++)
        if (g.kills >= MULT_KILLS[i]) m = i + 2;
    if (m != g.mult) sfx_push(SFX_MULT, m);
    g.mult = m;
}

static void update_weapon(void)
{
    int steps = (int)((g.score - g.weapon_base) / 10000);
    if (steps < 0) steps = 0;
    int tier = (steps == 0) ? 0 : ((steps & 1) ? 1 : 2);
    if (tier == g.weapon_tier) return;
    g.weapon_tier = tier;
    if (tier == 0) return;
    g.weapon_up = 1.0f;
    sfx_push(SFX_UPGRADE, tier);
}

static void check_thresholds(void)
{
    while (g.score >= g.next_life) {
        if (g.lives < 9) { g.lives++; sfx_push(SFX_EXTRA, 0); }
        g.next_life += 75000;
    }
    while (g.score >= g.next_bomb) {
        if (g.bombs < 9) { g.bombs++; sfx_push(SFX_EXTRA, 1); }
        g.next_bomb += 100000;
    }
    update_weapon();
}

/* ------------------------------------------------------------- spawning */
static void set_enemy_common(enemy_t *e, etype_t type, float x, float y)
{
    e->type = type;
    e->x = x;
    e->y = y;
    e->vx = e->vy = 0;
    e->timer = rndr(0.2f, 1.0f);
    e->angle = rndf() * 6.2831853f;

    switch (type) {
    case E_WANDER:   e->speed = 30.0f;  e->radius = 5.0f;  break;
    case E_GRUNT:    e->speed = 55.0f;  e->radius = 5.0f;  break;
    case E_WEAVER:   e->speed = 70.0f;  e->radius = 6.0f;  break;
    case E_SPINNER:  e->speed = 85.0f;  e->radius = 6.0f;  break;
    case E_TINY:     e->speed = 75.0f;  e->radius = 3.5f;  break;
    case E_WELL:     e->speed = 12.0f;  e->radius = 8.0f;  break;
    case E_PROTON:   e->speed = 180.0f; e->radius = 3.0f;  break;
    case E_SNAKE:    e->speed = 95.0f;  e->radius = 5.0f;  break;
    case E_REPULSOR: e->speed = 90.0f;  e->radius = 7.0f;  break;
    case E_SHOOTER:  e->speed = 42.0f;  e->radius = 6.0f;  break;
    default: break;
    }
}

static void edge_point(float *out_x, float *out_y);

static bool spawn_too_close(float x, float y)
{
    float dx = x - g.px;
    float dy = y - g.py;
    return dx * dx + dy * dy < SPAWN_SAFE_DIST * SPAWN_SAFE_DIST;
}

/* Guaranteed-safe fallback: the farthest corner is always well outside the
 * 4 su bubble, even when the ship is pressed into a corner. */
static void farthest_corner(float *x, float *y)
{
    static const float cx[4] = { 8.0f, WORLD_W - 8.0f, 8.0f, WORLD_W - 8.0f };
    static const float cy[4] = { 8.0f, 8.0f, WORLD_H - 8.0f, WORLD_H - 8.0f };
    int best = 0;
    float best_d = -1.0f;
    for (int i = 0; i < 4; i++) {
        float dx = cx[i] - g.px;
        float dy = cy[i] - g.py;
        float d = dx * dx + dy * dy;
        if (d > best_d) { best_d = d; best = i; }
    }
    *x = cx[best];
    *y = cy[best];
}

static void spawn_at(etype_t type, float x, float y)
{
    /* Keep the firing line readable: at most four Sentinels alive. */
    if (type == E_SHOOTER) {
        int shooters = 0;
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (g.enemies[i].alive && g.enemies[i].type == E_SHOOTER) shooters++;
        }
        if (shooters >= 4) type = E_WEAVER;
    }

    x = clampf(x, 8.0f, WORLD_W - 8.0f);
    y = clampf(y, 8.0f, WORLD_H - 8.0f);

    /* Every director spawn funnels through here. If a caller hands us a point
     * inside the ship's 4 su bubble, move it to a safe edge point instead. */
    if (spawn_too_close(x, y)) {
        edge_point(&x, &y);
        x = clampf(x, 8.0f, WORLD_W - 8.0f);
        y = clampf(y, 8.0f, WORLD_H - 8.0f);
        if (spawn_too_close(x, y)) farthest_corner(&x, &y);
    }

    enemy_t *e = enemy_alloc();
    if (!e) return;
    set_enemy_common(e, type, x, y);
    e->spawn_timer = SPAWN_TELEGRAPH;

    if (type == E_WANDER) {
        float a = rndf() * 6.2831853f;
        e->vx = cosf(a) * e->speed;
        e->vy = sinf(a) * e->speed;
    }
    if (type == E_PROTON) {
        float a = rndf() * 6.2831853f;
        e->vx = cosf(a) * e->speed;
        e->vy = sinf(a) * e->speed;
    }
    if (type == E_SNAKE) {
        e->trail_n = 0;
        e->trail_timer = 0;
        for (int i = 0; i < MAX_TRAIL; i++) {
            e->trail_x[i] = x;
            e->trail_y[i] = y;
        }
    }
    if (type == E_TINY) e->aux = rndf() * 6.2831853f;
    if (type == E_SPINNER) e->aux = rndf() * 6.2831853f;
    if (type == E_SHOOTER) {
        e->timer = rndr(1.4f, 2.4f);
        e->aux = (rnd() & 1) ? 1.0f : -1.0f;   /* strafe direction */
    }
}

/* Random point on the arena border, never within the safe radius. */
static void edge_point(float *out_x, float *out_y)
{
    float bestx = 0, besty = 0, bestd = -1;
    for (int tries = 0; tries < 10; tries++) {
        float x, y;
        int side = (int)(rnd() & 3);
        if (side == 0) { x = rndr(8, WORLD_W - 8); y = 8; }
        else if (side == 1) { x = rndr(8, WORLD_W - 8); y = WORLD_H - 8; }
        else if (side == 2) { x = 8; y = rndr(8, WORLD_H - 8); }
        else { x = WORLD_W - 8; y = rndr(8, WORLD_H - 8); }

        float d = len2(x - g.px, y - g.py);
        if (d > bestd) { bestd = d; bestx = x; besty = y; }
        if (d >= SPAWN_SAFE_DIST) { *out_x = x; *out_y = y; return; }
    }
    /* fall back to the farthest point we found */
    *out_x = bestx;
    *out_y = besty;
}

/* --------------------------------------------------------------- waves */
const char *wave_theme_name(int theme)
{
    static const char *names[WAVE_THEME_COUNT] = {
        "RUSH", "SWARM", "BARRAGE", "SERPENTS", "SIEGE", "MIXED"
    };
    if (theme < 0 || theme >= WAVE_THEME_COUNT) return "MIXED";
    return names[theme];
}

static void edge_spot(int side, float t, float *x, float *y)
{
    t = clampf(t, 0.0f, 1.0f);
    if (side == 0) { *x = t * WORLD_W; *y = 8.0f; }
    else if (side == 1) { *x = t * WORLD_W; *y = WORLD_H - 8.0f; }
    else if (side == 2) { *x = 8.0f; *y = t * WORLD_H; }
    else { *x = WORLD_W - 8.0f; *y = t * WORLD_H; }
}

/* Themed groups prefer their chosen wall, but a member that would land inside
 * the ship's bubble slides along that wall to the nearest safe point. */
static void edge_spot_safe(int side, float t, float *x, float *y)
{
    edge_spot(side, t, x, y);
    if (!spawn_too_close(*x, *y)) return;

    float best_cost = 2.0f;
    float best_x = *x, best_y = *y;
    for (int i = 0; i <= 24; i++) {
        float u = (float)i / 24.0f;
        float cx, cy;
        edge_spot(side, u, &cx, &cy);
        if (spawn_too_close(cx, cy)) continue;
        float cost = fabsf(u - t);
        if (cost < best_cost) {
            best_cost = cost;
            best_x = cx;
            best_y = cy;
        }
    }
    if (best_cost < 2.0f) {
        *x = best_x;
        *y = best_y;
        return;
    }

    edge_point(x, y);
    if (spawn_too_close(*x, *y)) farthest_corner(x, y);
}

static etype_t pick_wave_type(void)
{
    int wv = g.wave;
    int wander = 0, grunt = 0, weaver = 0, spinner = 0;
    int snake = 0, well = 0, rep = 0, shooter = 0;

    switch (g.wave_theme) {
    case WAVE_RUSH:
        wander = 20; grunt = 70; weaver = (wv >= 2) ? 20 : 0;
        break;
    case WAVE_SWARM:
        wander = 25; grunt = 20; weaver = 25; spinner = (wv >= 3) ? 30 : 0;
        break;
    case WAVE_BARRAGE:
        shooter = 60; weaver = 25; grunt = 15;
        break;
    case WAVE_SERPENTS:
        snake = 55; grunt = 25; weaver = 20;
        break;
    case WAVE_SIEGE:
        shooter = 25; well = 20; rep = (wv >= 5) ? 30 : 0; grunt = 25;
        break;
    default:
        wander = 10; grunt = 25; weaver = 20;
        spinner = (wv >= 3) ? 18 : 0;
        snake = (wv >= 4) ? 12 : 0;
        well = (wv >= 5) ? 8 : 0;
        rep = (wv >= 6) ? 10 : 0;
        shooter = (wv >= 3) ? 15 : 0;
        break;
    }

    /* Wave number gates the vocabulary: shooters arrive with wave 3. */
    if (wv < 3) { shooter = 0; spinner = 0; }
    if (wv < 4) snake = 0;
    if (wv < 5) well = 0;
    if (wv < 6) rep = 0;

    int total = wander + grunt + weaver + spinner + snake + well + rep + shooter;
    if (total <= 0) return E_GRUNT;

    int roll = (int)(rnd() % (uint32_t)total);
    if ((roll -= wander) < 0) return E_WANDER;
    if ((roll -= grunt) < 0) return E_GRUNT;
    if ((roll -= weaver) < 0) return E_WEAVER;
    if ((roll -= spinner) < 0) return E_SPINNER;
    if ((roll -= snake) < 0) return E_SNAKE;
    if ((roll -= well) < 0) return E_WELL;
    if ((roll -= rep) < 0) return E_REPULSOR;
    return E_SHOOTER;
}

static void spawn_wave_group(int n)
{
    int side = (int)(rnd() & 3);

    for (int i = 0; i < n; i++) {
        float x, y;
        float t = ((float)i + 0.5f) / (float)n + rndr(-0.04f, 0.04f);

        if (g.wave_theme == WAVE_BARRAGE && g.wave >= 3) {
            edge_spot_safe(side, t, &x, &y);
            spawn_at(E_SHOOTER, x, y);
        } else if (g.wave_theme == WAVE_SERPENTS && g.wave >= 4) {
            edge_spot_safe(side, t, &x, &y);
            spawn_at(E_SNAKE, x, y);
        } else {
            edge_point(&x, &y);
            spawn_at(pick_wave_type(), x, y);
        }
    }
}

static void wave_begin(void)
{
    g.wave++;
    int max_theme = 2;
    if (g.wave >= 3) max_theme = 3;
    if (g.wave >= 4) max_theme = 4;
    if (g.wave >= 5) max_theme = 5;
    if (g.wave >= 6) max_theme = WAVE_THEME_COUNT;
    g.wave_theme = (g.wave == 1) ? WAVE_RUSH : (int)(rnd() % (uint32_t)max_theme);

    g.wave_spawn_left = 10 + g.wave * 3;
    if (g.wave_spawn_left > 36) g.wave_spawn_left = 36;
    g.wave_timer = 20.0f;
    g.wave_banner = 2.4f;
    g.spawn_timer = 1.6f;

    /* the wave change is the breather: hostile fire clears */
    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) g.ebullets[i].alive = false;
}

static void spawn_director(float dt)
{
    if (g.wave <= 0) wave_begin();

    if (g.wave_banner > 0) g.wave_banner -= dt;
    g.wave_timer -= dt;

    if (g.wave_timer <= 0 || (g.wave_spawn_left <= 0 && g.alive_count <= 2)) {
        wave_begin();
        return;
    }
    if (g.wave_spawn_left <= 0) return;

    g.spawn_timer -= dt;
    if (g.spawn_timer > 0) return;
    if (g.alive_count >= HARD_CAP) {
        g.spawn_timer = 0.5f;
        return;
    }

    int n = 1 + (int)(rnd() % 2) + (g.wave >= 4 ? 1 : 0);
    if (n > g.wave_spawn_left) n = g.wave_spawn_left;
    spawn_wave_group(n);
    g.wave_spawn_left -= n;

    float diff = (float)(g.wave - 1) * 0.08f;
    if (diff > 0.75f) diff = 0.75f;
    g.spawn_timer = (1.9f - 1.1f * diff) * rndr(0.75f, 1.25f);
}

/* --------------------------------------------------------------- kills */
static long base_points(etype_t t)
{
    switch (t) {
    case E_WANDER: return 25;
    case E_GRUNT: return 50;
    case E_WEAVER: return 100;
    case E_SPINNER: return 100;
    case E_TINY: return 50;
    case E_WELL: return 150;
    case E_PROTON: return 50;
    case E_SNAKE: return 150;
    case E_REPULSOR: return 150;
    case E_SHOOTER: return 150;
    default: return 0;
    }
}

static void enemy_color_of(etype_t t, uint8_t *r, uint8_t *gg, uint8_t *b)
{
    switch (t) {
    case E_WANDER:   *r = 170; *gg = 90;  *b = 255; break;
    case E_GRUNT:    *r = 110; *gg = 200; *b = 255; break;
    case E_WEAVER:   *r = 80;  *gg = 230; *b = 120; break;
    case E_SPINNER:
    case E_TINY:     *r = 255; *gg = 90;  *b = 190; break;
    case E_WELL:     *r = 240; *gg = 50;  *b = 60;  break;
    case E_PROTON:   *r = 190; *gg = 225; *b = 255; break;
    case E_SNAKE:    *r = 255; *gg = 150; *b = 40;  break;
    case E_REPULSOR: *r = 255; *gg = 60;  *b = 90;  break;
    case E_SHOOTER:  *r = 255; *gg = 215; *b = 70;  break;
    default:         *r = 255; *gg = 255; *b = 255; break;
    }
}

static void kill_enemy(enemy_t *e, bool award);

static void well_explode(enemy_t *e)
{
    int payload = e->eaten > 12 ? 12 : e->eaten;
    long value = base_points(E_WELL) + 50L * e->eaten;
    if (g.mult < 1) g.mult = 1;
    g.score += value * g.mult;
    g.kills += 1 + e->eaten;

    for (int i = 0; i < payload; i++) {
        float a = 6.2831853f * (float)i / (float)(payload ? payload : 1);
        enemy_t *p = enemy_alloc();
        if (!p) break;
        set_enemy_common(p, E_PROTON, e->x, e->y);
        p->vx = cosf(a) * p->speed;
        p->vy = sinf(a) * p->speed;
    }
    burst(e->x, e->y, 255, 80, 80, 22, 150.0f);
    add_impulse(e->x, e->y, 24, 130, 0.6f);
    sfx_push(SFX_BOMB, 0);
    g.shake += 6.0f;
    e->alive = false;
    update_multiplier();
    check_thresholds();
}

static void kill_enemy(enemy_t *e, bool award)
{
    uint8_t r, gg, b;
    enemy_color_of(e->type, &r, &gg, &b);

    if (e->type == E_WELL) {
        if (e->armed) { well_explode(e); return; }
    }

    sfx_push(SFX_KILL, e->type);

    if (award) {
        long pts = base_points(e->type);
        if (g.mult < 1) g.mult = 1;
        g.score += pts * g.mult;
        g.kills++;
        update_multiplier();
        check_thresholds();
    }

    burst(e->x, e->y, r, gg, b, e->type == E_SNAKE ? 14 : 8,
          e->type == E_WELL ? 130.0f : 90.0f);
    add_impulse(e->x, e->y, 5.0f, 40.0f, 0.35f);

    if (e->type == E_SPINNER) {
        /* three children orbit their shared centroid while closing in */
        for (int i = 0; i < 3; i++) {
            enemy_t *t = enemy_alloc();
            if (!t) break;
            float a = e->aux + (6.2831853f * (float)i) / 3.0f;
            set_enemy_common(t, E_TINY, e->x + cosf(a) * 4.0f, e->y + sinf(a) * 4.0f);
            t->aux = a;
            t->timer = rndr(0.6f, 1.6f);
        }
    }

    e->alive = false;
}

/* ----------------------------------------------------------- behaviours */
static void steer_towards(enemy_t *e, float tx, float ty, float dt, float turn_rate)
{
    float dx = tx - e->x;
    float dy = ty - e->y;
    float d = len2(dx, dy);
    if (d < 0.0001f) return;
    dx /= d;
    dy /= d;

    float cur = atan2f(e->vy, e->vx);
    float want = atan2f(dy, dx);
    float diff = want - cur;
    while (diff > 3.14159265f) diff -= 6.2831853f;
    while (diff < -3.14159265f) diff += 6.2831853f;
    float maxstep = turn_rate * dt;
    if (diff > maxstep) diff = maxstep;
    if (diff < -maxstep) diff = -maxstep;

    float na = cur + diff;
    e->vx = cosf(na) * e->speed;
    e->vy = sinf(na) * e->speed;
    e->angle = na;
}

static void bounce_walls(enemy_t *e)
{
    if (e->x < e->radius) { e->x = e->radius; e->vx = fabsf(e->vx); }
    if (e->x > WORLD_W - e->radius) { e->x = WORLD_W - e->radius; e->vx = -fabsf(e->vx); }
    if (e->y < e->radius) { e->y = e->radius; e->vy = fabsf(e->vy); }
    if (e->y > WORLD_H - e->radius) { e->y = WORLD_H - e->radius; e->vy = -fabsf(e->vy); }
}

static void clamp_walls(enemy_t *e)
{
    if (e->x < e->radius) { e->x = e->radius; if (e->vx < 0) e->vx = -e->vx; }
    if (e->x > WORLD_W - e->radius) { e->x = WORLD_W - e->radius; if (e->vx > 0) e->vx = -e->vx; }
    if (e->y < e->radius) { e->y = e->radius; if (e->vy < 0) e->vy = -e->vy; }
    if (e->y > WORLD_H - e->radius) { e->y = WORLD_H - e->radius; if (e->vy > 0) e->vy = -e->vy; }
}

static void update_enemy(enemy_t *e, float dt)
{
    switch (e->type) {
    case E_WANDER:
        e->timer -= dt;
        if (e->timer <= 0) {
            float a = rndf() * 6.2831853f;
            e->vx = cosf(a) * e->speed;
            e->vy = sinf(a) * e->speed;
            e->timer = rndr(1.2f, 2.5f);
        }
        break;

    case E_GRUNT:
        steer_towards(e, g.px, g.py, dt, 220.0f * 0.0174533f * 10.0f);
        break;

    case E_WEAVER:
        steer_towards(e, g.px, g.py, dt, 200.0f * 0.0174533f * 10.0f);
        /* bullet-avoidance reflex */
        e->timer -= dt;
        if (e->timer <= 0) {
            for (int i = 0; i < MAX_BULLETS; i++) {
                if (!g.bullets[i].alive) continue;
                float bx = g.bullets[i].x - e->x;
                float by = g.bullets[i].y - e->y;
                if (bx * bx + by * by < 144.0f) { /* 1.2 su */
                    float l = len2(e->vx, e->vy);
                    if (l > 0.001f) {
                        float px = -e->vy / l, py = e->vx / l;
                        if (rndf() < 0.5f) { px = -px; py = -py; }
                        e->vx = px * e->speed;
                        e->vy = py * e->speed;
                        e->timer = 0.5f;
                    }
                    break;
                }
            }
        }
        break;

    case E_SPINNER:
        steer_towards(e, g.px, g.py, dt, 260.0f * 0.0174533f * 10.0f);
        break;

    case E_TINY: {
        /* tangential orbit plus a slow drift towards the ship */
        e->aux += 2.6f * dt;
        float tx = g.px - e->x;
        float ty = g.py - e->y;
        float d = len2(tx, ty);
        if (d > 0.001f) { tx /= d; ty /= d; }
        e->vx = cosf(e->aux) * e->speed * 0.75f + tx * e->speed * 0.55f;
        e->vy = sinf(e->aux) * e->speed * 0.75f + ty * e->speed * 0.55f;
        break;
    }

    case E_WELL:
        e->timer -= dt;
        if (e->timer <= 0) {
            float a = rndf() * 6.2831853f;
            e->vx = cosf(a) * e->speed;
            e->vy = sinf(a) * e->speed;
            e->timer = rndr(2.0f, 4.0f);
        }
        if (e->armed) {
            e->aux += dt;      /* armed age */
            if (e->aux > 1.6f) { well_explode(e); return; }
        }
        break;

    case E_PROTON:
        break;

    case E_SNAKE: {
        float dx = g.px - e->x;
        float dy = g.py - e->y;
        float d = len2(dx, dy);
        if (d > 0.001f) { dx /= d; dy /= d; }
        float wig = sinf(e->timer * 3.4f) * 0.85f;
        float cx = dx - dy * wig;
        float cy = dy + dx * wig;
        float cl = len2(cx, cy);
        if (cl > 0.001f) { cx /= cl; cy /= cl; }
        e->vx = cx * e->speed;
        e->vy = cy * e->speed;
        e->angle = atan2f(cy, cx);
        e->timer += dt;

        e->trail_timer += dt;
        if (e->trail_timer > 0.018f) {
            e->trail_timer = 0;
            for (int i = MAX_TRAIL - 1; i > 0; i--) {
                e->trail_x[i] = e->trail_x[i - 1];
                e->trail_y[i] = e->trail_y[i - 1];
            }
            if (e->trail_n < MAX_TRAIL) e->trail_n++;
            e->trail_x[0] = e->x;
            e->trail_y[0] = e->y;
        }
        break;
    }

    case E_REPULSOR:
        steer_towards(e, g.px, g.py, dt, 150.0f * 0.0174533f * 10.0f);
        break;

    case E_SHOOTER: {
        /* keeps a firing lane open: closes when far, backs off when crowded,
         * strafes while the gun cycles */
        float dx = g.px - e->x;
        float dy = g.py - e->y;
        float d = len2(dx, dy);
        if (d < 0.001f) { dx = 1; dy = 0; d = 1; }
        dx /= d; dy /= d;

        if (e->aux == 0) e->aux = (rnd() & 1) ? 1.0f : -1.0f;
        float sx = -dy * e->aux;
        float sy = dx * e->aux;
        float vx, vy;
        if (d > 150.0f) { vx = dx + sx * 0.35f; vy = dy + sy * 0.35f; }
        else if (d < 75.0f) { vx = -dx + sx * 0.65f; vy = -dy + sy * 0.65f; }
        else { vx = sx; vy = sy; }
        float vl = len2(vx, vy);
        if (vl > 0.001f) {
            e->vx = vx / vl * e->speed;
            e->vy = vy / vl * e->speed;
        }
        e->angle = atan2f(dy, dx);

        e->timer -= dt;
        if (e->timer <= 0 && d < 300.0f && !g.dead) {
            float spread = rndr(-0.05f, 0.05f);
            float ca = cosf(spread), sa = sinf(spread);
            float bx = dx * ca - dy * sa;
            float by = dx * sa + dy * ca;
            enemy_bullet_spawn(e->x + bx * 7.0f, e->y + by * 7.0f, bx, by);
            sfx_push(SFX_ESHOOT, 0);

            float cd = 2.2f - 0.06f * (float)g.wave;
            if (cd < 0.9f) cd = 0.9f;
            e->timer = cd + rndr(0.0f, 0.45f);
        }
        break;
    }

    default:
        break;
    }

    e->x += e->vx * dt;
    e->y += e->vy * dt;

    if (e->type == E_WANDER || e->type == E_PROTON) bounce_walls(e);
    else clamp_walls(e);
}

/* -------------------------------------------------------------- player */
void score_record_run(void)
{
    g.rank_pos = 0;
    if (g.demo) return;              /* attract mode never touches the table */

    long score = g.score;
    if (score <= 0) return;
    if (score > GW_SAVE_MAX) score = GW_SAVE_MAX;

    int pos = GW_SAVE_RANKS;
    for (int i = 0; i < GW_SAVE_RANKS; i++) {
        if (score > g.rank[i]) { pos = i; break; }
    }
    if (pos >= GW_SAVE_RANKS) return;

    for (int i = GW_SAVE_RANKS - 1; i > pos; i--) g.rank[i] = g.rank[i - 1];
    g.rank[pos] = score;
    g.rank_pos = pos + 1;
    g.best = g.rank[0];
}

static void player_die(void)
{
    if (g.dead || g.invuln > 0.0f ||
        (g.state != GS_PLAY && g.state != GS_DEMO)) return;

    g.lives--;
    sfx_push(SFX_DEATH, 0);
    g.kills = 0;
    g.mult = 1;
    g.weapon_base = g.score;
    g.weapon_tier = 0;
    g.weapon_up = 0;

    burst(g.px, g.py, 255, 255, 255, 30, 170.0f);
    /* Keep the lattice shockwave alive for the whole 800 ms death beat,
     * instead of flattening it 200 ms before the respawn. */
    add_impulse(g.px, g.py, 40.0f, 170.0f, 0.8f);
    g.shake = 11.0f;
    g.flash = 0.28f;

    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) g.ebullets[i].alive = false;
    g.dead = true;
    g.respawn_timer = 0.8f;
    if (g.lives <= 0) {
        g.lives = 0;
        g.state = GS_GAMEOVER;
        sfx_push(SFX_GAMEOVER, 0);
        score_record_run();           /* main.c persists it on the state change */
    }
}

static void use_bomb(void)
{
    if (g.bombs <= 0 || g.bomb_lockout > 0.0f || g.dead ||
        (g.state != GS_PLAY && g.state != GS_DEMO)) return;
    g.bombs--;
    g.bomb_lockout = 0.25f;
    sfx_push(SFX_BOMB, 0);

    for (int i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &g.enemies[i];
        if (!e->alive) continue;
        if (e->type == E_SNAKE) {
            uint8_t r, gg, b;
            enemy_color_of(e->type, &r, &gg, &b);
            burst(e->x, e->y, r, gg, b, 10, 110.0f);
            e->alive = false;
        } else {
            kill_enemy(e, false);
        }
    }
    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) g.ebullets[i].alive = false;
    add_impulse(g.px, g.py, 70.0f, 620.0f, 0.85f);
    g.shake = 14.0f;
    g.flash = 0.18f;
}

static void fire_weapon(void)
{
    sfx_push(SFX_SHOOT, (int)(rnd() & 15));

    float ax = g.aimx, ay = g.aimy;
    float l = len2(ax, ay);
    if (l < 0.001f) return;
    ax /= l;
    ay /= l;

    float px = -ay, py = ax;   /* perpendicular */

    if (g.weapon_tier == 0) {
        bullet_spawn(g.px + px * 1.8f + ax * 6.0f, g.py + py * 1.8f + ay * 6.0f, ax, ay, BULLET_LIFE);
        bullet_spawn(g.px - px * 1.8f + ax * 6.0f, g.py - py * 1.8f + ay * 6.0f, ax, ay, BULLET_LIFE);
        g.fire_timer = FIRE_INTERVAL;
    } else if (g.weapon_tier == 1) {
        /* Three-shot fan: a wider arc than the base gun, same reach. */
        float base_ang = atan2f(ay, ax);
        for (int i = -1; i <= 1; i++) {
            float ang = base_ang + (float)i * 0.21f;
            bullet_spawn(g.px + ax * 6.0f, g.py + ay * 6.0f,
                         cosf(ang), sinf(ang), BULLET_LIFE);
        }
        g.fire_timer = FIRE_INTERVAL * 1.1f;
    } else {
        bullet_spawn(g.px + px * 3.4f + ax * 6.0f, g.py + py * 3.4f + ay * 6.0f, ax, ay, BULLET_LIFE);
        bullet_spawn(g.px - px * 3.4f + ax * 6.0f, g.py - py * 3.4f + ay * 6.0f, ax, ay, BULLET_LIFE);
        bullet_spawn(g.px + px * 1.1f + ax * 6.0f, g.py + py * 1.1f + ay * 6.0f, ax, ay, BULLET_LIFE);
        bullet_spawn(g.px - px * 1.1f + ax * 6.0f, g.py - py * 1.1f + ay * 6.0f, ax, ay, BULLET_LIFE);
        g.fire_timer = FIRE_INTERVAL * 0.7f;
    }
    add_impulse(g.px, g.py, 1.2f, 24.0f, 0.3f);
}

/* ----------------------------------------------------------- collisions */
static bool bullet_hits_snake_body(bullet_t *b, enemy_t *e)
{
    for (int i = 3; i < e->trail_n; i += 3) {
        float dx = b->x - e->trail_x[i];
        float dy = b->y - e->trail_y[i];
        if (dx * dx + dy * dy < 30.0f) return true;   /* radius ~5.5 */
    }
    return false;
}

static void collide(void)
{
    for (int bi = 0; bi < MAX_BULLETS; bi++) {
        bullet_t *b = &g.bullets[bi];
        if (!b->alive) continue;

        for (int ei = 0; ei < MAX_ENEMIES; ei++) {
            enemy_t *e = &g.enemies[ei];
            if (!e->alive || e->spawn_timer > 0.0f) continue;

            float dx = b->x - e->x;
            float dy = b->y - e->y;
            float rr = e->radius + b->radius + 1.0f;

            if (e->type == E_SNAKE) {
                if (dx * dx + dy * dy < rr * rr) {
                    uint8_t r, gg, bb;
                    enemy_color_of(e->type, &r, &gg, &bb);
                    burst(b->x, b->y, r, gg, bb, 6, 80.0f);
                    b->alive = false;
                    kill_enemy(e, true);
                    break;
                }
                if (bullet_hits_snake_body(b, e)) {
                    burst(b->x, b->y, 255, 180, 90, 3, 50.0f);
                    sfx_push(SFX_HIT, 1);
                    b->alive = false;
                    break;
                }
                continue;
            }

            if (dx * dx + dy * dy > rr * rr) continue;

            if (e->type == E_REPULSOR) {
                /* the shield covers the front face only */
                float fx = cosf(e->angle);
                float fy = sinf(e->angle);
                float dot = (-dx) * fx + (-dy) * fy;
                if (dot > 0.35f * len2(dx, dy) + 0.001f) {
                    burst(b->x, b->y, 255, 120, 140, 3, 60.0f);
                    sfx_push(SFX_HIT, 2);
                    b->alive = false;
                    break;
                }
            }

            if (e->type == E_WELL) {
                if (!e->armed) {
                    e->armed = true;
                    e->eaten = 0;
                    e->aux = 0;
                    burst(b->x, b->y, 255, 90, 90, 6, 70.0f);
                    sfx_push(SFX_HIT, 3);
                    add_impulse(e->x, e->y, 18.0f, 90.0f, 0.5f);
                }
                b->alive = false;
                break;
            }

            b->alive = false;
            kill_enemy(e, true);
            break;
        }
    }
}

static void player_collisions(void)
{
    if (g.dead || g.invuln > 0.0f) return;

    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) {
        enemy_bullet_t *b = &g.ebullets[i];
        if (!b->alive) continue;
        float rr = b->radius + PLAYER_HITBOX;
        float dx = b->x - g.px;
        float dy = b->y - g.py;
        if (dx * dx + dy * dy < rr * rr) {
            b->alive = false;
            player_die();
            return;
        }
    }

    for (int i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &g.enemies[i];
        if (!e->alive || e->spawn_timer > 0.0f) continue;
        if (e->type == E_WELL) continue;      /* dormant wells are harmless */

        float rr = e->radius + PLAYER_HITBOX;
        float dx = e->x - g.px;
        float dy = e->y - g.py;
        if (dx * dx + dy * dy < rr * rr) {
            player_die();
            return;
        }
        if (e->type == E_SNAKE) {
            for (int s = 3; s < e->trail_n; s += 3) {
                float bx = e->trail_x[s] - g.px;
                float by = e->trail_y[s] - g.py;
                if (bx * bx + by * by < 64.0f) {
                    player_die();
                    return;
                }
            }
        }
    }
}

static void well_pull(float dt)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *w = &g.enemies[i];
        if (!w->alive || w->type != E_WELL || !w->armed || w->spawn_timer > 0.0f) continue;

        for (int j = 0; j < MAX_ENEMIES; j++) {
            if (i == j) continue;
            enemy_t *e = &g.enemies[j];
            if (!e->alive || e->spawn_timer > 0.0f) continue;
            float dx = w->x - e->x;
            float dy = w->y - e->y;
            float d = len2(dx, dy);
            if (d > 80.0f || d < 0.001f) continue;
            if (e->type == E_PROTON) continue;

            e->x += (dx / d) * 70.0f * dt;
            e->y += (dy / d) * 70.0f * dt;

            if (d < w->radius + e->radius) {
                e->alive = false;
                w->eaten++;
                burst(e->x, e->y, 255, 70, 70, 4, 60.0f);
            }
        }

        /* the ship feels the pull, but cannot be killed by it */
        float dx = w->x - g.px;
        float dy = w->y - g.py;
        float d = len2(dx, dy);
        if (d > 0.001f && d < 90.0f) {
            g.px += (dx / d) * 12.0f * dt;
            g.py += (dy / d) * 12.0f * dt;
        }
    }
}

/* ------------------------------------------------------------ lifecycle */
void game_init(void)
{
    /* The ranking outlives a restart, like the best score. */
    long best = g.best;
    long rank[GW_SAVE_RANKS];
    memcpy(rank, g.rank, sizeof rank);
    particle_t *pool = g.particles;
    int cap = g.particle_cap;
    memset(&g, 0, sizeof(g));

    /* The pool lives across restarts; resize only if the pak state changed. */
    if (!pool || cap != particle_budget) {
        free(pool);
        cap = particle_budget;
        pool = (particle_t *)calloc((size_t)cap, sizeof(particle_t));
        if (!pool && cap > BASE_PARTICLES) {
            cap = BASE_PARTICLES;
            pool = (particle_t *)calloc((size_t)cap, sizeof(particle_t));
        }
        if (!pool) cap = 0;
    }
    g.particles = pool;
    g.particle_cap = cap;

    g.state = GS_TITLE;
    g.title_index = 0;
    g.demo = false;
    g.lives = 3;
    g.bombs = 3;
    g.mult = 1;
    g.next_life = 75000;
    g.next_bomb = 100000;
    g.spawn_timer = 1.2f;
    g.camx = 0;
    g.camy = 0;
    g.px = WORLD_W * 0.5f;
    g.py = WORLD_H * 0.5f;
    g.aimx = 1.0f;
    g.aimy = 0.0f;
    rng_state = 0x9E3779B9u;
    g.best = best;
    memcpy(g.rank, rank, sizeof rank);
}

static void respawn_player(void)
{
    g.px = WORLD_W * 0.5f;
    g.py = WORLD_H * 0.5f;
    g.pvx = g.pvy = 0;
    g.dead = false;
    g.invuln = 1.2f;
}

void game_update(const input_t *in, float dt)
{
    if (g.state == GS_OPTIONS) return;   /* options screen is driven by main.c */

    /* start / restart / pause gates */
    if (g.state == GS_TITLE) {
        if (in->start) { g.state = GS_PLAY; sfx_push(SFX_MENU_SELECT, 0); }
        return;
    }
    if (g.state == GS_GAMEOVER) {
        if (in->start) {
            long best = g.best;
            game_init();
            g.best = best;
            g.state = GS_TITLE;
        }
        return;
    }
    if (g.state == GS_PAUSE) {
        if (in->start) { g.state = GS_PLAY; sfx_push(SFX_PAUSE, 0); }
        return;
    }
    if (in->start) { g.state = GS_PAUSE; sfx_push(SFX_PAUSE, 0); return; }
    if (in->restart) {
        long best = g.best;
        game_init();
        g.best = best;
        g.state = GS_PLAY;
        return;
    }

    g.elapsed += dt;
    if (g.shake > 0) g.shake -= dt * 30.0f;
    if (g.shake < 0) g.shake = 0;
    if (g.flash > 0) g.flash -= dt * 3.0f;
    if (g.flash < 0) g.flash = 0;
    if (g.weapon_up > 0) g.weapon_up -= dt;
    if (g.weapon_up < 0) g.weapon_up = 0;
    if (g.bomb_lockout > 0) g.bomb_lockout -= dt;
    if (g.invuln > 0) g.invuln -= dt;

    /* --- player --- */
    if (g.dead) {
        g.respawn_timer -= dt;
        if (g.respawn_timer <= 0 && g.lives > 0) respawn_player();
    } else {
        float mx = in->mx, my = in->my;
        float ml = len2(mx, my);
        if (ml > 1.0f) { mx /= ml; my /= ml; }

        g.pvx = mx * PLAYER_SPEED;
        g.pvy = my * PLAYER_SPEED;
        g.px += g.pvx * dt;
        g.py += g.pvy * dt;

        g.px = clampf(g.px, PLAYER_HITBOX, WORLD_W - PLAYER_HITBOX);
        g.py = clampf(g.py, PLAYER_HITBOX, WORLD_H - PLAYER_HITBOX);

        if (in->ax || in->ay) {
            g.aimx = (float)in->ax;
            g.aimy = (float)in->ay;
            g.fire_timer -= dt;
            if (g.fire_timer <= 0) fire_weapon();
        } else {
            g.fire_timer = 0;
        }

        if (in->bomb) use_bomb();
    }

    /* --- bullets --- */
    for (int i = 0; i < MAX_BULLETS; i++) {
        bullet_t *b = &g.bullets[i];
        if (!b->alive) continue;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        b->life -= dt;
        if (b->life <= 0) { b->alive = false; continue; }
        if (b->x < 0 || b->x > WORLD_W || b->y < 0 || b->y > WORLD_H) b->alive = false;
    }

    /* --- hostile fire --- */
    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) {
        enemy_bullet_t *b = &g.ebullets[i];
        if (!b->alive) continue;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        b->life -= dt;
        if (b->life <= 0 || b->x < 0 || b->x > WORLD_W || b->y < 0 || b->y > WORLD_H)
            b->alive = false;
    }

    /* --- enemies --- */
    g.alive_count = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &g.enemies[i];
        if (!e->alive) continue;

        if (e->spawn_timer > 0.0f) {
            e->spawn_timer -= dt;
            if (e->spawn_timer < 0.0f) e->spawn_timer = 0.0f;
            g.alive_count++;   /* visible and occupying the cap, not yet lethal */
            continue;
        }

        update_enemy(e, dt);
        if (!e->alive) continue;
        g.alive_count++;
    }

    /* --- collisions --- */
    well_pull(dt);
    collide();
    player_collisions();

    /* --- particles / impulses --- */
    for (int i = 0; i < g.particle_cap; i++) {
        particle_t *p = &g.particles[i];
        if (!p->alive) continue;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->vx *= 0.94f;
        p->vy *= 0.94f;
        p->life -= dt;
        if (p->life <= 0) p->alive = false;
    }
    for (int i = 0; i < MAX_IMPULSES; i++) {
        if (!g.impulses[i].age) continue;
        g.impulses[i].age += dt;
        if (g.impulses[i].age >= g.impulses[i].life) g.impulses[i].age = 0;
    }

    /* --- spawn director --- */
    spawn_director(dt);

    /* --- camera: deadzone follow, clamped to the arena --- */
    {
        float dzx = SCREEN_W * 0.11f;
        float dzy = SCREEN_H * 0.11f;
        float cx = g.camx + SCREEN_W * 0.5f;
        float cy = g.camy + SCREEN_H * 0.5f;

        if (g.px < cx - dzx) g.camx -= (cx - dzx - g.px);
        else if (g.px > cx + dzx) g.camx += (g.px - (cx + dzx));
        if (g.py < cy - dzy) g.camy -= (cy - dzy - g.py);
        else if (g.py > cy + dzy) g.camy += (g.py - (cy + dzy));

        g.camx = clampf(g.camx, -CAMERA_OVERSCAN, WORLD_W - SCREEN_W + CAMERA_OVERSCAN);
        g.camy = clampf(g.camy, -CAMERA_OVERSCAN, WORLD_H - SCREEN_H + CAMERA_OVERSCAN);
    }
}
