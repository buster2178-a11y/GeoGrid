/* Host-side soak test for the Geo Grid simulation.
 *
 * game.c has no libdragon dependency, so the whole rule set (spawn director,
 * multiplier economy, bombs, deaths, thresholds) can be exercised on the PC
 * with randomized input. Checks invariants that must hold at every frame.
 */
#include "gw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int fail = 0;

#define CHECK(cond, msg, ...)                                             \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("FAIL: " msg "\n", ##__VA_ARGS__);                     \
            fail++;                                                       \
        }                                                                 \
    } while (0)

static int count_alive(void)
{
    int n = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) if (g.enemies[i].alive) n++;
    return n;
}

static int count_bullets(void)
{
    int n = 0;
    for (int i = 0; i < MAX_BULLETS; i++) if (g.bullets[i].alive) n++;
    return n;
}

static int count_particles(void)
{
    int n = 0;
    for (int i = 0; i < g.particle_cap; i++) if (g.particles[i].alive) n++;
    return n;
}

static void test_memory_modes(void)
{
    game_set_memory(false);
    game_init();
    CHECK(!g_expanded, "base memory reported as expanded");
    CHECK(g.particle_cap == 400, "base particle cap is %d, expected 400", g.particle_cap);

    game_set_memory(true);
    game_init();
    CHECK(g_expanded, "expanded memory not reported");
    CHECK(g.particle_cap == MAX_PARTICLES, "expanded particle cap is %d, expected %d",
          g.particle_cap, MAX_PARTICLES);
    printf("memory modes: base 400, expanded %d particles\n", g.particle_cap);
}

static int count_enemy_bullets(void)
{
    int n = 0;
    for (int i = 0; i < MAX_ENEMY_BULLETS; i++) if (g.ebullets[i].alive) n++;
    return n;
}

static int count_type(etype_t type)
{
    int n = 0;
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (g.enemies[i].alive && g.enemies[i].type == type) n++;
    return n;
}

