/* Geo Grid (N64) - sound effects and background music.
 *
 * Every sound effect is synthesised once into a small 22 kHz mono PCM table at
 * boot, then played through libdragon's RSP mixer (precomputed audio keeps the
 * CPU free during play). Gameplay events arrive via the queue in game_t; menu
 * sounds are triggered directly from main.c.
 *
 * The three music tracks are streamed from WAV64 files in the ROM filesystem
 * on one dedicated mixer channel. They run at the mixer's own 22 kHz so the
 * console never has to resample them, and ADPCM decoding is cheap enough to
 * leave the RSP free for gameplay effects.
 */
#include <libdragon.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gw.h"

#define AUDIO_RATE 22050
#define GW_VOICES  10
#define GW_MUSIC_CH GW_VOICES   /* music gets its own channel after the SFX */

/* The mixer sums every voice, so keep the active gains under 1.0.  Base
 * gains are low enough for a normal mix; the budget below ducks the whole
 * bus when a burst (bomb + death + rapid fire) would otherwise add up.
 * Music has its own share on top of the effects budget. */
#define GW_MIX_BUDGET 0.62f

/* Music sits under the effects: loud enough to carry the game, quiet enough
 * that shots and bombs stay readable. The music option scales this base, so
 * the two buses are independent. */
#define MUSIC_GAIN     0.34f
#define MUSIC_FADE_OUT 0.30f
#define MUSIC_FADE_IN  0.20f

enum { VOICE_LOW = 0, VOICE_MID = 1, VOICE_CRIT = 2 };

static int16_t *sfx_pcm[SFX_COUNT];
static int sfx_len[SFX_COUNT];
static bool audio_ready;

typedef struct {
    waveform_t wave;
    int type;
    int len;
} voice_t;

static voice_t voices[GW_VOICES];
static float voice_gain[GW_VOICES];
static uint8_t voice_prio[GW_VOICES];
static uint32_t voice_serial[GW_VOICES];
static uint32_t serial_next;
static float sfx_scale = 1.0f;   /* SFX volume option, applied to every voice */

static const uint8_t priority[SFX_COUNT] = {
    [SFX_SHOOT] = VOICE_LOW,
    [SFX_HIT] = VOICE_LOW,
    [SFX_KILL] = VOICE_LOW,
    [SFX_BOMB] = VOICE_CRIT,
    [SFX_DEATH] = VOICE_CRIT,
    [SFX_MULT] = VOICE_MID,
    [SFX_EXTRA] = VOICE_MID,
    [SFX_GAMEOVER] = VOICE_CRIT,
    [SFX_MENU_MOVE] = VOICE_LOW,
    [SFX_MENU_SELECT] = VOICE_LOW,
    [SFX_PAUSE] = VOICE_LOW,
    [SFX_ESHOOT] = VOICE_LOW,
    [SFX_UPGRADE] = VOICE_MID,
};

static const float gain[SFX_COUNT] = {
    [SFX_SHOOT] = 0.16f,
    [SFX_HIT] = 0.09f,
    [SFX_KILL] = 0.20f,
    [SFX_BOMB] = 0.38f,
    [SFX_DEATH] = 0.38f,
    [SFX_MULT] = 0.16f,
    [SFX_EXTRA] = 0.24f,
    [SFX_GAMEOVER] = 0.32f,
    [SFX_MENU_MOVE] = 0.14f,
    [SFX_MENU_SELECT] = 0.16f,
    [SFX_PAUSE] = 0.12f,
    [SFX_ESHOOT] = 0.13f,
    [SFX_UPGRADE] = 0.21f,
};

/* ------------------------------------------------------------- synthesis */
static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static float noise1(int i)
{
    return (float)(hash32((uint32_t)i * 0x9E3779B9u + 0x51ED270Bu) & 0xFFFF) / 32768.0f - 1.0f;
}

static int16_t clamp16(float v)
{
    int x = (int)(v * 32767.0f);
    if (x > 32767) x = 32767;
    if (x < -32768) x = -32768;
    return (int16_t)x;
}

