/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE Synth: eight-voice wavetable and four-operator FM engine.
 */
#include "fastmath.h"
#include "plat.h"
#include "synth.h"

#define SR 44100.0f
#define PI2 6.2831853071795864769f
#define MAX24 8388607.0f
#define VOICES 8u
#define TABLE_BITS 8u
#define TABLE_SIZE (1u << TABLE_BITS)
#define TABLE_MASK (TABLE_SIZE - 1u)

typedef struct {
    uint8_t note;
    uint8_t velocity;
    uint8_t gate;
    uint8_t stage;
    float phase[4];
    float env;
    float release_step;
    uint32_t age;
} voice_t;

enum { ENV_OFF, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };
static voice_t voices[VOICES];
static float wave_table[SYNTH_WAVE_COUNT][TABLE_SIZE] PLAT_POOL;
static uint32_t age_counter;
static float lfo_phase;
static float filter_l, filter_r;

static float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

static float wrap_phase(float p)
{
    if (p >= 1.0f) p -= (float)(int)p;
    if (p < 0.0f) p += 1.0f;
    return p;
}

static float oscillator(float phase, uint8_t wave)
{
    float position = wrap_phase(phase) * (float)TABLE_SIZE;
    uint32_t index = (uint32_t)position & TABLE_MASK;
    uint32_t next = (index + 1u) & TABLE_MASK;
    float fraction = position - (float)(uint32_t)position;
    const float *table = wave_table[wave % SYNTH_WAVE_COUNT];
    return table[index] + (table[next] - table[index]) * fraction;
}

static float envelope(voice_t *v, const synth_params_t *p)
{
    float step;
    switch (v->stage) {
    case ENV_ATTACK:
        step = 1.0f / (clampf(p->attack, 0.001f, 8.0f) * SR);
        v->env += step;
        if (v->env >= 1.0f) { v->env = 1.0f; v->stage = ENV_DECAY; }
        break;
    case ENV_DECAY:
        step = (1.0f - clampf(p->sustain, 0.0f, 1.0f)) /
               (clampf(p->decay, 0.001f, 8.0f) * SR);
        v->env -= step;
        if (v->env <= p->sustain) { v->env = p->sustain; v->stage = ENV_SUSTAIN; }
        break;
    case ENV_SUSTAIN:
        v->env = clampf(p->sustain, 0.0f, 1.0f);
        break;
    case ENV_RELEASE:
        v->env -= v->release_step;
        if (v->env <= 0.00001f) { v->env = 0.0f; v->stage = ENV_OFF; }
        break;
    default:
        v->env = 0.0f;
        break;
    }
    return v->env;
}

void synth_init(void)
{
    uint32_t i, j;
    for (i = 0; i < VOICES; ++i) {
        voices[i].note = 0;
        voices[i].velocity = 0;
        voices[i].gate = 0;
        voices[i].stage = ENV_OFF;
        voices[i].env = 0.0f;
        for (j = 0; j < 4; ++j) voices[i].phase[j] = 0.0f;
    }
    age_counter = 0;
    lfo_phase = filter_l = filter_r = 0.0f;
    for (i = 0; i < TABLE_SIZE; ++i) {
        float phase = (float)i / (float)TABLE_SIZE;
        wave_table[SYNTH_WAVE_SINE][i] = fm_sinf(phase * PI2);
        wave_table[SYNTH_WAVE_TRIANGLE][i] = 1.0f - 4.0f * (phase < 0.5f ? phase : 1.0f - phase);
        wave_table[SYNTH_WAVE_SAW][i] = 2.0f * phase - 1.0f;
        wave_table[SYNTH_WAVE_PULSE][i] = phase < 0.5f ? 1.0f : -1.0f;
    }
}

void synth_note_on(uint8_t note, uint8_t velocity)
{
    uint32_t i, pick = 0;
    uint32_t oldest = 0xFFFFFFFFu;
    if (!velocity) { synth_note_off(note); return; }
    for (i = 0; i < VOICES; ++i) {
        if (voices[i].stage != ENV_OFF && voices[i].note == note) { pick = i; break; }
        if (voices[i].stage == ENV_OFF) { pick = i; oldest = 0; break; }
        if (voices[i].age < oldest) { oldest = voices[i].age; pick = i; }
    }
    voices[pick].note = note;
    voices[pick].velocity = velocity;
    voices[pick].gate = 1;
    voices[pick].stage = ENV_ATTACK;
    voices[pick].env = 0.0f;
    voices[pick].age = ++age_counter;
}

