/* Geo Grid (N64) - EEPROM save record format (v4).
 *
 * Four EEPROM blocks (32 bytes): magic, the top five scores, the six options
 * and an 8-bit sum checksum. Header-only and libdragon-free so the rules can be
 * tested on the host.
 */
#ifndef GW_SAVEFMT_H
#define GW_SAVEFMT_H

#include <stdint.h>
#include <stdbool.h>

#define GW_SAVE_RANKS  5
#define GW_SAVE_BYTES  32
#define GW_SAVE_BLOCKS 4

#define GW_SAVE_MAGIC0 'G'
#define GW_SAVE_MAGIC1 'W'
#define GW_SAVE_MAGIC2 'S'
#define GW_SAVE_MAGIC3 '4'

/* Scores are drawn with seven digits; anything above this is garbage. */
#define GW_SAVE_MAX 99999999L

#define GW_SAVE_DEADZONE_MAX 30   /* percent */
#define GW_SAVE_PCT_MAX      100

/* Byte offsets inside the v3 record. */
#define GW_SAVE_RANK_BASE 4
#define GW_SAVE_OPT_BASE  24
#define GW_SAVE_CHECKSUM  31

typedef struct {
    long rank[GW_SAVE_RANKS];   /* top scores, best first */
    bool invert_y;
    int deadzone;   /* percent, 0..30 */
    int shake;      /* percent, 0..100 */
    int flash;      /* percent, 0..100 */
    int music_volume;   /* music bus percent, 0..100 */
    int sfx_volume;     /* effects bus percent, 0..100 */
} gw_save_t;

static inline void gw_save_defaults(gw_save_t *s)
{
    for (int i = 0; i < GW_SAVE_RANKS; i++) s->rank[i] = 0;
    s->invert_y = false;
    s->deadzone = 12;
    s->shake = 100;
    s->flash = 100;
    s->music_volume = 100;
    s->sfx_volume = 100;
}

static inline uint8_t gw_save_sum8(const uint8_t *b, int n)
{
    uint8_t sum = 0;
    for (int i = 0; i < n; i++) sum = (uint8_t)(sum + b[i]);
    return sum;
}

static inline uint32_t gw_save_get32(const uint8_t *b)
{
    return (uint32_t)b[0]
         | ((uint32_t)b[1] << 8)
         | ((uint32_t)b[2] << 16)
         | ((uint32_t)b[3] << 24);
}

static inline void gw_save_put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)(v & 0xFF);
    b[1] = (uint8_t)((v >> 8) & 0xFF);
    b[2] = (uint8_t)((v >> 16) & 0xFF);
    b[3] = (uint8_t)((v >> 24) & 0xFF);
}

static inline void gw_save_encode(uint8_t out[GW_SAVE_BYTES], const gw_save_t *s)
{
    for (int i = 0; i < GW_SAVE_BYTES; i++) out[i] = 0;

    out[0] = GW_SAVE_MAGIC0;
    out[1] = GW_SAVE_MAGIC1;
    out[2] = GW_SAVE_MAGIC2;
    out[3] = GW_SAVE_MAGIC3;

    /* Write the ranking highest-first so a malformed RAM table cannot make a
     * record that decode rejects. */
    long rank[GW_SAVE_RANKS];
    for (int i = 0; i < GW_SAVE_RANKS; i++) {
        long v = s->rank[i];
        if (v < 0) v = 0;
        if (v > GW_SAVE_MAX) v = GW_SAVE_MAX;
        int j = i;
        while (j > 0 && rank[j - 1] < v) {
            rank[j] = rank[j - 1];
            j--;
        }
        rank[j] = v;
    }
    for (int i = 0; i < GW_SAVE_RANKS; i++) {
        gw_save_put32(out + GW_SAVE_RANK_BASE + i * 4, (uint32_t)rank[i]);
    }

    out[GW_SAVE_OPT_BASE + 0] = s->invert_y ? 1 : 0;
    out[GW_SAVE_OPT_BASE + 1] = (uint8_t)s->deadzone;
    out[GW_SAVE_OPT_BASE + 2] = (uint8_t)s->shake;
    out[GW_SAVE_OPT_BASE + 3] = (uint8_t)s->flash;
    out[GW_SAVE_OPT_BASE + 4] = (uint8_t)s->music_volume;
    out[GW_SAVE_OPT_BASE + 5] = (uint8_t)s->sfx_volume;

    out[GW_SAVE_CHECKSUM] = gw_save_sum8(out, GW_SAVE_CHECKSUM);
}

