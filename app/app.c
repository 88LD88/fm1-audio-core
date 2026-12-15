/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE: performance-oriented USB multi-effects processor.
 */
#include "dsp/engine.h"

#define SETTINGS_MAGIC 0x41434F52u

typedef struct {
    uint32_t magic;
    uint8_t mode;
    uint8_t enabled;
    uint8_t mix;
    uint8_t p1;
    uint8_t p2;
    uint8_t reserved[3];
} settings_t;

static settings_t settings;
static uint8_t settings_dirty;
static uint32_t last_buttons;
static uint32_t renders_with_input;

static const char *const MODE_NAME[DSP_MODE_COUNT] = {
    "LOW PASS", "HIGH PASS", "DRIVE", "TREMOLO", "BITCRUSH", "COMPRESSOR", "DELAY", "WAVEFOLD", "RING MOD", "STUTTER", "GRAIN", "SPECTRAL", "SHATTER", "FREEZE", "REVERSE", "MICROLOOP", "PITCH GRAIN"
};

static void settings_defaults(void)
{
    settings.magic = SETTINGS_MAGIC;
    settings.mode = DSP_LOWPASS;
    settings.enabled = 1u;
    settings.mix = 100u;
    settings.p1 = 66u;
    settings.p2 = 35u;
    settings.reserved[0] = settings.reserved[1] = settings.reserved[2] = 0u;
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &settings, sizeof settings) != (int)sizeof settings ||
        settings.magic != SETTINGS_MAGIC ||
        settings.mode >= DSP_MODE_COUNT ||
        settings.enabled > 1u ||
        settings.mix > 100u ||
        settings.p1 > 100u ||
        settings.p2 > 100u)
        settings_defaults();
    settings_dirty = 0u;
}

void app_init(void)
{
    settings_load();
    dsp_init();
    plat_usb_audio_route(1);
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    const int32_t *in = plat_usb_audio_in();
    dsp_params_t params;
    (void)master_q12; /* The platform applies MASTER to the completed render. */

    params.mode = settings.mode;
    params.enabled = settings.enabled;
    params.mix = settings.mix;
    params.p1 = settings.p1;
    params.p2 = settings.p2;
    if (in)
        ++renders_with_input;
    dsp_process(lr, in, n, &params);
}

void app_panic(void) { dsp_init(); }

