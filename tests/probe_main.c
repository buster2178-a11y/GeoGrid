/* Probe ROM: reports boot progress through the ISViewer debug channel so an
 * emulator's console can tell us exactly how far libdragon gets. */
#include <libdragon.h>

int main(void)
{
    debug_init_emulog();
    debugf("PROBE:start\n");

    display_init(RESOLUTION_320x240, DEPTH_16_BPP, 3, GAMMA_NONE, FILTERS_RESAMPLE);
    debugf("PROBE:display-ok\n");

    rdpq_init();
    debugf("PROBE:rdpq-ok\n");

    int n = 0;
    for (;;) {
        surface_t *d = display_get();
        rdpq_attach_clear(d, NULL);
        rdpq_set_mode_fill(RGBA32(0, 120, 255, 255));
        rdpq_fill_rectangle(0, 0, 320, 240);
        rdpq_detach_show();
        if ((n++ % 60) == 0) debugf("PROBE:frame %d\n", n);
    }
    return 0;
}
