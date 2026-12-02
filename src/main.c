/* Geo Grid (N64) - entry point.
 *
 * The N64 pad has one analog stick, so the design's twin-stick layout is
 * mapped the only way the hardware allows: stick moves, C-buttons (or the
 * D-pad) give the independent 8-way aim + fire vector. Movement is still
 * instantaneous and the hull still yaws to the aim vector, so the two
 * readable states the design calls for survive the port.
 */
#include <libdragon.h>
#include <n64sys.h>
#include <math.h>

#include "gw.h"

void draw_frame(void);

#ifdef GW_DEBUG
/* Read the RDP-written framebuffer back and print a coarse ASCII image over the
 * ISViewer channel. Used to verify rendering inside an emulator with no
 * screenshot facility. */
static void dump_frame(surface_t *d)
{
    static const char *ramp = " .:-=+*#%@";
    uint16_t *p = (uint16_t *)d->buffer;
    int stride = (int)(d->stride / 2);
    char line[21];

    for (int by = 0; by < 20; by++) {
        for (int bx = 0; bx < 20; bx++) {
            int peak = 0;
            for (int y = 0; y < 12; y++) {
                for (int x = 0; x < 16; x++) {
                    uint16_t c = p[(by * 12 + y) * stride + (bx * 16 + x)];
                    int r = (c >> 11) & 0x1F;
                    int g = (c >> 6) & 0x1F;
                    int b = (c >> 1) & 0x1F;
                    int v = r * 2 + g * 3 + b;
                    if (v > peak) peak = v;
                }
            }
            int v = peak;
            int idx = v * 9 / 200;
            if (idx > 9) idx = 9;
            if (idx < 0) idx = 0;
            line[bx] = ramp[idx];
        }
        line[20] = 0;
        debugf("DUMP|%s|\n", line);
    }
}
#endif

static float axis(int v, int dead)
{
    if (v > dead) return 1.0f;
    if (v < -dead) return -1.0f;
    return 0.0f;
}

/* Options screen: up/down selects, left/right changes (with auto-repeat),
 * A toggles invert-Y, B or Start saves and returns to the title. */
static void options_handle(joypad_buttons_t pressed, joypad_buttons_t held, float dt)
{
    static float repeat = 0.35f;
    const int rows = 6;

    if (pressed.d_up || pressed.c_up) {
        g.menu_index = (g.menu_index + rows - 1) % rows;
        repeat = 0.35f;
        gw_audio_play(SFX_MENU_MOVE, 0);
    }
    if (pressed.d_down || pressed.c_down) {
        g.menu_index = (g.menu_index + 1) % rows;
        repeat = 0.35f;
        gw_audio_play(SFX_MENU_MOVE, 0);
    }

    bool press_l = pressed.d_left || pressed.c_left;
    bool press_r = pressed.d_right || pressed.c_right;
    bool hold_l = held.d_left || held.c_left;
    bool hold_r = held.d_right || held.c_right;

    int dir = 0;
    if (press_l) dir = -1;
    else if (press_r) dir = 1;
    else if (hold_l || hold_r) {
        repeat -= dt;
        if (repeat <= 0) {
            dir = hold_l ? -1 : 1;
            repeat = 0.09f;
        }
    } else {
        repeat = 0.35f;
    }

    if ((pressed.a && g.menu_index == 0) ||
        ((press_l || press_r) && g.menu_index == 0)) {
        g_opts.invert_y = !g_opts.invert_y;
        gw_audio_play(SFX_MENU_MOVE, 0);
    } else if (dir && g.menu_index != 0) {
        options_adjust(g.menu_index, dir);
        gw_audio_play(SFX_MENU_MOVE, 0);
    }

    if (pressed.b || pressed.start) {
        save_settings();
        gw_audio_play(SFX_MENU_SELECT, 0);
        g.state = g.menu_return;   /* title or pause, wherever we came from */
        repeat = 0.35f;
    }
}

#define TITLE_DEMO_DELAY      40.0f
#define GAME_OVER_TITLE_DELAY  6.0f
#define DEMO_RESTART_DELAY     2.5f

static float title_idle;
static float game_over_wait;
static float demo_wait;

static void enter_title(void)
{
    long best = g.best;
    game_init();
    g.best = best;
    g.state = GS_TITLE;
    g.title_index = 0;
    title_idle = 0.0f;
    game_over_wait = 0.0f;
    demo_wait = 0.0f;
}

static void start_game(void)
{
    long best = g.best;
    game_init();
    g.best = best;
    g.state = GS_PLAY;
    title_idle = 0.0f;
}

static void open_options(int from)
{
    g.menu_return = from;
    g.menu_index = 0;
    g.state = GS_OPTIONS;
    gw_audio_play(SFX_MENU_SELECT, 0);
}