static void int_text(uint32_t value, char *out)
{
    char reverse[12];
    uint32_t n = 0, i = 0;
    do {
        reverse[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value && n < 11u);
    while (n) out[i++] = reverse[--n];
    out[i] = 0;
}

static int mode_uses_p2(void)
{
    return settings.mode == DSP_TREMOLO || settings.mode == DSP_BITCRUSH ||
           settings.mode == DSP_COMPRESSOR || settings.mode == DSP_DELAY ||
           settings.mode == DSP_WAVEFOLD || settings.mode == DSP_STUTTER ||
           settings.mode == DSP_GRAIN || settings.mode == DSP_SHATTER ||
           settings.mode == DSP_FREEZE || settings.mode == DSP_REVERSE ||
           settings.mode == DSP_MICROLOOP || settings.mode == DSP_PITCHGRAIN;
}

static void text_append(char *dst, const char *src)
{
    while (*dst) ++dst;
    while (*src) *dst++ = *src++;
    *dst = 0;
}

void app_say(const char *a, const char *b)
{
    char message[64];
    message[0] = 0;
    if (a) text_append(message, a);
    if (b && *b) {
        if (message[0]) text_append(message, " ");
        text_append(message, b);
    }
    if (ann_on())
        ann_say(message, 0, ANN_NOW);
}

static void speak(void)
{
    char message[112], value[12];
    if (ann_on() && ann_where()) {
        message[0] = 0;
        text_append(message, "AUDIO CORE. PROCESSOR ");
        text_append(message, MODE_NAME[settings.mode]);
        text_append(message, settings.enabled ? ". ON. PARAMETER 1 " : ". BYPASS. PARAMETER 1 ");
        int_text(settings.p1, value);
        text_append(message, value);
        if (mode_uses_p2()) {
            text_append(message, ". PARAMETER 2 ");
            int_text(settings.p2, value);
            text_append(message, value);
        }
        text_append(message, ". MIX ");
        int_text(settings.mix, value);
        text_append(message, value);
        text_append(message, " PERCENT");
        ann_say(message, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

static void draw(void)
{
    char p1[12], p2[12], mix[12];
    int_text(settings.p1, p1);
    int_text(settings.p2, p2);
    int_text(settings.mix, mix);

    cv_begin(240, 240, C_BLACK);
    cv_text(12, 16, &FONT_B, "AUDIO CORE", C_WHITE);
    cv_text(12, 48, &FONT_XS, "USB AUDIO MANIPULATOR", C_GRAY);
    cv_text(12, 82, &FONT_B, MODE_NAME[settings.mode],
            settings.enabled ? C_HI : C_DIM);
    cv_text(12, 112, &FONT_XS, settings.enabled ? "EFFECT ON" : "BYPASS", C_WHITE);
    cv_text(12, 148, &FONT_XS, "P1", C_GRAY);
    cv_text(36, 144, &FONT_B, p1, C_WHITE);
    if (mode_uses_p2()) {
        cv_text(84, 148, &FONT_XS, "P2", C_GRAY);
        cv_text(108, 144, &FONT_B, p2, C_WHITE);
    }
    cv_text(156, 148, &FONT_XS, "MIX", C_GRAY);
    cv_text(192, 144, &FONT_B, mix, C_WHITE);
    cv_text(12, 190, &FONT_XS, "SEL: NEXT MODE   FX: BYPASS", C_GRAY);
    cv_text(12, 208, &FONT_XS,
            settings.mode == DSP_SHATTER ? "K1: SLICE SIZE  K2: CHAOS" :
            settings.mode == DSP_FREEZE ? "K1: WINDOW  K2: SPEED" :
            settings.mode == DSP_REVERSE ? "K1: WINDOW  K2: SPEED" :
            settings.mode == DSP_MICROLOOP ? "K1: LOOP  K2: RATE" :
            settings.mode == DSP_PITCHGRAIN ? "K1: GRAIN  K2: PITCH" :
            "K1: CHARACTER  K2: MOTION  K3: MIX", C_GRAY);
    if (settings_dirty)
        cv_text(220, 16, &FONT_XS, "*", C_HI);
    cv_blit(0, 0);
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    plat_glow(1);
    draw();
}

static void change_parameter(uint8_t *value, int32_t delta)
{
    int32_t next = (int32_t)*value + delta * 2;
    if (next < 0) next = 0;
    if (next > 100) next = 100;
    if ((uint8_t)next != *value) {
        *value = (uint8_t)next;
        settings_dirty = 1u;
    }
}

static void input(void)
{
    uint32_t buttons = plat_buttons();
    int32_t delta;

    if ((buttons & (1u << B_FX)) && !(last_buttons & (1u << B_FX))) {
        settings.enabled = (uint8_t)!settings.enabled;
        settings_dirty = 1u;
        app_say("EFFECT", settings.enabled ? "ON" : "BYPASS");
    }
    if ((buttons & (1u << B_SEL)) && !(last_buttons & (1u << B_SEL))) {
        settings.mode = (uint8_t)((settings.mode + 1u) % DSP_MODE_COUNT);
        settings_dirty = 1u;
        app_say("EFFECT", MODE_NAME[settings.mode]);
    }

    delta = plat_enc(EN_K1);
    if (delta) change_parameter(&settings.p1, delta);
    delta = plat_enc(EN_K2);
    if (delta && mode_uses_p2()) change_parameter(&settings.p2, delta);
    delta = plat_enc(EN_K3);
    if (delta) change_parameter(&settings.mix, delta);

    if ((buttons & (1u << B_SAVE)) && !(last_buttons & (1u << B_SAVE))) {
        if (plat_store_save(OBJ_SETTINGS, &settings, sizeof settings) == 0) {
            settings_dirty = 0u;
            app_say("SETTINGS", "SAVED");
        } else {
            app_say("SAVE", "FAILED");
        }
    }

    last_buttons = buttons;
    plat_leds(settings.enabled ? (1u << B_FX) : 0u, 0);
}

void app_frame(void) { input(); speak(); draw(); }
void app_input_only(void) { input(); }

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "mode"))
        *got = settings.mode;
    else if (!strcmp(what, "enabled"))
        *got = settings.enabled;
    else if (!strcmp(what, "mix"))
        *got = settings.mix;
    else if (!strcmp(what, "p1"))
        *got = settings.p1;
    else if (!strcmp(what, "p2"))
        *got = settings.p2;
    else if (!strcmp(what, "dirty"))
        *got = settings_dirty;
    else if (!strcmp(what, "app_renders_in"))
        *got = (int)renders_with_input;
    else if (!strcmp(what, "spectral_frozen"))
        *got = (int)dsp_spectral_frozen();
    else if (!strcmp(what, "spectral_peak"))
        *got = (int)dsp_spectral_peak();
    else if (!strcmp(what, "buffer_frozen"))
        *got = (int)dsp_buffer_frozen();
    else if (!strcmp(what, "buffer_peak"))
        *got = (int)dsp_buffer_peak();
    else
        return 0;
    return 1;
}
#endif