static int16_t *new_buf(int n)
{
    int16_t *p = (int16_t *)malloc((size_t)n * sizeof(int16_t));
    if (p) memset(p, 0, (size_t)n * sizeof(int16_t));
    return p;
}

static void gen_shoot(void)
{
    int n = (int)(AUDIO_RATE * 0.10f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = 1600.0f - 12000.0f * t;
        if (f < 380.0f) f = 380.0f;
        ph += 6.2831853f * f / AUDIO_RATE;
        float env = expf(-t * 32.0f);
        float s = sinf(ph) * 0.62f + sinf(ph * 2.03f) * 0.16f;
        s += noise1(i) * expf(-t * 220.0f) * 0.55f;
        p[i] = clamp16(s * env * 0.80f);
    }
    sfx_pcm[SFX_SHOOT] = p;
    sfx_len[SFX_SHOOT] = n;
}

static void gen_hit(void)
{
    int n = (int)(AUDIO_RATE * 0.06f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        ph += 6.2831853f * 520.0f / AUDIO_RATE;
        float env = expf(-t * 95.0f);
        float s = noise1(i + 900) * 0.55f + sinf(ph) * 0.30f;
        p[i] = clamp16(s * env * 0.75f);
    }
    sfx_pcm[SFX_HIT] = p;
    sfx_len[SFX_HIT] = n;
}

static void gen_kill(void)
{
    int n = (int)(AUDIO_RATE * 0.18f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = 880.0f - 4100.0f * t;
        if (f < 120.0f) f = 120.0f;
        ph += 6.2831853f * f / AUDIO_RATE;
        float env = expf(-t * 13.0f);
        float s = sinf(ph) * 0.55f + sinf(ph * 1.51f) * 0.20f;
        s += noise1(i + 33) * expf(-t * 45.0f) * 0.35f;
        p[i] = clamp16(s * env * 0.85f);
    }
    sfx_pcm[SFX_KILL] = p;
    sfx_len[SFX_KILL] = n;
}

static void gen_bomb(void)
{
    int n = (int)(AUDIO_RATE * 0.75f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0, ph2 = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = 130.0f - 130.0f * (t / 0.75f);
        if (f < 32.0f) f = 32.0f;
        ph += 6.2831853f * f / AUDIO_RATE;
        ph2 += 6.2831853f * (f * 0.5f) / AUDIO_RATE;
        float env = expf(-t * 3.4f);
        float s = sinf(ph) * 0.60f + sinf(ph2) * 0.30f;
        s += noise1(i + 77) * expf(-t * 8.0f) * 0.25f;
        p[i] = clamp16(s * env * 0.95f);
    }
    sfx_pcm[SFX_BOMB] = p;
    sfx_len[SFX_BOMB] = n;
}

static void gen_death(void)
{
    int n = (int)(AUDIO_RATE * 1.10f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0, ph2 = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = 440.0f - 360.0f * (t / 1.10f);
        if (f < 48.0f) f = 48.0f;
        ph += 6.2831853f * f / AUDIO_RATE;
        ph2 += 6.2831853f * (f * 1.06f) / AUDIO_RATE;
        float env = expf(-t * 2.6f);
        float s = sinf(ph) * 0.45f + sinf(ph2) * 0.35f;
        s += noise1(i + 501) * expf(-t * 5.0f) * 0.30f;
        p[i] = clamp16(s * env * 0.95f);
    }
    sfx_pcm[SFX_DEATH] = p;
    sfx_len[SFX_DEATH] = n;
}

static void gen_mult(void)
{
    int n = (int)(AUDIO_RATE * 0.22f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = (t < 0.07f) ? 880.0f : 1320.0f;
        ph += 6.2831853f * f / AUDIO_RATE;
        float env = expf(-t * 9.0f);
        p[i] = clamp16(sinf(ph) * 0.45f * env);
    }
    sfx_pcm[SFX_MULT] = p;
    sfx_len[SFX_MULT] = n;
}