void synth_note_off(uint8_t note)
{
    uint32_t i;
    for (i = 0; i < VOICES; ++i) {
        if (voices[i].stage != ENV_OFF && voices[i].note == note && voices[i].gate) {
            voices[i].gate = 0;
            voices[i].stage = ENV_RELEASE;
            /* release_step is refreshed by synth_process using the current release time */
        }
    }
}

void synth_all_notes_off(void)
{
    uint32_t i;
    for (i = 0; i < VOICES; ++i) {
        voices[i].gate = 0;
        voices[i].stage = ENV_OFF;
        voices[i].env = 0.0f;
    }
}

uint32_t synth_active_voices(void)
{
    uint32_t i, n = 0;
    for (i = 0; i < VOICES; ++i) if (voices[i].stage != ENV_OFF) ++n;
    return n;
}

void synth_process(int32_t *stereo, uint32_t frames, const synth_params_t *p, uint32_t master_q12)
{
    uint32_t n, i;
    float master = (float)master_q12 / 4096.0f;
    float cutoff = clampf(p->cutoff, 40.0f, 18000.0f);
    float f = 2.0f * fm_sinf(0.5f * PI2 * cutoff / SR);
    float resonance = clampf(p->resonance, 0.0f, 0.9f);
    float damping = 2.0f * (1.0f - resonance * 0.92f);
    float lfo_inc = clampf(p->lfo_rate, 0.01f, 20.0f) / SR;
    for (i = 0; i < frames; ++i) {
        float mix = 0.0f;
        float lfo;
        lfo_phase = wrap_phase(lfo_phase + lfo_inc);
        lfo = fm_sinf(lfo_phase * PI2);
        for (n = 0; n < VOICES; ++n) {
            voice_t *v = &voices[n];
            float hz, base_inc, env, amp, sig;
            float phase_mod = 0.0f;
            if (v->stage == ENV_OFF) continue;
            if (!v->gate && v->stage == ENV_RELEASE)
                v->release_step = v->env / (clampf(p->release, 0.005f, 12.0f) * SR);
            env = envelope(v, p);
            if (v->stage == ENV_OFF) continue;
            hz = 440.0f * fm_exp2f(((float)v->note - 69.0f) / 12.0f);
            hz *= fm_exp2f(lfo * clampf(p->lfo_depth, 0.0f, 1.0f) * 0.5f / 12.0f);
            base_inc = hz / SR;
            if (p->fm_enabled) {
                float mod1 = oscillator(v->phase[1], SYNTH_WAVE_SINE);
                float mod2 = oscillator(v->phase[2], SYNTH_WAVE_SINE);
                float mod3 = oscillator(v->phase[3], SYNTH_WAVE_SINE);
                float index = clampf(p->fm_index, 0.0f, 12.0f);
                phase_mod = (mod1 + mod2 * 0.35f + mod3 * 0.15f) * index;
                v->phase[1] = wrap_phase(v->phase[1] + base_inc * clampf(p->fm_ratio, 0.25f, 16.0f));
                v->phase[2] = wrap_phase(v->phase[2] + base_inc * 2.0f);
                v->phase[3] = wrap_phase(v->phase[3] + base_inc * 3.0f);
            }
            sig = oscillator(wrap_phase(v->phase[0] + phase_mod / PI2), p->wave);
            v->phase[0] = wrap_phase(v->phase[0] + base_inc);
            amp = (float)v->velocity / 127.0f;
            mix += sig * env * amp;
        }
        mix *= 0.12f * clampf(p->level, 0.0f, 1.0f);
        /* Two-integrator state-variable low-pass: filter_l is low, filter_r is band. */
        {
            float high = mix - filter_l - damping * filter_r;
            filter_r += f * high;
            filter_l += f * filter_r;
            mix = filter_l;
        }
        mix *= master * MAX24;
        mix = clampf(mix, -MAX24, MAX24);
        stereo[2u * i] = (int32_t)mix;
        stereo[2u * i + 1u] = (int32_t)mix;
    }
}
