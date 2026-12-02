/* Geo Grid (N64) - shared types and constants.
 *
 * Constants come from the game design document: 3 lives / 3 bombs,
 * +1 life per 75,000, +1 bomb per 100,000, weapon upgrades every 10,000,
 * kill-chain multiplier capped at x10, 8 enemy archetypes.
 *
 * 1 design unit (su) = 10 px. Arena is 1.25 screens wide, 1.20 tall.
 */
#ifndef GW_H
#define GW_H

#include <stdint.h>
#include <stdbool.h>

#include "savefmt.h"

#define SCREEN_W 320
#define SCREEN_H 240

#define WORLD_W 400.0f
#define WORLD_H 300.0f
#define CAMERA_OVERSCAN 36.0f   /* void shown past the arena walls */

#define MAX_ENEMIES   160
#define MAX_BULLETS   96
#define MAX_ENEMY_BULLETS 64
#define MAX_PARTICLES 1200   /* expanded pool; base hardware uses 400 */
#define MAX_IMPULSES  8
#define MAX_TRAIL     14

#define SOFT_CAP 90
#define HARD_CAP 140

#define PLAYER_SPEED    100.0f /* 10 su/s */
#define PLAYER_HITBOX   3.0f
#define BULLET_SPEED    280.0f /* 28 su/s */
#define BULLET_LIFE     1.1f
#define FIRE_INTERVAL   (1.0f / 7.0f)
#define SPAWN_SAFE_DIST 40.0f  /* 4 su: no director spawn inside this radius */
#define SPAWN_TELEGRAPH 0.35f  /* edge-entry warning before an enemy is active */

typedef enum {
    E_NONE = 0,
    E_WANDER,
    E_GRUNT,
    E_WEAVER,
    E_SPINNER,
    E_TINY,
    E_WELL,
    E_PROTON,
    E_SNAKE,
    E_REPULSOR,
    E_SHOOTER
} etype_t;

typedef struct {
    etype_t type;
    bool alive;
    float x, y, vx, vy;
    float speed, radius;
    float angle;    /* facing */
    float timer;       /* behaviour timer */
    float aux;         /* dodge cooldown / orbit phase / well age */
    float spawn_timer; /* >0: edge-entry telegraph, inert and non-lethal */
    int hp;
    int eaten;      /* gravity well payload */
    bool armed;     /* gravity well opened */
    float trail_x[MAX_TRAIL], trail_y[MAX_TRAIL];
    int trail_n;
    float trail_timer;
} enemy_t;

typedef struct {
    bool alive;
    float x, y, vx, vy;
    float life;
    float radius;
} bullet_t;

typedef struct {
    bool alive;
    float x, y, vx, vy;
    float life;
    float radius;
} enemy_bullet_t;

typedef struct {
    bool alive;
    float x, y, vx, vy;
    float life, maxlife;
    float size;
    uint8_t r, g, b;
} particle_t;

typedef struct {
    float x, y;
    float amp;
    float radius;
    float age, life;
} impulse_t;

typedef struct {
    bool invert_y;  /* invert analog stick Y */
    int deadzone;   /* percent, 0..30 */
    int shake;      /* screen shake percent, 0..100 */
    int flash;      /* full-screen flash percent, 0..100 */
    int music_volume;   /* music bus percent, 0..100 */
    int sfx_volume;     /* effects bus percent, 0..100 */
} options_t;

/* Wave themes picked by the director; each biases the enemy mix. */
enum {
    WAVE_RUSH = 0, WAVE_SWARM, WAVE_BARRAGE,
    WAVE_SERPENTS, WAVE_SIEGE, WAVE_MIXED, WAVE_THEME_COUNT
};

const char *wave_theme_name(int theme);

/* Sound events, queued by the simulation and drained by the audio module. */
enum {
    SFX_SHOOT = 1, SFX_HIT, SFX_KILL, SFX_BOMB, SFX_DEATH,
    SFX_MULT, SFX_EXTRA, SFX_GAMEOVER, SFX_MENU_MOVE,
    SFX_MENU_SELECT, SFX_PAUSE, SFX_ESHOOT, SFX_UPGRADE, SFX_COUNT
};

#define SFX_QUEUE_LEN 32

typedef struct {
    uint8_t type;
    uint8_t arg;
} sfx_event_t;

typedef struct {
    float mx, my;   /* move axis, -1..1 */
    int ax, ay;     /* aim direction, -1/0/1 */
    bool bomb;
    bool start;
    bool restart;
} input_t;

/* Top-level screens. */
enum {
    GS_TITLE = 0,
    GS_PLAY = 1,
    GS_PAUSE = 2,
    GS_GAMEOVER = 3,
    GS_OPTIONS = 4,
    GS_DEMO = 5,
    GS_RANKING = 6
};

typedef struct {
    /* player */
    float px, py, pvx, pvy;
    float aimx, aimy;
    int lives, bombs;
    float invuln;
    float respawn_timer;
    bool dead;

    /* camera */
    float camx, camy;

    /* economy */
    long score;
    long best;
    long rank[GW_SAVE_RANKS];  /* persisted top runs, best first */
    int rank_pos;              /* this run's 1-based place, 0 = not ranked */
    int kills;
    int mult;
    long next_life, next_bomb;
    long weapon_base;
    int weapon_tier;   /* 0 base, 1 spread, 2 rapid */
    float weapon_up;   /* HUD flash after a weapon tier change */

    /* firing */
    float fire_timer;
    float bomb_lockout;

    /* world */
    enemy_t enemies[MAX_ENEMIES];
    bullet_t bullets[MAX_BULLETS];
    enemy_bullet_t ebullets[MAX_ENEMY_BULLETS];
    particle_t *particles;   /* heap pool sized by the Expansion Pak */
    int particle_cap;
    impulse_t impulses[MAX_IMPULSES];

    /* director */
    float spawn_timer;
    float elapsed;
    int wave;
    int wave_theme;
    int wave_spawn_left;
    float wave_timer;
    float wave_banner;

    /* fx + state */
    float shake;
    float flash;
    int state;          /* GS_TITLE, GS_PLAY, GS_PAUSE, GS_GAMEOVER, GS_OPTIONS, GS_DEMO, GS_RANKING */
    int title_index;    /* title menu selection */
    int menu_index;     /* options screen selection */
    int menu_return;    /* state to restore when options closes */
    bool demo;          /* attract-mode run: never update best/save */

    /* sound event ring */
    sfx_event_t sfx_q[SFX_QUEUE_LEN];
    uint8_t sfx_head, sfx_tail;
    int alive_count;
} game_t;

extern game_t g;
extern options_t g_opts;
extern bool g_expanded;

/* Must be called before game_init(); sizes the effect pool for the RAM pak. */
void game_set_memory(bool expanded);

void game_init(void);
void game_update(const input_t *in, float dt);
void options_defaults(void);
void options_adjust(int row, int delta);
void sfx_push(int type, int arg);

/* Insert the finished run into the ranking table (never for demo runs). */
void score_record_run(void);

/* Audio (precomputed SFX through libdragon's RSP mixer, streamed music). */
void gw_audio_init(void);
void gw_audio_update(void);
void gw_music_update(void);
void gw_audio_play(int type, int arg);
#ifdef GW_DEBUG
void gw_audio_debug_dump(void);
#endif

/* Persistent ranking + options (EEPROM when a save device answers). */
void save_init(void);
void save_commit(void);
void save_settings(void);
bool save_available(void);

#endif