static void gen_upgrade(void)
{
    int n = (int)(AUDIO_RATE * 0.38f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0, ph2 = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = 420.0f + 900.0f * (t / 0.38f);
        ph += 6.2831853f * f / AUDIO_RATE;
        ph2 += 6.2831853f * f * 1.5f / AUDIO_RATE;
        float env = (1.0f - expf(-t * 90.0f)) * expf(-t * 4.2f);
        if (t > 0.30f) {
            float fade = (0.38f - t) * 12.5f;
            if (fade < env) env = fade;
        }
        p[i] = clamp16((sinf(ph) * 0.34f + sinf(ph2) * 0.13f) * env);
    }
    sfx_pcm[SFX_UPGRADE] = p;
    sfx_len[SFX_UPGRADE] = n;
}

static void gen_extra(void)
{
    int n = (int)(AUDIO_RATE * 0.50f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    static const float notes[3] = { 660.0f, 880.0f, 1320.0f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        int k = (int)(t / 0.14f);
        if (k > 2) k = 2;
        float f = notes[k];
        ph += 6.2831853f * f / AUDIO_RATE;
        float env = expf(-(t - (float)k * 0.14f) * 16.0f) * expf(-t * 2.0f);
        p[i] = clamp16(sinf(ph) * 0.42f * env);
    }
    sfx_pcm[SFX_EXTRA] = p;
    sfx_len[SFX_EXTRA] = n;
}

static void gen_gameover(void)
{
    int n = (int)(AUDIO_RATE * 1.20f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0, drone = 0;
    static const float notes[4] = { 392.0f, 330.0f, 262.0f, 196.0f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        int k = (int)(t / 0.28f);
        if (k > 3) k = 3;
        float f = notes[k];
        ph += 6.2831853f * f / AUDIO_RATE;
        drone += 6.2831853f * 98.0f / AUDIO_RATE;
        float env = expf(-t * 1.6f);
        float s = sinf(ph) * 0.42f + sinf(drone) * 0.22f;
        p[i] = clamp16(s * env * 0.95f);
    }
    sfx_pcm[SFX_GAMEOVER] = p;
    sfx_len[SFX_GAMEOVER] = n;
}

static void gen_menu_move(void)
{
    int n = (int)(AUDIO_RATE * 0.05f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        ph += 6.2831853f * 700.0f / AUDIO_RATE;
        p[i] = clamp16(sinf(ph) * 0.35f * expf(-t * 55.0f));
    }
    sfx_pcm[SFX_MENU_MOVE] = p;
    sfx_len[SFX_MENU_MOVE] = n;
}

static void gen_menu_select(void)
{
    int n = (int)(AUDIO_RATE * 0.11f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = (t < 0.05f) ? 1000.0f : 1500.0f;
        ph += 6.2831853f * f / AUDIO_RATE;
        p[i] = clamp16(sinf(ph) * 0.38f * expf(-t * 30.0f));
    }
    sfx_pcm[SFX_MENU_SELECT] = p;
    sfx_len[SFX_MENU_SELECT] = n;
}

static void gen_es_shoot(void)
{
    int n = (int)(AUDIO_RATE * 0.09f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = 540.0f - 3600.0f * t;
        if (f < 150.0f) f = 150.0f;
        ph += 6.2831853f * f / AUDIO_RATE;
        float env = expf(-t * 28.0f);
        float s = sinf(ph) * 0.45f + sinf(ph * 2.7f) * 0.15f;
        s += noise1(i + 1200) * expf(-t * 90.0f) * 0.20f;
        p[i] = clamp16(s * env * 0.75f);
    }
    sfx_pcm[SFX_ESHOOT] = p;
    sfx_len[SFX_ESHOOT] = n;
}

static void gen_pause(void)
{
    int n = (int)(AUDIO_RATE * 0.12f);
    int16_t *p = new_buf(n);
    if (!p) return;
    float ph = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / AUDIO_RATE;
        float f = 620.0f - 2600.0f * t;
        ph += 6.2831853f * f / AUDIO_RATE;
        p[i] = clamp16(sinf(ph) * 0.32f * expf(-t * 26.0f));
    }
    sfx_pcm[SFX_PAUSE] = p;
    sfx_len[SFX_PAUSE] = n;
}

/* ---------------------------------------------------------------- music */
#ifdef GW_AUDIO_TEST
/* The host allocator test links no ROM filesystem; music stays out of it. */
static void music_init(void) { }
void gw_music_update(void) { }
#else
enum { GW_MUSIC_CHROME = 0, GW_MUSIC_NEON, GW_MUSIC_PIXEL, GW_MUSIC_TRACKS };

static const char *music_file[GW_MUSIC_TRACKS] = {
    "rom:/chrome_alley.wav64",     /* title, ranking, options */
    "rom:/neon_overdrive.wav64",   /* gameplay A */
    "rom:/pixel_overdrive.wav64",  /* gameplay B, attract mode */
};

static wav64_t music_wav[GW_MUSIC_TRACKS];
static bool music_open[GW_MUSIC_TRACKS];
static bool music_ready;
static int music_cur = -1;          /* track on the music channel, -1 = none */
static int music_run_track = GW_MUSIC_NEON;
static int music_last_state = -1;
static float music_level;           /* fade envelope, 0..1 */

static void music_init(void)
{
    if (dfs_init(DFS_DEFAULT_LOCATION) != DFS_ESUCCESS) {
#ifdef GW_DEBUG
        debugf("MUSIC:no dfs image\n");
#endif
        return;
    }

    for (int i = 0; i < GW_MUSIC_TRACKS; i++) {
        wav64_open(&music_wav[i], music_file[i]);
        wav64_set_loop(&music_wav[i], true);
        music_open[i] = true;
    }
    music_ready = true;
#ifdef GW_DEBUG
    debugf("MUSIC:ready tracks=%d rate=%d\n", GW_MUSIC_TRACKS,
           (int)music_wav[0].wave.frequency);
#endif
}

/* Which track belongs to the current screen.  Options opened from the pause
 * menu keep the run's music; options opened from the title use menu music. */
static int music_track_for_state(void)
{
    if (g.state == GS_TITLE || g.state == GS_RANKING) return GW_MUSIC_CHROME;
    if (g.state == GS_OPTIONS)
        return (g.menu_return == GS_PAUSE) ? music_run_track : GW_MUSIC_CHROME;
    if (g.demo) return GW_MUSIC_PIXEL;
    return music_run_track;
}

static void music_switch(int track)
{
    if (track < 0 || track >= GW_MUSIC_TRACKS || !music_open[track]) return;
    if (music_cur >= 0) mixer_ch_stop(GW_MUSIC_CH);
    wav64_play(&music_wav[track], GW_MUSIC_CH);
    mixer_ch_set_vol(GW_MUSIC_CH, 0.0f, 0.0f);
    music_cur = track;
    music_level = 0.0f;
#ifdef GW_DEBUG
    debugf("MUSIC:track=%d\n", track);
#endif
}

void gw_music_update(void)
{
    if (!music_ready) return;

    /* Each new run alternates between the two gameplay tracks, so both get
     * heard without restarting the game.  Demo runs keep a fixed track. */
    if (g.state == GS_PLAY && music_last_state != GS_PLAY && !g.demo) {
        music_run_track = (music_run_track == GW_MUSIC_NEON)
                          ? GW_MUSIC_PIXEL : GW_MUSIC_NEON;
    }
    music_last_state = g.state;

    int want = music_track_for_state();
    float dt = 1.0f / 60.0f;

    if (want != music_cur) {
        if (music_cur < 0) {
            music_switch(want);
        } else {
            music_level -= dt / MUSIC_FADE_OUT;
            if (music_level <= 0.0f) music_switch(want);
        }
    } else if (music_level < 1.0f) {
        music_level += dt / MUSIC_FADE_IN;
    }
    if (music_level < 0.0f) music_level = 0.0f;
    if (music_level > 1.0f) music_level = 1.0f;

    float v = MUSIC_GAIN * music_level * (float)g_opts.music_volume / 100.0f;
    mixer_ch_set_vol(GW_MUSIC_CH, v, v);
}
#endif

/* ------------------------------------------------------------- playback */
static void pcm_read(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking)
{
    (void)seeking;
    voice_t *v = (voice_t *)ctx;
    int16_t *out = (int16_t *)samplebuffer_append(sbuf, wlen);
    const int16_t *src = sfx_pcm[v->type];

    for (int i = 0; i < wlen; i++) {
        int p = wpos + i;
        out[i] = (src && p >= 0 && p < v->len) ? src[p] : 0;
    }
}

static bool voice_active(int ch)
{
    return mixer_ch_playing(ch) != 0;
}

static bool already_playing(int type)
{
    for (int i = 0; i < GW_VOICES; i++) {
        if (voice_active(i) && voices[i].type == type) return true;
    }
    return false;
}

/* Steal the oldest voice that is allowed to be cut.  Low sounds may only cut
 * low sounds, mid sounds may only cut low sounds, and critical sounds (bomb,
 * death, game-over) may cut low or mid sounds.  Critical voices are never
 * victims, so a bomb or death always plays out. */
static int pick_channel(int type)
{
    int want = priority[type];
    int best = -1;
    int best_prio = 255;
    uint32_t best_serial = 0;

    for (int i = 0; i < GW_VOICES; i++) {
        if (!voice_active(i)) continue;
        int p = voice_prio[i];
        if (want == VOICE_CRIT) {
            if (p == VOICE_CRIT) continue;
        } else if (p != VOICE_LOW) {
            continue;
        }
        if (best < 0 || p < best_prio ||
            (p == best_prio && voice_serial[i] < best_serial)) {
            best = i;
            best_prio = p;
            best_serial = voice_serial[i];
        }
    }
#ifdef GW_DEBUG
    if (best >= 0)
        debugf("AUDIO:steal new=%d victim=%d victim_prio=%d\n",
               type, voices[best].type, best_prio);
#endif
    return best;
}

static float voice_weight(int prio)
{
    if (prio == VOICE_CRIT) return 4.0f;
    if (prio == VOICE_MID) return 2.0f;
    return 1.0f;
}

/* Split the mix budget by priority instead of ducking blindly: critical
 * sounds keep roughly four times the gain of a shot, and every voice is
 * capped at its base gain, so the active sum never exceeds GW_MIX_BUDGET. */
static void rebalance_mix(int new_ch)
{
    float total = 0;
    for (int i = 0; i < GW_VOICES; i++) {
        if (i == new_ch || voice_active(i)) total += voice_weight(voice_prio[i]);
    }
    if (total <= 0) return;

    for (int i = 0; i < GW_VOICES; i++) {
        if (i != new_ch && !voice_active(i)) continue;
        float share = GW_MIX_BUDGET * voice_weight(voice_prio[i]) / total;
        float g = gain[voices[i].type];
        if (g > share) g = share;
        voice_gain[i] = g;
        float v = g * sfx_scale;
        mixer_ch_set_vol(i, v, v);
    }
}

void gw_audio_play(int type, int arg)
{
    if (!audio_ready || type <= 0 || type >= SFX_COUNT) return;
    if (!sfx_pcm[type] || g_opts.sfx_volume <= 0) return;

    /* One bomb / death / game-over at a time: retriggering would only add
     * level without adding information. */
    if (priority[type] == VOICE_CRIT && already_playing(type)) return;

    int ch = -1;
    for (int i = 0; i < GW_VOICES; i++) {
        if (!voice_active(i)) { ch = i; break; }
    }
    if (ch < 0) ch = pick_channel(type);
    if (ch < 0) {
#ifdef GW_DEBUG
        debugf("AUDIO:drop type=%d (all voices protected)\n", type);
#endif
        return;
    }

    voice_t *v = &voices[ch];
    v->type = type;
    v->len = sfx_len[type];
    v->wave.name = "gw-sfx";
    v->wave.bits = 16;
    v->wave.channels = 1;
    v->wave.frequency = AUDIO_RATE;
    v->wave.len = v->len;
    v->wave.loop_len = 0;
    v->wave.read = pcm_read;
    v->wave.ctx = v;

    voice_prio[ch] = priority[type];
    voice_serial[ch] = ++serial_next;

    mixer_ch_play(ch, &v->wave);

    /* a few percent of detune keeps repeated shots from becoming a drone */
    if (arg) {
        mixer_ch_set_freq(ch, AUDIO_RATE * (0.94f + 0.0018f * (float)(arg & 31)));
    }

    rebalance_mix(ch);

#ifdef GW_DEBUG
    static int dbg_plays;
    if (dbg_plays < 24) {
        debugf("AUDIO:play type=%d arg=%d\n", type, arg);
        dbg_plays++;
    }
#endif
}

void gw_audio_init(void)
{
    gen_shoot();
    gen_hit();
    gen_kill();
    gen_bomb();
    gen_death();
    gen_mult();
    gen_extra();
    gen_gameover();
    gen_menu_move();
    gen_menu_select();
    gen_pause();
    gen_es_shoot();
    gen_upgrade();

    audio_init(AUDIO_RATE, 4);
    mixer_init(GW_VOICES + 1);   /* effects + one music channel */
    music_init();
    audio_ready = true;
#ifdef GW_DEBUG
    int n = 0;
    for (int i = 0; i < SFX_COUNT; i++) if (sfx_pcm[i]) n++;
    debugf("AUDIO:init rate=%d voices=%d sounds=%d\n", AUDIO_RATE, GW_VOICES, n);
#endif
}

#ifdef GW_DEBUG
void gw_audio_debug_dump(void)
{
    for (int i = 0; i < GW_VOICES; i++) {
        debugf("AUDIO:voice ch=%d type=%d prio=%d active=%d gain=%d%%\n",
               i, voices[i].type, voice_prio[i], voice_active(i),
               (int)(voice_gain[i] * 100.0f));
    }
}
#endif

#ifdef GW_AUDIO_TEST
/* Hooks for the host allocator test; not compiled into the ROM. */
int gw_audio_test_voice_count(void) { return GW_VOICES; }
int gw_audio_test_voice_type(int ch) { return (ch >= 0 && ch < GW_VOICES) ? voices[ch].type : 0; }
int gw_audio_test_voice_active(int ch) { return (ch >= 0 && ch < GW_VOICES) ? voice_active(ch) : 0; }
int gw_audio_test_voice_priority(int ch) { return (ch >= 0 && ch < GW_VOICES) ? voice_prio[ch] : -1; }
float gw_audio_test_voice_gain(int ch) { return (ch >= 0 && ch < GW_VOICES) ? voice_gain[ch] : 0.0f; }
float gw_audio_test_budget(void) { return GW_MIX_BUDGET; }
void gw_audio_test_reset(void)
{
    for (int i = 0; i < GW_VOICES; i++) {
        voices[i].type = 0;
        voice_gain[i] = 0;
        voice_prio[i] = VOICE_LOW;
        voice_serial[i] = 0;
    }
    serial_next = 0;
}
#endif

void gw_audio_update(void)
{
    if (!audio_ready) return;

    /* The effects bus follows its own option, so lowering it never touches
     * the music channel. Voices already playing follow the change too. */
    float scale = (float)g_opts.sfx_volume / 100.0f;
    if (scale != sfx_scale) {
        sfx_scale = scale;
        for (int i = 0; i < GW_VOICES; i++) {
            if (!voice_active(i)) continue;
            float v = voice_gain[i] * sfx_scale;
            mixer_ch_set_vol(i, v, v);
        }
    }

    while (g.sfx_tail != g.sfx_head) {
        sfx_event_t ev = g.sfx_q[g.sfx_tail];
        g.sfx_tail = (uint8_t)((g.sfx_tail + 1) % SFX_QUEUE_LEN);
        gw_audio_play(ev.type, ev.arg);
    }

    for (int i = 0; i < 3 && audio_can_write(); i++) {
        short *buf = audio_write_begin();
        int n = audio_get_buffer_length();
        if (n & 1) n--;
        mixer_poll(buf, n);
        audio_write_end();
    }
}