static void open_ranking(void)
{
    g.state = GS_RANKING;
    title_idle = 0.0f;
    gw_audio_play(SFX_MENU_SELECT, 0);
}

static void enter_demo(void)
{
    long best = g.best;
    game_init();
    g.best = best;
    g.state = GS_DEMO;
    g.demo = true;
    title_idle = 0.0f;
    demo_wait = 0.0f;
}

/* A deliberately simple attract-mode pilot: orbit the nearest target, keep
 * the gun pointed at it, and bomb when the screen gets crowded. */
static input_t demo_think(void)
{
    input_t in = { 0 };
    if (g.dead) return in;

    enemy_t *target = NULL;
    float best = 1.0e30f;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &g.enemies[i];
        if (!e->alive) continue;
        float dx = e->x - g.px;
        float dy = e->y - g.py;
        float d2 = dx * dx + dy * dy;
        if (d2 < best) { best = d2; target = e; }
    }

    if (target) {
        float dx = target->x - g.px;
        float dy = target->y - g.py;
        float d = sqrtf(dx * dx + dy * dy);
        if (d > 0.001f) {
            float ux = dx / d, uy = dy / d;
            in.ax = dx > 8.0f ? 1 : (dx < -8.0f ? -1 : 0);
            in.ay = dy > 8.0f ? 1 : (dy < -8.0f ? -1 : 0);
            if (!in.ax && !in.ay) in.ax = ux >= 0 ? 1 : -1;

            float push = d > 62.0f ? 0.55f : -0.85f;
            in.mx = ux * push - uy * 0.65f;
            in.my = uy * push + ux * 0.65f;
        }
    } else {
        float a = g.elapsed * 1.4f;
        in.mx = cosf(a) * 0.6f;
        in.my = sinf(a * 0.8f) * 0.6f;
        in.ax = ((int)(g.elapsed * 3.0f) & 1) ? 1 : -1;
        in.ay = ((int)(g.elapsed * 2.1f) & 1) ? 1 : -1;
    }

    /* pull away from the arena walls */
    if (g.px < 40.0f) in.mx += 0.8f;
    else if (g.px > WORLD_W - 40.0f) in.mx -= 0.8f;
    if (g.py < 40.0f) in.my += 0.8f;
    else if (g.py > WORLD_H - 40.0f) in.my -= 0.8f;

    in.bomb = g.bombs > 0 && g.alive_count > 18 && ((int)(g.elapsed * 5.0f) & 1) == 0;
    return in;
}

static bool title_any_input(joypad_buttons_t p)
{
    /* The title does not use the analog stick; ignore stick rest noise so an
     * untouched pad really does reach the attract-mode timeout. */
    return p.start || p.a || p.b || p.z || p.l || p.r ||
           p.d_up || p.d_down || p.d_left || p.d_right ||
           p.c_up || p.c_down || p.c_left || p.c_right;
}

static void title_handle(joypad_buttons_t pressed, float dt)
{
    g.elapsed += dt;

    if (title_any_input(pressed)) title_idle = 0.0f;
    else title_idle += dt;

    if (title_idle >= TITLE_DEMO_DELAY) {
        enter_demo();
        return;
    }

    if (pressed.d_up || pressed.c_up) {
        g.title_index = (g.title_index + 2) % 3;   /* wrap backwards */
        gw_audio_play(SFX_MENU_MOVE, 0);
        title_idle = 0.0f;
    }
    if (pressed.d_down || pressed.c_down) {
        g.title_index = (g.title_index + 1) % 3;   /* wrap forwards */
        gw_audio_play(SFX_MENU_MOVE, 0);
        title_idle = 0.0f;
    }

    if (pressed.z) {
        open_options(GS_TITLE);
        return;
    }
    if (pressed.start || pressed.a) {
        if (g.title_index == 0) start_game();
        else if (g.title_index == 1) open_ranking();
        else open_options(GS_TITLE);
    }
}