static void run_frames(int frames, uint32_t seed, int style)
{
    static const int dirs[9][2] = {
        { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 },
        { -1, -1 }, { 0, -1 }, { 1, -1 }, { 0, 0 }
    };
    uint32_t rng = seed;

    for (int f = 0; f < frames; f++) {
        rng = rng * 1664525u + 1013904223u;
        input_t in;
        memset(&in, 0, sizeof(in));

        if (style == 0) {
            /* jittery random play, always firing */
            in.mx = (float)((rng >> 8) & 255) / 127.5f - 1.0f;
            in.my = (float)((rng >> 16) & 255) / 127.5f - 1.0f;
            int d = (int)((rng >> 24) % 9);
            in.ax = dirs[d][0];
            in.ay = dirs[d][1];
            in.bomb = (((rng >> 4) & 127) == 0);
        } else if (style == 1) {
            /* kite around the rim while firing outward: high-score style */
            float a = (float)f * 0.012f;
            g.px = WORLD_W * 0.5f + cosf(a) * (WORLD_W * 0.36f);
            g.py = WORLD_H * 0.5f + sinf(a) * (WORLD_H * 0.36f);
            in.ax = (int)(cosf(a + 3.14159f) > 0 ? 1 : -1);
            in.ay = (int)(sinf(a + 3.14159f) > 0 ? 1 : -1);
            in.bomb = (((rng >> 4) & 255) == 0);
        } else if (style == 2) {
            /* avoidance bot: run from the nearest threat, shoot at it.
             * A proxy for a competent player, used to judge difficulty. */
            float bestd = 1e9f;
            float ex = 0, ey = 0;
            for (int i = 0; i < MAX_ENEMIES; i++) {
                if (!g.enemies[i].alive) continue;
                float dx = g.enemies[i].x - g.px;
                float dy = g.enemies[i].y - g.py;
                float d = dx * dx + dy * dy;
                if (d < bestd) { bestd = d; ex = dx; ey = dy; }
            }
            if (bestd < 1e8f) {
                float d = sqrtf(bestd);
                in.mx = -ex / d;
                in.my = -ey / d;
                in.ax = (ex > 12) ? 1 : (ex < -12 ? -1 : 0);
                in.ay = (ey > 12) ? 1 : (ey < -12 ? -1 : 0);
                if (!in.ax && !in.ay) in.ax = 1;
            } else {
                in.ax = 1;
            }

            /* sidestep incoming fire: move perpendicular to the shot */
            float dodge_x = 0, dodge_y = 0;
            for (int i = 0; i < MAX_ENEMY_BULLETS; i++) {
                enemy_bullet_t *b = &g.ebullets[i];
                if (!b->alive) continue;
                float bx = b->x - g.px;
                float by = b->y - g.py;
                float d2 = bx * bx + by * by;
                if (d2 > 100.0f * 100.0f) continue;
                float bl = sqrtf(b->vx * b->vx + b->vy * b->vy);
                if (bl < 0.001f) continue;
                float px = -b->vy / bl, py = b->vx / bl;
                if (bx * px + by * py > 0) { px = -px; py = -py; }
                float urgency = 1.0f - sqrtf(d2) / 100.0f;
                dodge_x += px * urgency;
                dodge_y += py * urgency;
            }
            if (dodge_x || dodge_y) {
                float dl = sqrtf(dodge_x * dodge_x + dodge_y * dodge_y);
                in.mx = dodge_x / dl;
                in.my = dodge_y / dl;
            }
            in.bomb = (g.alive_count > 30 && ((f / 30) & 1) == 0);
        } else {
            /* idle: never moves, never fires (death / game-over path) */
        }

        game_update(&in, 1.0f / 60.0f);

        CHECK(!isnan(g.px) && !isnan(g.py), "player position is NaN at frame %d", f);
        CHECK(!isnan(g.camx) && !isnan(g.camy), "camera is NaN at frame %d", f);
        CHECK(g.px >= 0.0f && g.px <= WORLD_W, "player x out of world: %f", g.px);
        CHECK(g.py >= 0.0f && g.py <= WORLD_H, "player y out of world: %f", g.py);
        CHECK(g.camx >= -CAMERA_OVERSCAN - 0.01f &&
              g.camx <= WORLD_W - SCREEN_W + CAMERA_OVERSCAN + 0.01f, "camera x %f", g.camx);
        CHECK(g.camy >= -CAMERA_OVERSCAN - 0.01f &&
              g.camy <= WORLD_H - SCREEN_H + CAMERA_OVERSCAN + 0.01f, "camera y %f", g.camy);
        CHECK(g.mult >= 1 && g.mult <= 10, "multiplier out of range: %d", g.mult);
        CHECK(g.lives >= 0 && g.lives <= 9, "lives out of range: %d", g.lives);
        CHECK(g.bombs >= 0 && g.bombs <= 9, "bombs out of range: %d", g.bombs);
        CHECK(count_alive() <= HARD_CAP, "enemy hard cap exceeded: %d", count_alive());
        CHECK(count_bullets() <= MAX_BULLETS, "bullet pool overflow");
        CHECK(count_enemy_bullets() <= MAX_ENEMY_BULLETS, "enemy bullet pool overflow");
        CHECK(count_particles() <= MAX_PARTICLES, "particle pool overflow");
        CHECK(count_type(E_SHOOTER) <= 4, "shooter cap exceeded: %d", count_type(E_SHOOTER));
        for (int i = 0; i < MAX_ENEMY_BULLETS; i++) {
            if (!g.ebullets[i].alive) continue;
            CHECK(g.ebullets[i].x >= -8 && g.ebullets[i].x <= WORLD_W + 8 &&
                  g.ebullets[i].y >= -8 && g.ebullets[i].y <= WORLD_H + 8,
                  "enemy bullet escaped world at frame %d", f);
        }
        CHECK(g.score >= 0, "negative score");
        for (int i = 0; i < MAX_ENEMIES; i++) {
            if (!g.enemies[i].alive) continue;
            CHECK(!isnan(g.enemies[i].x) && !isnan(g.enemies[i].y),
                  "enemy %d position NaN (type %d) at frame %d", i, g.enemies[i].type, f);
            CHECK(g.enemies[i].x > -64 && g.enemies[i].x < WORLD_W + 64,
                  "enemy %d escaped world x=%f", i, g.enemies[i].x);
        }
    }
}

