/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE: USB audio-through processor with a stereo one-pole low-pass.
 */
#include "fastmath.h"

#define AUDIO_MAX 8388607.0f
#define TWO_PI 6.2831853071795864769f
#define SAMPLE_RATE 44100.0f
#define SETTINGS_MAGIC 0x41434F52u

typedef struct {
    uint32_t magic;
    uint16_t cutoff_hz;
    uint8_t filter_enabled;
    uint8_t reserved;
} settings_t;

static settings_t settings;
static uint8_t settings_dirty;
static float filter_l, filter_r;
static float alpha = 0.631f;
static uint32_t last_buttons;
static uint32_t renders_with_input;

static void update_filter(void)
{
    float x = TWO_PI * (float)settings.cutoff_hz / SAMPLE_RATE;
    alpha = x / (1.0f + x);
}

static void settings_defaults(void)
{
    settings.magic = SETTINGS_MAGIC;
    settings.cutoff_hz = 12000u;
    settings.filter_enabled = 1u;
    settings.reserved = 0u;
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &settings, sizeof settings) != (int)sizeof settings ||
        settings.magic != SETTINGS_MAGIC ||
        settings.cutoff_hz < 100u || settings.cutoff_hz > 18000u ||
        settings.filter_enabled > 1u)
        settings_defaults();
    settings_dirty = 0;
    update_filter();
}

void app_init(void)
{
    settings_load();
    plat_usb_audio_route(1);
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    const int32_t *in = plat_usb_audio_in();
    uint32_t i;
    (void)master_q12; /* The platform applies MASTER to the completed render. */

    if (!in) {
        for (i = 0; i < 2u * n; ++i) lr[i] = 0;
        return;
    }
    ++renders_with_input;

    for (i = 0; i < n; ++i) {
        float l = (float)in[2u * i];
        float r = (float)in[2u * i + 1u];

        if (settings.filter_enabled) {
            filter_l += alpha * (l - filter_l);
            filter_r += alpha * (r - filter_r);
            l = filter_l;
            r = filter_r;
        } else {
            /* Keep the filter state aligned with the input for click-free re-entry. */
            filter_l = l;
            filter_r = r;
        }

        if (l > AUDIO_MAX) l = AUDIO_MAX;
        if (l < -AUDIO_MAX) l = -AUDIO_MAX;
        if (r > AUDIO_MAX) r = AUDIO_MAX;
        if (r < -AUDIO_MAX) r = -AUDIO_MAX;
        lr[2u * i] = (int32_t)l;
        lr[2u * i + 1u] = (int32_t)r;
    }
}

void app_panic(void)
{
    filter_l = 0.0f;
    filter_r = 0.0f;
}

static void draw(void)
{
    char value[16], rev[8];
    uint32_t hz = settings.cutoff_hz;
    int n = 0, j = 0;

    do {
        rev[n++] = (char)('0' + hz % 10u);
        hz /= 10u;
    } while (hz && n < 7);
    while (n) value[j++] = rev[--n];
    value[j] = 0;

    cv_begin(240, 240, C_BLACK);
    cv_text(12, 18, &FONT_B, "AUDIO CORE", C_WHITE);
    cv_text(12, 54, &FONT_XS, "USB AUDIO PROCESSOR", C_GRAY);
    cv_text(12, 98, &FONT_B, "LOW PASS", settings.filter_enabled ? C_HI : C_DIM);
    cv_text(12, 138, &FONT_XS, "CUTOFF (HZ)", C_GRAY);
    cv_text(132, 134, &FONT_B, value, C_WHITE);
    cv_text(12, 190, &FONT_XS, "FX: BYPASS", C_GRAY);
    cv_text(12, 208, &FONT_XS, "K1: CUTOFF   SAVE: STORE", C_GRAY);
    if (settings_dirty)
        cv_text(204, 18, &FONT_XS, "*", C_HI);
    cv_blit(0, 0);
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    plat_glow(1);
    draw();
}

static void input(void)
{
    uint32_t buttons = plat_buttons();
    int32_t delta;

    if ((buttons & (1u << B_FX)) && !(last_buttons & (1u << B_FX))) {
        settings.filter_enabled = (uint8_t)!settings.filter_enabled;
        settings_dirty = 1u;
    }

    delta = plat_enc(EN_K1);
    if (delta) {
        int32_t next = (int32_t)settings.cutoff_hz + delta * 250;
        if (next < 100) next = 100;
        if (next > 18000) next = 18000;
        settings.cutoff_hz = (uint16_t)next;
        settings_dirty = 1u;
        update_filter();
    }

    if ((buttons & (1u << B_SAVE)) && !(last_buttons & (1u << B_SAVE))) {
        if (plat_store_save(OBJ_SETTINGS, &settings, sizeof settings) == 0)
            settings_dirty = 0u;
    }

    last_buttons = buttons;
    plat_leds(settings.filter_enabled ? (1u << B_FX) : 0u, 0);
}

void app_frame(void)
{
    input();
    draw();
}

void app_input_only(void) { input(); }
void app_say(const char *a, const char *b) { (void)a; (void)b; }

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "filter_enabled"))
        *got = settings.filter_enabled;
    else if (!strcmp(what, "cutoff_hz"))
        *got = settings.cutoff_hz;
    else if (!strcmp(what, "dirty"))
        *got = settings_dirty;
    else if (!strcmp(what, "app_renders_in"))
        *got = (int)renders_with_input;
    else
        return 0;
    return 1;
}
#endif
