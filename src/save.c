/* Geo Grid (N64) - persistent ranking and options.
 *
 * Stores one v4 record across the last four EEPROM blocks. A v3 record (shared
 * volume), v2 record (best + options) or v1 record (best score only) is
 * migrated on first boot. If
 * the probe finds no EEPROM, or a write cannot be verified, saving is disabled
 * and the game runs from RAM: it never depends on a save device being present.
 */
#include <libdragon.h>
#include <string.h>

#include "gw.h"
#include "savefmt.h"

static bool save_ok;          /* EEPROM detected and addressable */
static bool save_error;       /* a write did not verify */
static bool have_saved;       /* `saved` is a valid snapshot of the cart */
static uint8_t save_block;    /* first of the four record blocks */
static gw_save_t saved;       /* last confirmed cart contents */

bool save_available(void) { return save_ok && !save_error; }

static void apply_record(const gw_save_t *r)
{
    for (int i = 0; i < GW_SAVE_RANKS; i++) g.rank[i] = r->rank[i];
    g.best = r->rank[0];
    g_opts.invert_y = r->invert_y;
    g_opts.deadzone = r->deadzone;
    g_opts.shake = r->shake;
    g_opts.flash = r->flash;
    g_opts.music_volume = r->music_volume;
    g_opts.sfx_volume = r->sfx_volume;
}

static gw_save_t current_record(void)
{
    gw_save_t r;
    for (int i = 0; i < GW_SAVE_RANKS; i++) r.rank[i] = g.rank[i];
    if (g.best > r.rank[0]) r.rank[0] = g.best;
    r.invert_y = g_opts.invert_y;
    r.deadzone = g_opts.deadzone;
    r.shake = g_opts.shake;
    r.flash = g_opts.flash;
    r.music_volume = g_opts.music_volume;
    r.sfx_volume = g_opts.sfx_volume;
    return r;
}

static bool scores_equal(const gw_save_t *a, const gw_save_t *b)
{
    for (int i = 0; i < GW_SAVE_RANKS; i++) {
        if (a->rank[i] != b->rank[i]) return false;
    }
    return true;
}

static bool options_equal(const gw_save_t *a, const gw_save_t *b)
{
    return a->invert_y == b->invert_y
        && a->deadzone == b->deadzone
        && a->shake == b->shake
        && a->flash == b->flash
        && a->music_volume == b->music_volume
        && a->sfx_volume == b->sfx_volume;
}

static void read_record(uint8_t *buf)
{
    for (int i = 0; i < GW_SAVE_BLOCKS; i++) {
        eeprom_read((uint8_t)(save_block + i), buf + i * 8);
    }
}

void save_init(void)
{
    save_ok = false;
    save_error = false;
    have_saved = false;

    eeprom_type_t type = eeprom_present();
    if (type == EEPROM_NONE) {
#ifdef GW_DEBUG
        debugf("SAVE:none (session-only ranking)\n");
#endif
        return;
    }

    size_t blocks = eeprom_total_blocks();
    if (blocks < GW_SAVE_BLOCKS) {
#ifdef GW_DEBUG
        debugf("SAVE:probe=%d but only %u blocks\n", (int)type, (unsigned)blocks);
#endif
        return;
    }

    save_block = (uint8_t)(blocks - GW_SAVE_BLOCKS);

    uint8_t buf[GW_SAVE_BYTES];
    read_record(buf);

    gw_save_t rec;
    if (gw_save_decode(buf, &rec)) {
        apply_record(&rec);
        saved = rec;
        have_saved = true;
    } else if (gw_save_decode_v3(buf, &rec)) {
        apply_record(&rec);
        saved = rec;
        have_saved = false;   /* rewrite as v4 on the next save */
    } else {
        gw_save_t def;
        gw_save_defaults(&def);

        /* Migrate v2 (best + options) from the last two blocks. */
        uint8_t old2[16];
        eeprom_read((uint8_t)(blocks - 2), old2);
        eeprom_read((uint8_t)(blocks - 1), old2 + 8);
        gw_save_t old;
        if (gw_save_decode_v2(old2, &old)) {
            def = old;
        } else {
            /* Migrate v1 (best score only) from the old last block. */
            uint8_t old1[8];
            eeprom_read((uint8_t)(blocks - 1), old1);
            if (old1[0] == 'G' && old1[1] == 'W' && old1[2] == 'S' && old1[3] == '1') {
                uint32_t v = (uint32_t)old1[4]
                           | ((uint32_t)old1[5] << 8)
                           | ((uint32_t)old1[6] << 16)
                           | ((uint32_t)old1[7] << 24);
                if (v <= (uint32_t)GW_SAVE_MAX) def.rank[0] = (long)v;
            }
        }
        apply_record(&def);
        saved = def;
        have_saved = false;   /* write the v3 record on the next save */
    }

    save_ok = true;
#ifdef GW_DEBUG
            debugf("SAVE:type=%d blocks=%u block=%u rank=%ld,%ld,%ld,%ld,%ld invert=%d dz=%d shake=%d flash=%d music=%d sfx=%d\n",
           (int)type, (unsigned)blocks, save_block,
           g.rank[0], g.rank[1], g.rank[2], g.rank[3], g.rank[4],
           g_opts.invert_y, g_opts.deadzone, g_opts.shake, g_opts.flash,
           g_opts.music_volume, g_opts.sfx_volume);
#endif
}

static bool write_record(const gw_save_t *r)
{
    uint8_t buf[GW_SAVE_BYTES];
    gw_save_encode(buf, r);

    for (int i = 0; i < GW_SAVE_BLOCKS; i++) {
        eeprom_write((uint8_t)(save_block + i), buf + i * 8);
    }

    uint8_t check[GW_SAVE_BYTES];
    read_record(check);

    bool verified = memcmp(buf, check, sizeof buf) == 0;
    if (verified) {
        saved = *r;
        have_saved = true;
        save_error = false;
    } else {
        save_error = true;   /* indicator must not claim a failed write worked */
    }
#ifdef GW_DEBUG
    debugf("SAVE:write rank=%ld,%ld,%ld,%ld,%ld verified=%d\n",
           r->rank[0], r->rank[1], r->rank[2], r->rank[3], r->rank[4], verified);
#endif
    return verified;
}

/* Called when a run ends: persists the ranking if this run changed it. */
void save_commit(void)
{
    if (!save_ok) return;                          /* RAM-only fallback */
    gw_save_t r = current_record();
    if (have_saved && scores_equal(&r, &saved)) return; /* nothing new */
    write_record(&r);
}

void save_settings(void)
{
    if (!save_ok) return;

    gw_save_t r = current_record();
    if (have_saved && scores_equal(&r, &saved) && options_equal(&r, &saved)) return;
    write_record(&r);
}
