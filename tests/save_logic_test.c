/* Host test: save.c load/commit/ranking/options/migration/fallback against a
 * mock EEPROM. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <libdragon.h>   /* stub in tests/stub: EEPROM API */

#include "gw.h"
#include "savefmt.h"

static uint8_t mock[512];   /* 64 blocks x 8 bytes = 4kbit EEPROM */
static int present = 1;
static int writes;
static int mock_fail;       /* write lands but reads back wrong */

eeprom_type_t eeprom_present(void) { return present ? EEPROM_4K : EEPROM_NONE; }
size_t eeprom_total_blocks(void) { return present ? 64 : 0; }
void eeprom_read(uint8_t block, uint8_t *dest) { memcpy(dest, mock + block * 8, 8); }
uint8_t eeprom_write(uint8_t block, const uint8_t *src)
{
    uint8_t tmp[8];
    memcpy(tmp, src, 8);
    if (mock_fail) tmp[0] ^= 0xFF;
    memcpy(mock + block * 8, tmp, 8);
    writes++;
    return 0;
}

static gw_save_t stored(void)
{
    uint8_t b[GW_SAVE_BYTES];
    size_t start = (size_t)(64 - GW_SAVE_BLOCKS) * 8;
    memcpy(b, mock + start, GW_SAVE_BYTES);
    gw_save_t r;
    assert(gw_save_decode(b, &r));
    return r;
}

static void expect_rank(const gw_save_t *r, int i, long want)
{
    if (r->rank[i] != want) {
        printf("rank[%d] = %ld, want %ld\n", i, r->rank[i], want);
        assert(0);
    }
}

