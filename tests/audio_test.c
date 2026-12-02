/* Host test for the SFX voice allocator and mix budget.
 *
 * gwaudio.c is compiled with GW_AUDIO_TEST so the test can inspect the voice
 * table.  The mixer is mocked: a voice stays "playing" until the test ends it.
 */
#include "gw.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libdragon.h"

/* gwaudio.c test hooks (compiled with GW_AUDIO_TEST). */
int gw_audio_test_voice_count(void);
int gw_audio_test_voice_type(int ch);
int gw_audio_test_voice_active(int ch);
float gw_audio_test_voice_gain(int ch);
float gw_audio_test_budget(void);
void gw_audio_test_reset(void);

game_t g;
options_t g_opts;

#define MOCK_MAX 16

static bool mock_playing[MOCK_MAX];
static float mock_vol[MOCK_MAX];
static int mock_starts;

void audio_init(const int frequency, int numbuffers) { (void)frequency; (void)numbuffers; }
volatile int audio_can_write(void) { return 0; }
int audio_get_buffer_length(void) { return 0; }
short *audio_write_begin(void) { return NULL; }
void audio_write_end(void) { }
void mixer_init(int num_channels) { (void)num_channels; }
void mixer_set_vol(float vol) { (void)vol; }
void mixer_ch_set_vol(int ch, float lvol, float rvol)
{
    (void)rvol;
    if (ch >= 0 && ch < MOCK_MAX) mock_vol[ch] = lvol;
}
void mixer_ch_set_freq(int ch, float freq) { (void)ch; (void)freq; }
void mixer_ch_play(int ch, waveform_t *wave)
{
    (void)wave;
    assert(ch >= 0 && ch < MOCK_MAX);
    mock_playing[ch] = true;
    mock_starts++;
}
bool mixer_ch_playing(int ch) { return ch >= 0 && ch < MOCK_MAX && mock_playing[ch]; }
void mixer_poll(short *out, int nsamples) { (void)out; (void)nsamples; }
void *samplebuffer_append(samplebuffer_t *buf, int wlen) { (void)buf; (void)wlen; return NULL; }

static void reset_mix(void)
{
    memset(mock_playing, 0, sizeof mock_playing);
    memset(mock_vol, 0, sizeof mock_vol);
    mock_starts = 0;
    gw_audio_test_reset();
}

static int find_type(int type)
{
    for (int i = 0; i < gw_audio_test_voice_count(); i++) {
        if (gw_audio_test_voice_active(i) && gw_audio_test_voice_type(i) == type) return i;
    }
    return -1;
}

static int count_type(int type)
{
    int n = 0;
    for (int i = 0; i < gw_audio_test_voice_count(); i++) {
        if (gw_audio_test_voice_active(i) && gw_audio_test_voice_type(i) == type) n++;
    }
    return n;
}

static float active_gain(void)
{
    float sum = 0;
    for (int i = 0; i < gw_audio_test_voice_count(); i++) {
        if (gw_audio_test_voice_active(i)) sum += gw_audio_test_voice_gain(i);
    }
    return sum;
}

static void check_budget(const char *where)
{
    float sum = active_gain();
    float budget = gw_audio_test_budget();
    if (sum > budget + 1e-4f) {
        printf("FAIL %s: active gain %.4f exceeds budget %.4f\n", where, sum, budget);
        exit(1);
    }
}

int main(void)
{
    g_opts.music_volume = 100;
    g_opts.sfx_volume = 100;
    gw_audio_init();

    /* 1. Bomb + death + game-over stack is ducked below full scale, and a
     *    second bomb does not allocate another voice. */
    reset_mix();
    gw_audio_play(SFX_BOMB, 0);
    int bomb = find_type(SFX_BOMB);
    assert(bomb >= 0);
    gw_audio_play(SFX_DEATH, 0);
    int death = find_type(SFX_DEATH);
    assert(death >= 0 && death != bomb);
    gw_audio_play(SFX_GAMEOVER, 0);
    int over = find_type(SFX_GAMEOVER);
    assert(over >= 0 && over != bomb && over != death);
    check_budget("critical stack");
    assert(active_gain() <= gw_audio_test_budget() + 1e-4f);
    assert(gw_audio_test_voice_gain(bomb) < 0.38f);
    assert(gw_audio_test_voice_gain(death) < 0.38f);

    int starts = mock_starts;
    gw_audio_play(SFX_BOMB, 0);
    assert(mock_starts == starts);
    assert(count_type(SFX_BOMB) == 1);

    /* 2. A long burst of shots/kills must not cut the bomb or death voice. */
    for (int i = 0; i < 200; i++) {
        gw_audio_play((i & 1) ? SFX_SHOOT : SFX_KILL, i);
        check_budget("burst");
    }
    assert(gw_audio_test_voice_active(bomb));
    assert(gw_audio_test_voice_type(bomb) == SFX_BOMB);
    assert(gw_audio_test_voice_active(death));
    assert(gw_audio_test_voice_type(death) == SFX_DEATH);
    assert(gw_audio_test_voice_active(over));
    assert(gw_audio_test_voice_type(over) == SFX_GAMEOVER);

    /* 3. With every channel full of low sounds, a bomb steals one and the
     *    death sound still gets a protected voice. */
    reset_mix();
    for (int i = 0; i < gw_audio_test_voice_count(); i++) gw_audio_play(SFX_SHOOT, i);
    assert(count_type(SFX_SHOOT) == gw_audio_test_voice_count());
    check_budget("full of shots");
    gw_audio_play(SFX_BOMB, 0);
    assert(count_type(SFX_BOMB) == 1);
    assert(count_type(SFX_SHOOT) == gw_audio_test_voice_count() - 1);
    check_budget("bomb steals shot");
    gw_audio_play(SFX_DEATH, 0);
    assert(count_type(SFX_DEATH) == 1);
    check_budget("death steals shot");
    bomb = find_type(SFX_BOMB);
    death = find_type(SFX_DEATH);
    for (int i = 0; i < 300; i++) {
        gw_audio_play(SFX_SHOOT, i);
        check_budget("rapid fire after bomb");
    }
    assert(gw_audio_test_voice_active(bomb) && gw_audio_test_voice_type(bomb) == SFX_BOMB);
    assert(gw_audio_test_voice_active(death) && gw_audio_test_voice_type(death) == SFX_DEATH);

    /* 4. Low-priority sounds never cut mid-priority ones, and a critical
     *    sound can cut a mid voice when no low voice is left. */
    reset_mix();
    gw_audio_play(SFX_EXTRA, 0);
    int extra = find_type(SFX_EXTRA);
    assert(extra >= 0);
    for (int i = 0; i < 50; i++) gw_audio_play(SFX_SHOOT, i);
    assert(gw_audio_test_voice_active(extra) && gw_audio_test_voice_type(extra) == SFX_EXTRA);
    for (int i = 0; i < gw_audio_test_voice_count(); i++) gw_audio_play(SFX_EXTRA, i);
    starts = mock_starts;
    gw_audio_play(SFX_SHOOT, 0);
    assert(mock_starts == starts);       /* nothing lower to steal: drop */
    gw_audio_play(SFX_BOMB, 0);
    assert(count_type(SFX_BOMB) == 1);
    assert(count_type(SFX_EXTRA) == gw_audio_test_voice_count() - 1);
    check_budget("bomb cuts mid");

    printf("audio allocator tests passed\n");
    return 0;
}
