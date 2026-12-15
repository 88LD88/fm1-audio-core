/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE: USB audio-through processor with a stereo one-pole low-pass.
 */
#include "fastmath.h"
#define AUDIO_MAX 8388607.0f
#define TWO_PI 6.2831853071795864769f
#define SAMPLE_RATE 44100.0f
static float cutoff_hz = 12000.0f;
static float filter_l, filter_r;
static float alpha = 0.631f;
static uint8_t filter_enabled = 1;
static uint32_t last_buttons;

static void update_filter(void)
{
    float x = TWO_PI * cutoff_hz / SAMPLE_RATE;
    alpha = x / (1.0f + x);
}

void app_init(void)
{
    update_filter();
    plat_usb_audio_route(1);
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    const int32_t *in = plat_usb_audio_in();
    float gain = (float)master_q12 / 4096.0f;
    uint32_t i;
    if (!in) {
        for (i = 0; i < 2u * n; ++i) lr[i] = 0;
        return;
    }
    for (i = 0; i < n; ++i) {
        float l = (float)in[2u * i], r = (float)in[2u * i + 1u];
        if (filter_enabled) {
            filter_l += alpha * (l - filter_l);
            filter_r += alpha * (r - filter_r);
            l = filter_l;
            r = filter_r;
        } else {
            filter_l = l;
            filter_r = r;
        }
        l *= gain;
        r *= gain;
        if (l > AUDIO_MAX) l = AUDIO_MAX;
        if (l < -AUDIO_MAX) l = -AUDIO_MAX;
        if (r > AUDIO_MAX) r = AUDIO_MAX;
        if (r < -AUDIO_MAX) r = -AUDIO_MAX;
        lr[2u * i] = (int32_t)l;
        lr[2u * i + 1u] = (int32_t)r;
    }
}

void app_panic(void) { filter_l = filter_r = 0.0f; }

static void draw(void)
{
    char value[16];
    uint32_t hz = (uint32_t)cutoff_hz;
    int n = 0;
    char rev[10];
    do { rev[n++] = (char)('0' + hz % 10u); hz /= 10u; } while (hz && n < 9);
    {
        int j = 0;
        while (n) value[j++] = rev[--n];
        value[j] = 0;
    }
    cv_begin(240, 240, C_BLACK);
    cv_text(12, 18, &FONT_B, "AUDIO CORE", C_WHITE);
    cv_text(12, 58, &FONT_M, "USB AUDIO PROCESSOR", C_GRAY);
    cv_text(12, 105, &FONT_B, "LOW PASS", filter_enabled ? C_HI : C_DIM);
    cv_text(12, 145, &FONT_M, "CUTOFF Hz", C_GRAY);
    cv_text(132, 145, &FONT_M, value, C_WHITE);
    cv_text(12, 205, &FONT_XS, "FX: BYPASS   K1: CUTOFF", C_GRAY);
    cv_blit(0, 0);
}
void app_ui_init(void) { lcd_fill(0, 0, 240, 240, C_BLACK); plat_glow(1); draw(); }

static void input(void)
{
    uint32_t buttons = plat_buttons();
    int32_t delta;
    if ((buttons & (1u << B_FX)) && !(last_buttons & (1u << B_FX)))
        filter_enabled = (uint8_t)!filter_enabled;
    delta = plat_enc(EN_K1);
    if (delta) {
        cutoff_hz += (float)delta * 250.0f;
        if (cutoff_hz < 100.0f) cutoff_hz = 100.0f;
        if (cutoff_hz > 18000.0f) cutoff_hz = 18000.0f;
        update_filter();
    }
    last_buttons = buttons;
    plat_leds(filter_enabled ? (1u << B_FX) : 0u, 0);
}
void app_frame(void) { input(); draw(); }
void app_input_only(void) { input(); }
void app_say(const char *a, const char *b) { (void)a; (void)b; }

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "filter_enabled")) *got = filter_enabled;
    else if (!strcmp(what, "cutoff_hz")) *got = (int)cutoff_hz;
    else return 0;
    return 1;
}
#endif
