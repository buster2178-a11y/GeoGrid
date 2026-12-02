/* Minimal ROM used to isolate toolchain/display problems from game problems.
 * Fills the screen red, then draws a white triangle through the same rdpq
 * paths the game uses (fill mode + standard mode triangle). */
#include <libdragon.h>

int main(void)
{
    display_init(RESOLUTION_320x240, DEPTH_16_BPP, 2, GAMMA_NONE, FILTERS_RESAMPLE);
    rdpq_init();

    for (;;) {
        surface_t *disp = display_get();
        rdpq_attach_clear(disp, NULL);

        rdpq_set_mode_fill(RGBA32(200, 30, 30, 255));
        rdpq_fill_rectangle(0, 0, 320, 240);

        rdpq_set_mode_standard();
        rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
        rdpq_set_prim_color(RGBA32(255, 255, 255, 255));
        {
            float a[2] = { 40, 40 };
            float b[2] = { 280, 60 };
            float c[2] = { 160, 200 };
            rdpq_triangle(&TRIFMT_FILL, a, b, c);
        }

        rdpq_detach_show();
    }
    return 0;
}
