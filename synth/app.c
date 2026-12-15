/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE Synth: eight-voice wavetable/FM instrument.
 */
#include "fastmath.h"
#include "dsp/synth.h"

#define SETTINGS_MAGIC 0x41435359u
#define PI2 6.2831853071795864769f

typedef struct {
    uint32_t magic;
    uint8_t wave, fm, attack, decay, sustain, release, cutoff, resonance;
    uint8_t ratio, index, lfo_rate, lfo_depth;
    uint8_t octave;
} synth_settings_t;

static synth_settings_t set;
static uint8_t dirty;
static uint32_t last_buttons;
static uint32_t key_mask;
static uint8_t page;

/* Main-loop key events cross into the audio callback through a small SPSC queue. */
typedef struct { uint8_t note, velocity; } note_event_t;
static note_event_t note_events[32];
static volatile uint8_t event_head, event_tail;

static void queue_note(uint8_t note, uint8_t velocity)
{
    uint8_t head = event_head;
    if ((uint8_t)(head - event_tail) >= 32u) return;
    note_events[head & 31u].note = note;
    note_events[head & 31u].velocity = velocity;
    event_head = (uint8_t)(head + 1u);
}

static const char *const waves[] = {"SINE", "TRIANGLE", "SAW", "PULSE"};
static const char *const BTN_NAME[] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC", "OCT-", "OCT+"};

static void defaults(void)
{
    set.magic = SETTINGS_MAGIC;
    set.wave = 0; set.fm = 0; set.attack = 4; set.decay = 24;
    set.sustain = 78; set.release = 22; set.cutoff = 100;
    set.resonance = 8; set.ratio = 25; set.index = 28;
    set.lfo_rate = 18; set.lfo_depth = 0; set.octave = 0;
}

static void load_settings(void)
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set ||
        set.magic != SETTINGS_MAGIC || set.wave >= 4 || set.fm > 1 || set.octave > 4 ||
        set.attack > 100 || set.decay > 100 || set.sustain > 100 || set.release > 100 ||
        set.cutoff > 100 || set.resonance > 100 || set.ratio > 100 || set.index > 100 ||
        set.lfo_rate > 100 || set.lfo_depth > 100)
        defaults();
    dirty = 0;
}

static void params(synth_params_t *p)
{
    p->wave = set.wave;
    p->fm_enabled = set.fm;
    p->fm_algorithm = 0;
    p->unison = 0;
    p->level = 0.85f;
    p->attack = 0.001f + (float)set.attack * 0.025f;
    p->decay = 0.01f + (float)set.decay * 0.12f;
    p->sustain = (float)set.sustain / 100.0f;
    p->release = 0.01f + (float)set.release * 0.12f;
    p->cutoff = 80.0f + (float)set.cutoff * 175.0f;
    p->resonance = (float)set.resonance / 100.0f;
    p->fm_ratio = 0.25f + (float)set.ratio * 0.1575f;
    p->fm_index = (float)set.index * 0.12f;
    p->lfo_rate = 0.1f + (float)set.lfo_rate * 0.15f;
    p->lfo_depth = (float)set.lfo_depth / 100.0f;
}

void app_init(void)
{
    load_settings();
    synth_init();
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    synth_params_t p;
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t status = (pkt >> 8) & 0xFFu;
        uint32_t note = (pkt >> 16) & 0x7Fu;
        uint32_t velocity = pkt >> 24;
        if ((status & 0xF0u) == 0x90u && velocity) {
            synth_note_on((uint8_t)note, (uint8_t)velocity);
        } else if ((status & 0xF0u) == 0x80u || (status & 0xF0u) == 0x90u) {
            synth_note_off((uint8_t)note);
        } else if ((status & 0xF0u) == 0xB0u && (pkt >> 16 & 0x7Fu) == 123u) {
            synth_all_notes_off();
        }
    }
    while (event_tail != event_head) {
        note_event_t ev = note_events[event_tail & 31u];
        event_tail = (uint8_t)(event_tail + 1u);
        if (ev.velocity) synth_note_on(ev.note, ev.velocity);
        else synth_note_off(ev.note);
    }
    params(&p);
    synth_process(lr, n, &p, master_q12);
}

void app_panic(void) { event_tail = event_head; synth_all_notes_off(); }

void app_say(const char *a, const char *b)
{
    char msg[64];
    uint32_t i = 0;
    while (a && *a && i < 30u) msg[i++] = *a++;
    if (b && *b && i < 62u) {
        msg[i++] = ' ';
        while (*b && i < 62u) msg[i++] = *b++;
    }
    msg[i] = 0;
    if (ann_on()) ann_say(msg, 0, ANN_NOW);
}

static void add_value(uint8_t *v, int32_t d)
{
    int32_t x = (int32_t)*v + d * 2;
    if (x < 0) x = 0;
    if (x > 100) x = 100;
    if (*v != (uint8_t)x) { *v = (uint8_t)x; dirty = 1; }
}