int main(void)
{
    debug_init_emulog();

    display_init(RESOLUTION_320x240, DEPTH_16_BPP, 3, GAMMA_NONE, FILTERS_RESAMPLE);
    joypad_init();
    timer_init();
    rdpq_init();
    gw_audio_init();

    bool expanded = is_memory_expanded();
    game_set_memory(expanded);

    options_defaults();
    game_init();
    save_init();
#ifdef GW_DEBUG
    int mem_size = get_memory_size();
    debugf("GW:boot state=%d save=%d best=%ld pak=%d mem=%d particles=%d\n",
           g.state, save_available(), g.best, expanded, mem_size, g.particle_cap);
    int dbg_frame = 0;
    int dbg_state = -1;
#endif

    int prev_state = g.state;

    for (;;) {
        surface_t *disp = display_get();

        joypad_poll();
        joypad_inputs_t ji = joypad_get_inputs(JOYPAD_PORT_1);
        joypad_buttons_t b = ji.btn;
        joypad_buttons_t pressed = joypad_get_buttons_pressed(JOYPAD_PORT_1);

        input_t in;
        float dz = (float)g_opts.deadzone * 0.01f;
        in.mx = (float)ji.stick_x / 70.0f;
        /* libdragon reports stick Y positive-up; screen/world Y grows down. */
        in.my = (g_opts.invert_y ? 1.0f : -1.0f) * (float)ji.stick_y / 70.0f;
        if (in.mx > 1.0f) in.mx = 1.0f;
        if (in.mx < -1.0f) in.mx = -1.0f;
        if (in.my > 1.0f) in.my = 1.0f;
        if (in.my < -1.0f) in.my = -1.0f;
        if (fabsf(in.mx) < dz) in.mx = 0;
        if (fabsf(in.my) < dz) in.my = 0;

        int ax = 0, ay = 0;
        if (b.c_right || b.d_right) ax += 1;
        if (b.c_left || b.d_left) ax -= 1;
        if (b.c_down || b.d_down) ay += 1;
        if (b.c_up || b.d_up) ay -= 1;
        in.ax = ax;
        in.ay = ay;

        in.bomb = (b.a || b.z || b.l || b.r) ? true : false;
        in.start = pressed.start ? true : false;   /* actions fire on press */
        in.restart = b.b ? true : false;

        if (g.state == GS_OPTIONS) {
            options_handle(pressed, b, 1.0f / 60.0f);
            if (g.state == GS_TITLE) {
                title_idle = 0.0f;
                g.title_index = 0;
            }
        } else if (g.demo) {
            if (pressed.start) {
                enter_title();
            } else if (g.state == GS_GAMEOVER) {
                demo_wait += 1.0f / 60.0f;
                if (demo_wait >= DEMO_RESTART_DELAY) enter_demo();
            } else {
                input_t demo_in = demo_think();
                game_update(&demo_in, 1.0f / 60.0f);
                if (g.state == GS_GAMEOVER) demo_wait = 0.0f;
            }
        } else if (g.state == GS_TITLE) {
            title_handle(pressed, 1.0f / 60.0f);
        } else if (g.state == GS_RANKING) {
            if (pressed.a || pressed.b || pressed.start) {
                g.state = GS_TITLE;
                g.title_index = 1;
                title_idle = 0.0f;
                gw_audio_play(SFX_MENU_SELECT, 0);
            }
        } else {
            game_update(&in, 1.0f / 60.0f);
            if (g.state == GS_GAMEOVER && prev_state != GS_GAMEOVER) {
                save_commit();        /* ranking was inserted at death */
                game_over_wait = 0.0f;
            }
            if (g.state == GS_GAMEOVER) {
                game_over_wait += 1.0f / 60.0f;
                if (game_over_wait >= GAME_OVER_TITLE_DELAY) enter_title();
            }
            if (g.state == GS_TITLE && prev_state != GS_TITLE) {
                title_idle = 0.0f;
                g.title_index = 0;
            }
            if (pressed.z && g.state == GS_PAUSE) open_options(GS_PAUSE);
        }
        prev_state = g.state;

#ifdef GW_DEBUG
        if (g.state != dbg_state) {
            debugf("GW:state=%d demo=%d score=%ld\n", g.state, g.demo, g.score);
            dbg_state = g.state;
        }
#endif

        gw_music_update();
        gw_audio_update();

        rdpq_attach_clear(disp, NULL);
        draw_frame();
#ifdef GW_DEBUG
        rdpq_detach_wait();
        if (dbg_frame % 240 == 60) {
            int eb = 0;
            for (int i = 0; i < MAX_ENEMY_BULLETS; i++) if (g.ebullets[i].alive) eb++;
            debugf("GW:frame=%d state=%d score=%ld lives=%d enemies=%d wave=%d theme=%d ebullets=%d\n",
                   dbg_frame, g.state, g.score, g.lives, g.alive_count,
                   g.wave, g.wave_theme, eb);
            dump_frame(disp);
        }
        dbg_frame++;
#ifndef GW_NO_DEBUG_SKIP
        if (dbg_frame == 120) {              /* debug builds may skip the title */
            g.state = 1;
            g.wave = 3;
            g.wave_theme = WAVE_BARRAGE;
            g.wave_timer = 60.0f;
            g.wave_spawn_left = 6;
            g.spawn_timer = 0;
            g.wave_banner = 2.0f;
        }
#endif
        if (dbg_frame == 150) {              /* exercise the sound path */
            sfx_push(SFX_BOMB, 0);
            sfx_push(SFX_DEATH, 0);
            for (int i = 0; i < 12; i++) sfx_push(SFX_SHOOT, i);
        }
        if (dbg_frame == 152) gw_audio_debug_dump();
        display_show(disp);
#else
        rdpq_detach_show();
#endif
    }

    return 0;
}