static void test_thresholds(void)
{
    game_init();
    g.state = 1;
    g.score = 74990;
    g.next_life = 75000;
    g.next_bomb = 100000;
    int lives0 = g.lives;

    /* spawn one wanderer right in front of the ship and shoot it */
    g.px = WORLD_W * 0.5f;
    g.py = WORLD_H * 0.5f;
    g.enemies[0].alive = true;
    g.enemies[0].type = E_WANDER;
    g.enemies[0].x = g.px + 20;
    g.enemies[0].y = g.py;
    g.enemies[0].radius = 5;
    g.enemies[0].speed = 0;
    g.enemies[0].timer = 99;

    input_t in;
    memset(&in, 0, sizeof(in));
    in.ax = 1;

    for (int i = 0; i < 30; i++) game_update(&in, 1.0f / 60.0f);

    CHECK(g.score >= 75000, "score did not advance: %ld", g.score);
    CHECK(g.lives == lives0 + 1, "extra life not granted at 75k (lives %d vs %d)", g.lives, lives0);
    CHECK(g.weapon_tier == 1, "weapon did not advance at 75k (tier %d)", g.weapon_tier);
    CHECK(g.weapon_up > 0, "weapon upgrade flash did not start");
    printf("threshold test: score %ld, lives %d, tier %d, mult %d\n",
           g.score, g.lives, g.weapon_tier, g.mult);
}

static void test_bomb(void)
{
    game_init();
    g.state = 1;
    g.bombs = 3;
    g.px = 100;
    g.py = 100;

    for (int i = 0; i < 20; i++) {
        g.enemies[i].alive = true;
        g.enemies[i].type = E_GRUNT;
        g.enemies[i].x = 60 + (float)i * 2.0f;
        g.enemies[i].y = 60;
        g.enemies[i].radius = 5;
        g.enemies[i].speed = 0;
    }
    input_t in;
    memset(&in, 0, sizeof(in));
    in.bomb = true;
    game_update(&in, 1.0f / 60.0f);

    CHECK(g.bombs == 2, "bomb not consumed (bombs=%d)", g.bombs);
    int alive = 0;
    for (int i = 0; i < 20; i++) if (g.enemies[i].alive) alive++;
    CHECK(alive == 0, "bomb left %d enemies alive", alive);
    CHECK(g.score == 0, "bomb awarded points: %ld", g.score);
    printf("bomb test: bombs %d, enemies left %d, score %ld\n", g.bombs, alive, g.score);
}

static void test_shooter(void)
{
    game_init();
    g.state = 1;
    g.wave = 3;
    g.wave_theme = WAVE_BARRAGE;
    g.wave_timer = 60.0f;
    g.wave_spawn_left = 1;
    g.spawn_timer = 0;
    g.px = WORLD_W * 0.5f;
    g.py = WORLD_H * 0.5f;

    input_t in;
    memset(&in, 0, sizeof(in));

    for (int i = 0; i < 4; i++) game_update(&in, 1.0f / 60.0f);
    CHECK(count_type(E_SHOOTER) >= 1, "barrage wave spawned no shooter");

    enemy_t *s = NULL;
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (g.enemies[i].alive && g.enemies[i].type == E_SHOOTER) { s = &g.enemies[i]; break; }
    CHECK(s != NULL, "no shooter to test");
    if (!s) return;
    CHECK(s->spawn_timer > 0.0f, "shooter spawn was not telegraphed");
    s->spawn_timer = 0.0f;

    s->x = g.px + 100.0f;
    s->y = g.py;
    s->timer = 0;
    g.invuln = 0;
    for (int i = 0; i < 4; i++) game_update(&in, 1.0f / 60.0f);
    CHECK(count_enemy_bullets() >= 1, "shooter did not fire");

    /* place a hostile shot on the ship: it must take a life */
    enemy_bullet_t *b = NULL;
    for (int i = 0; i < MAX_ENEMY_BULLETS; i++)
        if (g.ebullets[i].alive) { b = &g.ebullets[i]; break; }
    CHECK(b != NULL, "no enemy bullet to test");
    if (!b) return;
    b->x = g.px;
    b->y = g.py;
    g.dead = false;
    g.invuln = 0;
    int lives = g.lives;
    game_update(&in, 1.0f / 60.0f);
    CHECK(g.lives == lives - 1, "enemy bullet did not take a life (lives %d -> %d)", lives, g.lives);
    printf("shooter test: wave %d, bullets %d, lives %d\n",
           g.wave, count_enemy_bullets(), g.lives);
}