static inline int gw_save_pct(uint8_t v)
{
    return v > GW_SAVE_PCT_MAX ? GW_SAVE_PCT_MAX : v;
}

/* Everything except the volume bytes: v3 and v4 share the same layout there,
 * so both decoders validate through this. */
static inline bool gw_save_decode_body(const uint8_t in[GW_SAVE_BYTES], gw_save_t *s)
{
    if (gw_save_sum8(in, GW_SAVE_CHECKSUM) != in[GW_SAVE_CHECKSUM]) return false;

    long rank[GW_SAVE_RANKS];
    for (int i = 0; i < GW_SAVE_RANKS; i++) {
        uint32_t v = gw_save_get32(in + GW_SAVE_RANK_BASE + i * 4);
        if (v > (uint32_t)GW_SAVE_MAX) return false;
        if (i > 0 && (long)v > rank[i - 1]) return false;   /* not sorted */
        rank[i] = (long)v;
    }

    gw_save_defaults(s);
    for (int i = 0; i < GW_SAVE_RANKS; i++) s->rank[i] = rank[i];
    s->invert_y = in[GW_SAVE_OPT_BASE + 0] != 0;

    int dz = in[GW_SAVE_OPT_BASE + 1];
    if (dz > GW_SAVE_DEADZONE_MAX) dz = GW_SAVE_DEADZONE_MAX;
    s->deadzone = dz;

    int pct;
    pct = in[GW_SAVE_OPT_BASE + 2];
    if (pct > GW_SAVE_PCT_MAX) pct = GW_SAVE_PCT_MAX;
    s->shake = pct;
    pct = in[GW_SAVE_OPT_BASE + 3];
    if (pct > GW_SAVE_PCT_MAX) pct = GW_SAVE_PCT_MAX;
    s->flash = pct;
    return true;
}

/* Returns false for blank, foreign or corrupt blocks; *s is untouched. */
static inline bool gw_save_decode(const uint8_t in[GW_SAVE_BYTES], gw_save_t *s)
{
    if (in[0] != GW_SAVE_MAGIC0 || in[1] != GW_SAVE_MAGIC1 ||
        in[2] != GW_SAVE_MAGIC2 || in[3] != GW_SAVE_MAGIC3) {
        return false;
    }
    if (!gw_save_decode_body(in, s)) return false;
    s->music_volume = gw_save_pct(in[GW_SAVE_OPT_BASE + 4]);
    s->sfx_volume = gw_save_pct(in[GW_SAVE_OPT_BASE + 5]);
    return true;
}

/* v3 record: one shared volume for both buses, read only for migration. */
static inline bool gw_save_decode_v3(const uint8_t in[GW_SAVE_BYTES], gw_save_t *s)
{
    static const uint8_t magic[4] = { 'G', 'W', 'S', '3' };
    for (int i = 0; i < 4; i++) if (in[i] != magic[i]) return false;
    if (!gw_save_decode_body(in, s)) return false;
    int pct = gw_save_pct(in[GW_SAVE_OPT_BASE + 4]);
    s->music_volume = pct;
    s->sfx_volume = pct;
    return true;
}

/* v2 record (best + options, two blocks) read only for migration. */
static inline bool gw_save_decode_v2(const uint8_t in[16], gw_save_t *s)
{
    static const uint8_t magic[4] = { 'G', 'W', 'S', '2' };
    for (int i = 0; i < 4; i++) if (in[i] != magic[i]) return false;
    if (gw_save_sum8(in, 15) != in[15]) return false;

    uint32_t v = gw_save_get32(in + 4);
    if (v > (uint32_t)GW_SAVE_MAX) return false;

    gw_save_defaults(s);
    s->rank[0] = (long)v;
    s->invert_y = in[8] != 0;

    int dz = in[9];
    if (dz > GW_SAVE_DEADZONE_MAX) dz = GW_SAVE_DEADZONE_MAX;
    s->deadzone = dz;

    int pct;
    pct = in[10]; if (pct > GW_SAVE_PCT_MAX) pct = GW_SAVE_PCT_MAX;
    s->shake = pct;
    pct = in[11]; if (pct > GW_SAVE_PCT_MAX) pct = GW_SAVE_PCT_MAX;
    s->flash = pct;
    pct = in[12]; if (pct > GW_SAVE_PCT_MAX) pct = GW_SAVE_PCT_MAX;
    s->music_volume = pct;
    s->sfx_volume = pct;
    return true;
}

#endif