static void input(void)
{
    uint32_t buttons = plat_buttons(), keys, k;
    int32_t d;
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; ++k) {
        uint32_t bit = 1u << k;
        uint8_t note = (uint8_t)(53 + k + (int32_t)set.octave * 12);
        if ((keys & bit) && !(key_mask & bit)) {
            uint32_t vel = touch_vel(k);
            queue_note(note, (uint8_t)vel);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | vel << 24, TO_USB);
        } else if (!(keys & bit) && (key_mask & bit)) {
            queue_note(note, 0u);
            plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)note << 16, TO_USB);
        }
    }
    key_mask = keys;
    if ((buttons & (1u << B_FX)) && !(last_buttons & (1u << B_FX))) {
        set.fm ^= 1u; dirty = 1u;
        app_say("FM", set.fm ? "ON" : "OFF");
    }
    if ((buttons & (1u << B_SEL)) && !(last_buttons & (1u << B_SEL))) {
        set.wave = (uint8_t)((set.wave + 1u) % 4u); dirty = 1u;
        app_say("WAVE", waves[set.wave]);
    }
    if ((buttons & (1u << B_ENV)) && !(last_buttons & (1u << B_ENV))) {
        page = 1u; app_say("PAGE", "ENVELOPE");
    }
    if ((buttons & (1u << B_LFO)) && !(last_buttons & (1u << B_LFO))) {
        page = 2u; app_say("PAGE", "MODULATION");
    }
    if ((buttons & (1u << B_HOME)) && !(last_buttons & (1u << B_HOME))) {
        page = 0u; app_say("PAGE", "OSCILLATOR");
    }
    if ((buttons & (1u << B_OCTDN)) && !(last_buttons & (1u << B_OCTDN)) && set.octave)
        --set.octave, dirty = 1u;
    if ((buttons & (1u << B_OCTUP)) && !(last_buttons & (1u << B_OCTUP)) && set.octave < 4)
        ++set.octave, dirty = 1u;

    d = plat_enc(EN_K1);
    if (d) add_value(page == 1u ? &set.attack : page == 2u ? &set.lfo_rate : &set.cutoff, d);
    d = plat_enc(EN_K2);
    if (d) add_value(page == 1u ? &set.decay : page == 2u ? &set.lfo_depth : &set.resonance, d);
    d = plat_enc(EN_K3);
    if (d) add_value(page == 1u ? &set.sustain : &set.ratio, d);
    d = plat_enc(EN_K4);
    if (d) add_value(page == 1u ? &set.release : &set.index, d);
    d = plat_enc(EN_PRESET);
    if (d) {
        { int32_t w = ((int32_t)set.wave + d) % 4; if (w < 0) w += 4; set.wave = (uint8_t)w; }
        dirty = 1u;
        app_say("WAVE", waves[set.wave]);
    }
    if ((buttons & (1u << B_SAVE)) && !(last_buttons & (1u << B_SAVE))) {
        if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
            dirty = 0; app_say("PATCH", "SAVED");
        } else app_say("SAVE", "FAILED");
    }
    last_buttons = buttons;
    plat_leds(buttons, keys);
}

void app_ui_init(void)
{
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    plat_glow(1);
}

static void draw(void)
{
    cv_begin(240, 240, C_BLACK);
    cv_text(10, 14, &FONT_B, "AUDIO CORE", C_WHITE);
    cv_text(10, 40, &FONT_XS, "POLY WAVETABLE / FM", C_GRAY);
    cv_text(10, 76, &FONT_B, waves[set.wave], C_HI);
    cv_text(150, 76, &FONT_B, set.fm ? "FM ON" : "FM OFF", C_WHITE);
    cv_text(10, 106, &FONT_XS, page == 1u ? "ENVELOPE" : page == 2u ? "MODULATION" : "OSC / FILTER", C_HI);
    if (page == 1u) {
        cv_text(10, 126, &FONT_XS, "K1 ATTACK   K2 DECAY", C_GRAY);
        cv_text(10, 146, &FONT_XS, "K3 SUSTAIN  K4 RELEASE", C_GRAY);
    } else if (page == 2u) {
        cv_text(10, 126, &FONT_XS, "K1 LFO RATE K2 LFO DEPTH", C_GRAY);
        cv_text(10, 146, &FONT_XS, "K3 FM RATIO K4 FM INDEX", C_GRAY);
    } else {
        cv_text(10, 126, &FONT_XS, "K1 CUTOFF   K2 RESONANCE", C_GRAY);
        cv_text(10, 146, &FONT_XS, "K3 FM RATIO K4 FM INDEX", C_GRAY);
    }
    cv_text(10, 172, &FONT_XS, "SEL WAVE  FX FM  SAVE PATCH", C_GRAY);
    cv_text(10, 188, &FONT_XS, "ENV / LFO PAGES  HOME RESET", C_GRAY);
    cv_text(10, 198, &FONT_XS, "MIDI IN: USB / TRS", C_GRAY);
    if (dirty) cv_text(220, 14, &FONT_XS, "*", C_HI);
    cv_blit(0, 0);
}

void app_frame(void)
{
    input();
    if (ann_on() && ann_where()) {
        char msg[80];
        (void)msg;
        ann_tick(plat_ms());
    }
    draw();
}

void app_input_only(void) { input(); }

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "voices")) *got = (int)synth_active_voices();
    else if (!strcmp(what, "wave")) *got = set.wave;
    else if (!strcmp(what, "fm")) *got = set.fm;
    else if (!strcmp(what, "dirty")) *got = dirty;
    else return 0;
    return 1;
}
#endif