static void test_spawn_telegraph(void)
{
    game_init();
    g.state = GS_PLAY;
    g.px = 100.0f;
    g.py = 100.0f;
    g.invuln = 0.0f;

    enemy_t *e = &g.enemies[0];
    memset(e, 0, sizeof(*e));
    e->alive = true;
    e->type = E_GRUNT;
    e->x = g.px;
    e->y = g.py;
    e->radius = 5.0f;
    e->speed = 0.0f;
    e->spawn_timer = SPAWN_TELEGRAPH;

    input_t in;
    memset(&in, 0, sizeof(in));
    int lives = g.lives;

    game_update(&in, 1.0f / 60.0f);
    CHECK(g.lives == lives, "telegraphed spawn killed the player early");
    CHECK(e->spawn_timer > 0.0f && e->spawn_timer < SPAWN_TELEGRAPH,
          "spawn telegraph did not count down (%f)", e->spawn_timer);

    e->spawn_timer = 0.0f;
    game_update(&in, 1.0f / 60.0f);
    CHECK(g.lives == lives - 1, "active enemy did not take a life (lives %d)", g.lives);
    printf("telegraph test: lives %d -> %d\n", lives, g.lives);
}

static void test_spawn_safety(void)
{
    static const int themes[] = {
        WAVE_RUSH, WAVE_SWARM, WAVE_BARRAGE,
        WAVE_SERPENTS, WAVE_SIEGE, WAVE_MIXED
    };
    static const float spots[][2] = {
        { WORLD_W * 0.5f, WORLD_H * 0.5f },
        { 8.0f, WORLD_H * 0.5f },
        { 8.0f, 8.0f },
        { WORLD_W - 8.0f, WORLD_H - 8.0f }
    };
    int fresh_by_theme[WAVE_THEME_COUNT] = { 0 };
    int fresh = 0;

    for (int ti = 0; ti < (int)(sizeof(themes) / sizeof(themes[0])); ti++) {
        for (int si = 0; si < (int)(sizeof(spots) / sizeof(spots[0])); si++) {
            game_init();
            g.state = GS_PLAY;
            g.wave = 6;
            g.wave_theme = themes[ti];
            g.wave_timer = 100.0f;
            g.wave_spawn_left = 1000;
            g.spawn_timer = 0.0f;
            g.px = spots[si][0];
            g.py = spots[si][1];
            g.invuln = 9999.0f;

            bool seen[MAX_ENEMIES] = { false };
            input_t in;
            memset(&in, 0, sizeof(in));

            for (int f = 0; f < 300; f++) {
                game_update(&in, 1.0f / 60.0f);
                for (int i = 0; i < MAX_ENEMIES; i++) {
                    enemy_t *e = &g.enemies[i];
                    if (!e->alive) { seen[i] = false; continue; }
                    if (seen[i]) continue;
                    seen[i] = true;
                    if (e->spawn_timer <= 0.0f) continue;   /* split/burst child */

                    float dx = e->x - g.px;
                    float dy = e->y - g.py;
                    float d2 = dx * dx + dy * dy;
                    CHECK(d2 >= SPAWN_SAFE_DIST * SPAWN_SAFE_DIST - 0.01f,
                          "theme %d spot %d: spawn %d inside 4 su (d=%.1f)",
                          themes[ti], si, i, sqrtf(d2));
                    CHECK(e->spawn_timer <= SPAWN_TELEGRAPH,
                          "spawn telegraph too long: %f", e->spawn_timer);
                    fresh++;
                    fresh_by_theme[themes[ti]]++;
                }
            }
        }
    }

    for (int t = 0; t < WAVE_THEME_COUNT; t++)
        CHECK(fresh_by_theme[t] > 0, "theme %d produced no telegraphed spawns", t);
    printf("spawn safety: %d telegraphed spawns across %d themes\n",
           fresh, (int)(sizeof(themes) / sizeof(themes[0])));
}

static void test_multiplier_reset(void)
{
    game_init();
    g.state = 1;
    g.kills = 400;
    g.score = 50000;
    g.mult = 5;
    g.invuln = 0;

    /* put an enemy on the ship to force a death */
    g.enemies[0].alive = true;
    g.enemies[0].type = E_GRUNT;
    g.enemies[0].x = g.px;
    g.enemies[0].y = g.py;
    g.enemies[0].radius = 5;

    input_t in;
    memset(&in, 0, sizeof(in));
    game_update(&in, 1.0f / 60.0f);

    CHECK(g.kills == 0, "kills not reset on death: %d", g.kills);
    CHECK(g.mult == 1, "multiplier not reset on death: %d", g.mult);
    CHECK(g.lives == 2, "life not lost: %d", g.lives);
    printf("death test: lives %d, mult %d, weapon base %ld\n", g.lives, g.mult, g.weapon_base);
}

