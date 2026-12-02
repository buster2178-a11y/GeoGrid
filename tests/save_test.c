/* Host test: v3 EEPROM save record format (top five + options). */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "savefmt.h"

static void fix_checksum(uint8_t b[GW_SAVE_BYTES])
{
    b[GW_SAVE_CHECKSUM] = gw_save_sum8(b, GW_SAVE_CHECKSUM);
}

static bool decode_v2(const uint8_t *in, gw_save_t *out)
{
    return gw_save_decode_v2(in, out);
}

int main(void)
{
    uint8_t b[GW_SAVE_BYTES];
    gw_save_t s, out;

    memset(b, 0xFF, sizeof b);
    assert(!gw_save_decode(b, &out));            /* blank EEPROM */

    gw_save_defaults(&s);
    for (int i = 0; i < GW_SAVE_RANKS; i++) assert(s.rank[i] == 0);
    assert(!s.invert_y && s.deadzone == 12);
    assert(s.shake == 100 && s.flash == 100);
    assert(s.music_volume == 100 && s.sfx_volume == 100);

    s.rank[0] = 500000;
    s.rank[1] = 12000;
    s.rank[2] = 900;
    s.rank[3] = 40;
    s.rank[4] = 1;
    s.invert_y = true;
    s.deadzone = 20;
    s.shake = 55;
    s.flash = 0;
    s.music_volume = 80;
    s.sfx_volume = 65;
    gw_save_encode(b, &s);
    assert(b[0] == 'G' && b[1] == 'W' && b[2] == 'S' && b[3] == '4');
    assert(gw_save_decode(b, &out));
    for (int i = 0; i < GW_SAVE_RANKS; i++) assert(out.rank[i] == s.rank[i]);
    assert(out.invert_y && out.deadzone == 20 && out.shake == 55);
    assert(out.flash == 0 && out.music_volume == 80 && out.sfx_volume == 65);

    gw_save_encode(b, &s);
    b[GW_SAVE_CHECKSUM] ^= 0xFF;                 /* bad checksum */
    assert(!gw_save_decode(b, &out));

    gw_save_encode(b, &s);
    b[0] = 'X';                                  /* wrong magic */
    assert(!gw_save_decode(b, &out));

    gw_save_encode(b, &s);                       /* out-of-range score */
    b[GW_SAVE_RANK_BASE] = b[GW_SAVE_RANK_BASE + 1] = 0xFF;
    b[GW_SAVE_RANK_BASE + 2] = b[GW_SAVE_RANK_BASE + 3] = 0xFF;
    fix_checksum(b);
    assert(!gw_save_decode(b, &out));

    gw_save_encode(b, &s);                       /* ranking out of order */
    gw_save_put32(b + GW_SAVE_RANK_BASE, 100);
    gw_save_put32(b + GW_SAVE_RANK_BASE + 4, 200);
    fix_checksum(b);
    assert(!gw_save_decode(b, &out));

    gw_save_encode(b, &s);                       /* fields are clamped on read */
    b[GW_SAVE_OPT_BASE + 1] = 200;
    b[GW_SAVE_OPT_BASE + 2] = 250;
    b[GW_SAVE_OPT_BASE + 3] = 101;
    b[GW_SAVE_OPT_BASE + 4] = 255;
    b[GW_SAVE_OPT_BASE + 5] = 200;
    fix_checksum(b);
    assert(gw_save_decode(b, &out));
    assert(out.deadzone == GW_SAVE_DEADZONE_MAX);
    assert(out.shake == 100 && out.flash == 100);
    assert(out.music_volume == 100 && out.sfx_volume == 100);

    /* The encoder sorts, so a shuffled RAM table still writes a legal record. */
    gw_save_defaults(&s);
    s.rank[0] = 10;
    s.rank[1] = 9000;
    s.rank[2] = 300;
    gw_save_encode(b, &s);
    assert(gw_save_decode(b, &out));
    assert(out.rank[0] == 9000 && out.rank[1] == 300 && out.rank[2] == 10);

    /* v2 record: best + options, migrated on first boot. */
    uint8_t v2[16];
    memset(v2, 0, sizeof v2);
    v2[0] = 'G'; v2[1] = 'W'; v2[2] = 'S'; v2[3] = '2';
    gw_save_put32(v2 + 4, 4321);
    v2[8] = 1;
    v2[9] = 18;
    v2[10] = 70;
    v2[11] = 55;
    v2[12] = 80;
    v2[15] = gw_save_sum8(v2, 15);
    assert(decode_v2(v2, &out));
    assert(out.rank[0] == 4321 && out.rank[1] == 0);
    assert(out.invert_y && out.deadzone == 18 && out.shake == 70);
    assert(out.flash == 55 && out.music_volume == 80 && out.sfx_volume == 80);

    v2[15] ^= 0xFF;
    assert(!decode_v2(v2, &out));

    /* v3 record: one shared volume, migrated to both buses. */
    gw_save_defaults(&s);
    s.rank[0] = 2468;
    s.invert_y = true;
    s.shake = 40;
    gw_save_encode(b, &s);
    b[3] = '3';
    b[GW_SAVE_OPT_BASE + 4] = 60;
    b[GW_SAVE_OPT_BASE + 5] = 0;
    fix_checksum(b);
    gw_save_t v3;
    assert(!gw_save_decode(b, &v3));
    assert(gw_save_decode_v3(b, &v3));
    assert(v3.rank[0] == 2468 && v3.invert_y && v3.shake == 40);
    assert(v3.music_volume == 60 && v3.sfx_volume == 60);

    printf("save record tests passed\n");
    return 0;
}
