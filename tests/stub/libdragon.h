/* Minimal libdragon stand-in so draw.c can be compiled and rasterized on the
 * host for a visual smoke test. Only the handful of RDP entry points the
 * renderer uses are declared. */
#ifndef STUB_LIBDRAGON_H
#define STUB_LIBDRAGON_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct { uint8_t r, g, b, a; } color_t;

/* EEPROM API (mocked by tests/save_logic_test.c). */
typedef enum { EEPROM_NONE = 0, EEPROM_4K = 1, EEPROM_16K = 2 } eeprom_type_t;
eeprom_type_t eeprom_present(void);
size_t eeprom_total_blocks(void);
void eeprom_read(uint8_t block, uint8_t *dest);
uint8_t eeprom_write(uint8_t block, const uint8_t *src);

#define RGBA32(rx, gx, bx, ax) ((color_t){ .r = (uint8_t)(rx), .g = (uint8_t)(gx), .b = (uint8_t)(bx), .a = (uint8_t)(ax) })

typedef struct {
    int shade_flat;
    int tex_offset;
    int z_offset;
} rdpq_trifmt_t;

extern const rdpq_trifmt_t TRIFMT_FILL;

#define RDPQ_COMBINER_FLAT 0

void rdpq_set_mode_standard(void);
void rdpq_mode_combiner(int comb);
void rdpq_set_prim_color(color_t c);
void rdpq_triangle(const rdpq_trifmt_t *fmt, const float *v1, const float *v2, const float *v3);
void rdpq_set_mode_fill(color_t c);
void rdpq_set_fill_color(color_t c);
void rdpq_fill_rectangle(int x0, int y0, int x1, int y1);

/* Audio/mixer API used by gwaudio.c (mocked by tests/audio_test.c). */
typedef struct samplebuffer_s samplebuffer_t;
typedef void (*WaveformRead)(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking);

typedef struct waveform_s {
    const char *name;
    uint8_t bits;
    uint8_t channels;
    float frequency;
    int len;
    int loop_len;
    WaveformRead read;
    void *ctx;
} waveform_t;

void audio_init(const int frequency, int numbuffers);
volatile int audio_can_write(void);
int audio_get_buffer_length(void);
short *audio_write_begin(void);
void audio_write_end(void);
void mixer_init(int num_channels);
void mixer_set_vol(float vol);
void mixer_ch_set_vol(int ch, float lvol, float rvol);
void mixer_ch_set_freq(int ch, float freq);
void mixer_ch_play(int ch, waveform_t *wave);
bool mixer_ch_playing(int ch);
void mixer_poll(short *out, int nsamples);
void *samplebuffer_append(samplebuffer_t *buf, int wlen);

#endif
