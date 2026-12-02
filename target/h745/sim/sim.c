/* sim.c — the board's screen on the host: the M4's screen application (app/m4/app_m4.c, gfx.c, scope_view.c, the
 * fonts and the preset table, compiled as they are) run against a made-up M7, network and touch panel, and each
 * screen saved as an image. To look at the interface, and at a change of it, without the board.
 *
 *   h745_screen OUT_DIR      writes OUT_DIR/1_instruments.ppm, 2_presets.ppm ... (tools/board_screens.py: PNG)
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_m4.h"
#include "gfx.h"
#include "main.h"
#include "net.h"
#include "presets.h"
#include "shared.h"
#include "stm32h745i_discovery_lcd.h"
#include "stm32h745i_discovery_ts.h"
#include "usbh_midi.h"

_Alignas(16) uint8_t sim_sram4[16384];
uint16_t sim_frames[2][GFX_W * GFX_H];

/* ---- the clock, the display, the touch panel ---- */
static uint32_t now_ms;
static const uint16_t *shown;
static int finger, finger_x, finger_y;

uint32_t HAL_GetTick(void) { return now_ms; }
void HAL_Delay(uint32_t ms) { now_ms += ms; }
int32_t BSP_LCD_InitEx(uint32_t i, uint32_t o, uint32_t f, uint32_t w, uint32_t h)
{
    (void)i, (void)o, (void)f, (void)w, (void)h;
    return BSP_ERROR_NONE;
}
void sim_show(const uint16_t *frame) { shown = frame; }
int32_t BSP_TS_Init(uint32_t i, TS_Init_t *init)
{
    (void)i, (void)init;
    return BSP_ERROR_NONE;
}
int32_t BSP_TS_DeInit(uint32_t i)
{
    (void)i;
    return BSP_ERROR_NONE;
}
int32_t BSP_TS_GetState(uint32_t i, TS_State_t *st)
{
    (void)i;
    st->TouchDetected = (uint32_t)finger, st->TouchX = (uint32_t)finger_x, st->TouchY = (uint32_t)finger_y;
    return BSP_ERROR_NONE;
}

/* ---- the network and the USB controller: a cable plugged in, a controller that plays ---- */
void net_init(int sdram_ok) { (void)sdram_ok; }
void net_poll(void) {}
int net_request(void) { return -1; }
void net_request_posted(void) {}
net_status_t net_status(void)
{
    net_status_t s = {0};
    s.up = s.phy_ok = 1;
    return s;
}
int usbh_midi_clock(void) { return 1; }
void usbh_midi_init(void) {}
void usbh_midi_poll(void) {}
usbh_midi_status_t usbh_midi_status(void)
{
    usbh_midi_status_t s = {0};
    s.state = USBH_MIDI_RUNNING;
    snprintf(s.name, sizeof s.name, "Launch Control XL");
    s.last[0] = 0xB0, s.last[1] = 21, s.last[2] = 64;
    return s;
}

/* ---- the M7: alive, it plays what is asked, its knobs on the macros ---- */
static void m7_step(void)
{
    SHARED->m7_magic = SHARED_MAGIC_M7;
    SHARED->i2c4_free = 1;
    SHARED->heartbeat++;
    if (SHARED->ack_seq != SHARED->req_seq) { /* a request: applied at once */
        SHARED->ack_seq = SHARED->done_seq = SHARED->req_seq;
        SHARED->preset = (int32_t)SHARED->req_preset;
        SHARED->knob_seq++;
    }
    SHARED->overload = -1;
    SHARED->load_avg_pct = 23.0f, SHARED->load_peak_pct = 41.0f;
    static const char *const names[SHARED_KNOBS] = {"Cutoff", "Resonance", "Attack", "Release", "Drive", "Chorus", "Delay", "Reverb"};
    static const char *const texts[SHARED_KNOBS] = {"1.20 kHz", "0.35", "12 ms", "480 ms", "0.20", "0.30", "0.18", "0.42"};
    static const float values[SHARED_KNOBS] = {0.55f, 0.35f, 0.2f, 0.6f, 0.2f, 0.3f, 0.18f, 0.42f};
    for (int k = 0; k < SHARED_KNOBS; k++) {
        SHARED->knob_cc[k] = (uint8_t)(21 + k);
        SHARED->knob_value[k] = values[k];
        SHARED->knob_phys[k] = k == 2 ? 0.7f : values[k];
        SHARED->knob_caught[k] = k != 2; /* one knob not caught yet: the soft takeover's hint */
        for (size_t i = 0; i < sizeof SHARED->knob_name[k]; i++)
            SHARED->knob_name[k][i] = i < strlen(names[k]) ? names[k][i] : 0;
        for (size_t i = 0; i < sizeof SHARED->knob_text[k]; i++)
            SHARED->knob_text[k][i] = i < strlen(texts[k]) ? texts[k][i] : 0;
    }
    SHARED->knob_moves[0] = 1; /* the first knob just turned: lit */
    /* the output: a note and two harmonics, for the oscilloscope and the spectrum */
    for (int i = 0; i < 512; i++) {
        const float t = (float)SCOPE->pos / 48000.0f;
        const float x = 0.5f * sinf(6.2831853f * 220.0f * t) + 0.2f * sinf(6.2831853f * 660.0f * t) + 0.1f * sinf(6.2831853f * 1760.0f * t);
        SCOPE->buf[SCOPE->pos % SCOPE_LEN] = (int16_t)(x * 20000.0f);
        SCOPE->pos++;
    }
}

/* the application runs for a while (its loop is ~15 ms a turn) */
static void run(int ms)
{
    for (const uint32_t until = now_ms + (uint32_t)ms; now_ms < until;) {
        m7_step();
        app_m4_loop();
    }
}

static void tap(int x, int y)
{
    finger = 1, finger_x = x, finger_y = y;
    run(60);
    finger = 0;
    run(200);
}

static void drag(int x, int y0, int y1)
{
    finger = 1, finger_x = x;
    for (int k = 0; k <= 10; k++) {
        finger_y = y0 + (y1 - y0) * k / 10;
        run(30);
    }
    finger = 0;
    run(200);
}

static int save(const char *dir, const char *name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f || !shown) {
        fprintf(stderr, "h745_screen: cannot write %s\n", path);
        return 1;
    }
    fprintf(f, "P6\n%d %d\n255\n", GFX_W, GFX_H);
    for (int i = 0; i < GFX_W * GFX_H; i++) {
        const unsigned p = shown[i];
        const uint8_t rgb[3] = {(uint8_t)((p >> 11) * 255 / 31), (uint8_t)(((p >> 5) & 63) * 255 / 63), (uint8_t)((p & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: h745_screen OUT_DIR\n");
        return 2;
    }
    const char *dir = argv[1];
    SHARED->preset = -1;
    m7_step();
    app_m4_init();
    run(400);
    int bad = save(dir, "1_start"); /* nothing playing yet */
    tap(240, 100);                  /* a tile of the grid: its presets */
    bad |= save(dir, "2_presets");
    tap(200, 130);                  /* a preset: it plays */
    run(400);
    bad |= save(dir, "3_playing");
    drag(240, 230, 80);             /* the list under the finger */
    bad |= save(dir, "4_scrolled");
    tap(250, 20);                   /* the name of the preset playing: its controls */
    run(100);
    bad |= save(dir, "5_controls");
    tap(420, 20);                   /* the meter: the signal */
    run(300);
    bad |= save(dir, "6_signal");
    tap(40, 20);                    /* back to the list */
    tap(40, 20);                    /* back to the instruments, one of them playing */
    bad |= save(dir, "7_instruments");
    return bad;
}