int main(void)
{
    printf("Geo Grid N64 - simulation soak test\n\n");

    test_memory_modes();
    test_thresholds();
    test_bomb();
    test_shooter();
    test_spawn_telegraph();
    test_spawn_safety();
    test_multiplier_reset();

    printf("\nrandom play, 3 minutes...\n");
    game_init();
    g.state = 1;
    run_frames(60 * 180, 0xC0FFEEu, 0);
    printf("  score %ld, lives %d, enemies %d, particles %d, state %d\n",
           g.score, g.lives, count_alive(), count_particles(), g.state);

    printf("\nkiting play, 3 minutes...\n");
    game_init();
    g.state = 1;
    run_frames(60 * 180, 0xBEEF01u, 1);
    printf("  score %ld, lives %d, enemies %d, state %d, mult %d\n",
           g.score, g.lives, count_alive(), g.state, g.mult);

    printf("\nbot play, 3 minutes...\n");
    game_init();
    g.state = 1;
    run_frames(60 * 180, 0xA11CEu, 2);
    printf("  score %ld, lives %d, enemies %d, state %d, mult %d\n",
           g.score, g.lives, g.alive_count, g.state, g.mult);
    CHECK(g.score > 5000, "avoidance bot scored only %ld in 3 minutes", g.score);
    CHECK(g.lives > 0, "avoidance bot lost all lives (score %ld)", g.score);
    CHECK(g.wave >= 3, "wave progression stalled at wave %d", g.wave);

    printf("\nidle play (death path), 1 minute...\n");
    game_init();
    g.state = 1;
    run_frames(60 * 60, 0x5EEDu, 3);
    printf("  state %d, lives %d, score %ld\n", g.state, g.lives, g.score);

    printf("\nrestart after game over...\n");
    {
        g.state = 3;   /* force the game-over screen, then press start */
        g.best = 4321;
        input_t in;
        memset(&in, 0, sizeof(in));
        in.start = true;
        game_update(&in, 1.0f / 60.0f);
        CHECK(g.state == GS_TITLE, "game over did not return to title (state %d)", g.state);
        game_update(&in, 1.0f / 60.0f);
        CHECK(g.state == GS_PLAY, "title start did not begin a new run (state %d)", g.state);
        in.start = false;
        for (int i = 0; i < 120; i++) game_update(&in, 1.0f / 60.0f);
        CHECK(g.best == 4321, "best score lost on restart (%ld)", g.best);
        printf("  restarted, score %ld, lives %d, best %ld\n", g.score, g.lives, g.best);
    }

    printf("\nranking table...\n");
    {
        game_init();
        g.best = 0;
        memset(g.rank, 0, sizeof g.rank);
        for (long s = 100; s <= 500; s += 100) {
            g.score = s;
            score_record_run();
        }
        CHECK(g.rank[0] == 500 && g.rank[4] == 100,
              "ranking not sorted (%ld..%ld)", g.rank[0], g.rank[4]);
        CHECK(g.best == 500 && g.rank_pos == 1,
              "best/placement wrong after run (best %ld pos %d)", g.best, g.rank_pos);

        g.score = 550;
        score_record_run();
        CHECK(g.rank[0] == 550 && g.rank[4] == 200,
              "new high score did not push the table (%ld..%ld)", g.rank[0], g.rank[4]);
        CHECK(g.rank_pos == 1 && g.best == 550, "new best not marked");

        g.score = 350;
        score_record_run();
        CHECK(g.rank_pos == 4 && g.rank[3] == 350 && g.rank[4] == 300,
              "middle placement wrong (pos %d)", g.rank_pos);

        g.score = 50;
        score_record_run();
        CHECK(g.rank_pos == 0, "score below the table was ranked");

        g.demo = true;
        g.score = 999999;
        score_record_run();
        CHECK(g.rank_pos == 0 && g.rank[0] == 550,
              "demo run changed the ranking");
        g.demo = false;

        long top = g.rank[0], bottom = g.rank[4];
        game_init();
        CHECK(g.rank[0] == top && g.rank[4] == bottom && g.best == top,
              "ranking lost on restart");
        printf("  top %ld, fifth %ld, best %ld\n", g.rank[0], g.rank[4], g.best);
    }

    if (fail) {
        printf("\n%d FAILURE(S)\n", fail);
        return 1;
    }
    printf("\nALL CHECKS PASSED\n");
    return 0;
}