int main(void)
{
    memset(mock, 0xFF, sizeof mock);   /* blank / foreign EEPROM */
    options_defaults();
    game_init();
    save_init();
    assert(save_available());
    assert(g.best == 0);
    for (int i = 0; i < GW_SAVE_RANKS; i++) assert(g.rank[i] == 0);
    assert(g_opts.deadzone == 12 && g_opts.shake == 100);
    assert(g_opts.flash == 100 && g_opts.music_volume == 100);
    assert(g_opts.sfx_volume == 100);

    /* A death inserts the run into the table; demo runs never do. */
    g.score = 1200;
    score_record_run();
    assert(g.rank[0] == 1200 && g.best == 1200 && g.rank_pos == 1);

    g.score = 500;
    score_record_run();
    assert(g.rank[0] == 1200 && g.rank[1] == 500 && g.rank_pos == 2);

    g.score = 900;
    score_record_run();
    assert(g.rank[0] == 1200 && g.rank[1] == 900 && g.rank[2] == 500);
    assert(g.rank_pos == 2 && g.best == 1200);

    g.score = 40000000;
    score_record_run();
    assert(g.rank[0] == 40000000 && g.rank[1] == 1200 && g.rank_pos == 1);

    g.score = 100;
    score_record_run();
    g.score = 50;
    score_record_run();                /* below the table: not ranked */
    assert(g.rank_pos == 0 && g.rank[4] == 100);

    g.demo = true;
    g.score = 777777;
    score_record_run();
    assert(g.rank_pos == 0 && g.rank[0] == 40000000);
    g.demo = false;

    /* Saving the ranking persists the whole table and the options. */
    g_opts.invert_y = true;
    g_opts.deadzone = 20;
    g_opts.shake = 50;
    g_opts.flash = 0;
    g_opts.music_volume = 80;
    g_opts.sfx_volume = 65;
    save_settings();
    assert(writes == GW_SAVE_BLOCKS);  /* record spans four blocks */

    gw_save_t r = stored();
    expect_rank(&r, 0, 40000000);
    expect_rank(&r, 1, 1200);
    expect_rank(&r, 2, 900);
    expect_rank(&r, 3, 500);
    expect_rank(&r, 4, 100);
    assert(r.invert_y);
    assert(r.deadzone == 20 && r.shake == 50 && r.flash == 0);
    assert(r.music_volume == 80 && r.sfx_volume == 65);

    save_settings();                   /* unchanged: no extra writes */
    assert(writes == GW_SAVE_BLOCKS);

    game_init();                       /* restart keeps the ranking */
    assert(g.best == 40000000 && g.rank[0] == 40000000 && g.rank[4] == 100);

    save_init();                       /* power cycle: reload record */
    assert(save_available());
    assert(g.best == 40000000 && g.rank[0] == 40000000 && g.rank[4] == 100);
    assert(g_opts.invert_y && g_opts.deadzone == 20);
    assert(g_opts.shake == 50 && g_opts.flash == 0);
    assert(g_opts.music_volume == 80 && g_opts.sfx_volume == 65);

    /* Auto-save on death: exactly one four-block write per table change. */
    int before = writes;
    g.score = 1300;
    score_record_run();
    save_commit();
    assert(writes == before + GW_SAVE_BLOCKS);
    r = stored();
    expect_rank(&r, 0, 40000000);
    expect_rank(&r, 1, 1300);
    expect_rank(&r, 2, 1200);
    expect_rank(&r, 3, 900);
    expect_rank(&r, 4, 500);

    save_commit();                     /* nothing new: no write */
    assert(writes == before + GW_SAVE_BLOCKS);

    /* option step sizes clamp at the ends */
    options_adjust(1, +100); assert(g_opts.deadzone == 30);
    options_adjust(1, -100); assert(g_opts.deadzone == 0);
    options_adjust(2, +100); assert(g_opts.shake == 100);
    options_adjust(3, -100); assert(g_opts.flash == 0);
    options_adjust(4, +100); assert(g_opts.music_volume == 100);
    options_adjust(5, -100); assert(g_opts.sfx_volume == 0);
    options_adjust(5, +100); assert(g_opts.sfx_volume == 100);
    options_adjust(0, 1);    assert(!g_opts.invert_y);

    /* failed verify turns the indicator off; the next good write restores it */
    mock_fail = 1;
    g_opts.shake = 40;
    save_settings();
    assert(!save_available());
    mock_fail = 0;
    save_settings();
    assert(save_available());
    assert(stored().shake == 40);

    /* no save device: ranking stays in RAM, nothing is written */
    int writes_before = writes;
    present = 0;
    game_init();
    save_init();
    assert(!save_available());
    g.score = GW_SAVE_MAX;
    score_record_run();
    assert(g.rank[0] == GW_SAVE_MAX && g.best == GW_SAVE_MAX);
    save_commit();
    save_settings();
    assert(writes == writes_before);

    /* v1 record (best only, old last block) is migrated */
    present = 1;
    memset(mock, 0xFF, sizeof mock);
    mock[63 * 8 + 0] = 'G';
    mock[63 * 8 + 1] = 'W';
    mock[63 * 8 + 2] = 'S';
    mock[63 * 8 + 3] = '1';
    uint32_t v1best = 7777;
    mock[63 * 8 + 4] = (uint8_t)(v1best & 0xFF);
    mock[63 * 8 + 5] = (uint8_t)((v1best >> 8) & 0xFF);
    mock[63 * 8 + 6] = (uint8_t)((v1best >> 16) & 0xFF);
    mock[63 * 8 + 7] = (uint8_t)((v1best >> 24) & 0xFF);

    game_init();
    options_defaults();
    save_init();
    assert(save_available());
    assert(g.best == 7777 && g.rank[0] == 7777);
    assert(g.rank[1] == 0);
    assert(g_opts.deadzone == 12);    /* options default */
    save_settings();                  /* upgrades to v4 */
    assert(stored().rank[0] == 7777);

    /* v2 record (best + options) is migrated into the ranking */
    memset(mock, 0xFF, sizeof mock);
    uint8_t v2[16];
    memset(v2, 0, sizeof v2);
    v2[0] = 'G'; v2[1] = 'W'; v2[2] = 'S'; v2[3] = '2';
    gw_save_put32(v2 + 4, 8888);
    v2[8] = 1;
    v2[9] = 18;
    v2[10] = 70;
    v2[11] = 55;
    v2[12] = 60;
    v2[15] = gw_save_sum8(v2, 15);
    memcpy(mock + 62 * 8, v2, 16);

    game_init();
    options_defaults();
    save_init();
    assert(save_available());
    assert(g.best == 8888 && g.rank[0] == 8888 && g.rank[1] == 0);
    assert(g_opts.invert_y && g_opts.deadzone == 18);
    assert(g_opts.shake == 70 && g_opts.flash == 55);
    assert(g_opts.music_volume == 60 && g_opts.sfx_volume == 60);
    save_settings();
    r = stored();
    expect_rank(&r, 0, 8888);
    assert(r.invert_y && r.deadzone == 18 && r.shake == 70);

    /* v3 record (one shared volume) migrates into both buses */
    memset(mock, 0xFF, sizeof mock);
    gw_save_t v3r;
    gw_save_defaults(&v3r);
    v3r.rank[0] = 2468;
    v3r.invert_y = true;
    v3r.shake = 40;
    uint8_t v3b[GW_SAVE_BYTES];
    gw_save_encode(v3b, &v3r);
    v3b[3] = '3';
    v3b[GW_SAVE_OPT_BASE + 4] = 60;
    v3b[GW_SAVE_OPT_BASE + 5] = 0;
    v3b[GW_SAVE_CHECKSUM] = gw_save_sum8(v3b, GW_SAVE_CHECKSUM);
    memcpy(mock + 60 * 8, v3b, GW_SAVE_BYTES);

    game_init();
    options_defaults();
    save_init();
    assert(save_available());
    assert(g.best == 2468 && g.rank[0] == 2468 && g.rank[1] == 0);
    assert(g_opts.invert_y && g_opts.shake == 40);
    assert(g_opts.music_volume == 60 && g_opts.sfx_volume == 60);
    save_settings();                  /* rewritten as v4 */
    r = stored();
    assert(r.rank[0] == 2468 && r.music_volume == 60 && r.sfx_volume == 60);

    /* corrupt record is ignored and defaults are used */
    memset(mock, 0xFF, sizeof mock);
    game_init();
    options_defaults();
    save_init();
    assert(save_available());
    assert(g.best == 0);
    assert(g_opts.music_volume == 100 && g_opts.sfx_volume == 100);
    for (int i = 0; i < GW_SAVE_RANKS; i++) assert(g.rank[i] == 0);

    printf("save logic tests passed\n");
    return 0;
}
