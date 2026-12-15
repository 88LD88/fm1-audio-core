/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE DSP: stereo audio manipulation and effects.
 * All modes process the incoming USB audio stream; no note or oscillator voices.
 */
#include "plat.h"
#include "fastmath.h"
#include "engine.h"

#define AUDIO_MAX 8388607.0f
#define TWO_PI 6.2831853071795864769f
#define SAMPLE_RATE 44100.0f
#define DELAY_FRAMES 16384u
#define DELAY_MASK (DELAY_FRAMES - 1u)
#define MANIP_FRAMES 4096u
#define MANIP_MASK (MANIP_FRAMES - 1u)

/* 372 ms stereo delay and 93 ms stereo capture buffer, both in the pool. */
static int32_t delay_buffer[DELAY_FRAMES * 2u] PLAT_POOL;
static int32_t manip_buffer[MANIP_FRAMES * 2u] PLAT_POOL;
static uint32_t delay_write;
static uint32_t manip_write;
static uint32_t manip_filled;
static uint32_t stutter_phase; /* Q8.8 playback phase */
static uint32_t grain_phase;
static uint32_t grain_start_a, grain_start_b;
static uint8_t grain_ready;
static uint32_t stutter_start;
static uint8_t stutter_captured;
static float filter_l, filter_r;
static float tremolo_phase;
static float ring_phase;
static float comp_env_l, comp_env_r;
static uint32_t crush_count;
static int32_t crush_l, crush_r;

static float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

static int32_t clamp_sample(float x)
{
    x = clampf(x, -AUDIO_MAX, AUDIO_MAX);
    return (int32_t)x;
}

static uint32_t wrap_index(int32_t index)
{
    return (uint32_t)index & MANIP_MASK;
}

static float read_grain(uint32_t channel, uint32_t start, float phase, uint32_t length, float speed)
{
    float offset = phase * (float)length * speed;
    int32_t whole = (int32_t)offset;
    float frac;
    int32_t index;
    float a, b, window;
    if ((float)whole > offset) --whole;
    frac = offset - (float)whole;
    index = (int32_t)start + whole;
    a = (float)manip_buffer[2u * wrap_index(index) + channel];
    b = (float)manip_buffer[2u * wrap_index(index + 1) + channel];
    window = 1.0f - (phase < 0.5f ? (1.0f - 2.0f * phase) : (2.0f * phase - 1.0f));
    return (a + (b - a) * frac) * window;
}

void dsp_init(void)
{
    delay_write = 0;
    manip_write = 0;
    manip_filled = 0;
    stutter_phase = 0;
    grain_phase = 0;
    grain_start_a = grain_start_b = 0;
    grain_ready = 0;
    stutter_start = 0;
    stutter_captured = 0;
    filter_l = filter_r = 0.0f;
    tremolo_phase = 0.0f;
    ring_phase = 0.0f;
    comp_env_l = comp_env_r = 0.0f;
    crush_count = 0;
    crush_l = crush_r = 0;
}

void dsp_process(int32_t *out, const int32_t *in, uint32_t frames, const dsp_params_t *p)
{
    uint32_t i;
    uint32_t mode = p->mode < DSP_MODE_COUNT ? p->mode : DSP_LOWPASS;
    float mix = (float)p->mix * 0.01f;
    float cutoff = 100.0f + (float)p->p1 * 179.0f;
    float x = TWO_PI * cutoff / SAMPLE_RATE;
    float alpha = x / (1.0f + x);
    float drive = 1.0f + (float)p->p1 * 0.10f;
    float tremolo_rate = 0.1f + (float)p->p1 * 0.119f;
    float tremolo_depth = (float)p->p2 * 0.01f;
    uint32_t crush_bits = 4u + (uint32_t)p->p1 * 12u / 100u;
    int32_t crush_step = (int32_t)1u << (24u - crush_bits);
    uint32_t crush_hold = 1u + (uint32_t)p->p2 * 31u / 100u;
    float threshold = 0.05f + (float)p->p1 * 0.0075f;
    float ratio = 1.0f + (float)p->p2 * 0.09f;
    float delay_feedback = (float)p->p2 * 0.0085f;
    uint32_t delay_samples = 441u + (uint32_t)p->p1 * (15435u - 441u) / 100u;
    float ring_rate = 20.0f + (float)p->p1 * 9.8f;
    float fold_gain = 1.0f + (float)p->p1 * 0.12f;
    float fold_bias = ((float)p->p2 - 50.0f) * 0.02f;
    uint32_t loop_length = 128u + (uint32_t)p->p1 * 3968u / 100u;
    float stutter_rate = 0.5f + (float)p->p2 * 0.015f;
    uint32_t grain_length = 256u + (uint32_t)p->p1 * 1792u / 100u;
    float grain_speed = ((float)p->p2 - 50.0f) * 0.02f;

    for (i = 0; i < frames; ++i) {
        float dry_l = in ? (float)in[2u * i] : 0.0f;
        float dry_r = in ? (float)in[2u * i + 1u] : 0.0f;
        float wet_l = dry_l, wet_r = dry_r;

        /* Stutter freezes a captured loop; granular mode keeps a rolling history. */
        if (mode != DSP_STUTTER) stutter_captured = 0u;
        if (mode != DSP_STUTTER || !stutter_captured) {
            manip_buffer[2u * manip_write] = clamp_sample(dry_l);
            manip_buffer[2u * manip_write + 1u] = clamp_sample(dry_r);
            manip_write = (manip_write + 1u) & MANIP_MASK;
            if (manip_filled < MANIP_FRAMES) ++manip_filled;
        }

        switch (mode) {
        case DSP_LOWPASS:
            filter_l += alpha * (dry_l - filter_l);
            filter_r += alpha * (dry_r - filter_r);
            wet_l = filter_l;
            wet_r = filter_r;
            break;

        case DSP_HIGHPASS:
            filter_l += alpha * (dry_l - filter_l);
            filter_r += alpha * (dry_r - filter_r);
            wet_l = dry_l - filter_l;
            wet_r = dry_r - filter_r;
            break;

        case DSP_DRIVE: {
            float l = dry_l / AUDIO_MAX, r = dry_r / AUDIO_MAX;
            float gl = (1.0f + drive) / (1.0f + drive * (l < 0.0f ? -l : l));
            float gr = (1.0f + drive) / (1.0f + drive * (r < 0.0f ? -r : r));
            wet_l = clampf(l * gl, -1.0f, 1.0f) * AUDIO_MAX;
            wet_r = clampf(r * gr, -1.0f, 1.0f) * AUDIO_MAX;
            break;
        }

        case DSP_TREMOLO: {
            float lfo, gain;
            tremolo_phase += tremolo_rate / SAMPLE_RATE;
            if (tremolo_phase >= 1.0f) tremolo_phase -= 1.0f;
            lfo = 0.5f + 0.5f * fm_sinf(tremolo_phase * TWO_PI);
            gain = 1.0f - tremolo_depth + tremolo_depth * lfo;
            wet_l = dry_l * gain;
            wet_r = dry_r * gain;
            break;
        }

        case DSP_BITCRUSH:
            if (!crush_count) {
                crush_l = (dry_l / (float)crush_step) * crush_step;
                crush_r = (dry_r / (float)crush_step) * crush_step;
                crush_count = crush_hold;
            }
            --crush_count;
            wet_l = (float)crush_l;
            wet_r = (float)crush_r;
            break;

        case DSP_COMPRESSOR: {
            float al = (dry_l < 0.0f ? -dry_l : dry_l) / AUDIO_MAX;
            float ar = (dry_r < 0.0f ? -dry_r : dry_r) / AUDIO_MAX;
            float gl = 1.0f, gr = 1.0f;
            float coeff_l = al > comp_env_l ? 0.12f : 0.0015f;
            float coeff_r = ar > comp_env_r ? 0.12f : 0.0015f;
            comp_env_l += coeff_l * (al - comp_env_l);
            comp_env_r += coeff_r * (ar - comp_env_r);
            if (comp_env_l > threshold)
                gl = (threshold + (comp_env_l - threshold) / ratio) / (comp_env_l + 0.000001f);
            if (comp_env_r > threshold)
                gr = (threshold + (comp_env_r - threshold) / ratio) / (comp_env_r + 0.000001f);
            wet_l = dry_l * gl;
            wet_r = dry_r * gr;
            break;
        }

        case DSP_DELAY: {
            uint32_t read = (delay_write - delay_samples) & DELAY_MASK;
            float dl = (float)delay_buffer[2u * read];
            float dr = (float)delay_buffer[2u * read + 1u];
            wet_l = dl;
            wet_r = dr;
            delay_buffer[2u * delay_write] = clamp_sample(dry_l + dl * delay_feedback);
            delay_buffer[2u * delay_write + 1u] = clamp_sample(dry_r + dr * delay_feedback);
            break;
        }

        case DSP_WAVEFOLD: {
            float l = dry_l / AUDIO_MAX * fold_gain + fold_bias + 16.0f;
            float r = dry_r / AUDIO_MAX * fold_gain + fold_bias + 16.0f;
            l -= (float)(int32_t)(l * 0.25f) * 4.0f;
            r -= (float)(int32_t)(r * 0.25f) * 4.0f;
            if (l > 2.0f) l = 4.0f - l;
            if (r > 2.0f) r = 4.0f - r;
            wet_l = (l - 1.0f) * AUDIO_MAX;
            wet_r = (r - 1.0f) * AUDIO_MAX;
            break;
        }

        case DSP_RINGMOD: {
            float carrier, gain;
            ring_phase += ring_rate / SAMPLE_RATE;
            if (ring_phase >= 1.0f) ring_phase -= 1.0f;
            carrier = fm_sinf(ring_phase * TWO_PI);
            gain = carrier;
            wet_l = dry_l * gain;
            wet_r = dry_r * gain;
            break;
        }

        case DSP_STUTTER: {
            uint32_t read;
            if (!stutter_captured && manip_filled >= loop_length) {
                stutter_start = (manip_write - loop_length) & MANIP_MASK;
                stutter_captured = 1u;
                stutter_phase = 0u;
            }
            if (stutter_captured) {
                read = (stutter_start + (stutter_phase >> 8)) & MANIP_MASK;
                wet_l = (float)manip_buffer[2u * read];
                wet_r = (float)manip_buffer[2u * read + 1u];
                /* If the capture window is empty, never mute the live input. */
                if (wet_l == 0.0f && wet_r == 0.0f) {
                    wet_l = dry_l;
                    wet_r = dry_r;
                }
                stutter_phase += (uint32_t)(stutter_rate * 256.0f);
                if (stutter_phase >= (loop_length << 8)) stutter_phase %= (loop_length << 8);
            }
            break;
        }

        case DSP_GRAIN: {
            float phase = (float)grain_phase / (float)grain_length;
            float phase_b = phase < 0.5f ? phase + 0.5f : phase - 0.5f;
            uint32_t source_start = (manip_write - 64u - (grain_speed >= 0.0f ? grain_length : 0u)) & MANIP_MASK;
            if (manip_filled >= grain_length + 64u) {
                if (!grain_ready) {
                    grain_start_a = source_start;
                    grain_start_b = (source_start + (uint32_t)(grain_length * 0.5f * grain_speed)) & MANIP_MASK;
                    grain_phase = 0u;
                    phase = 0.0f;
                    phase_b = 0.5f;
                    grain_ready = 1u;
                }
                if (grain_phase == 0u) grain_start_a = source_start;
                if (grain_phase == grain_length / 2u) grain_start_b = source_start;
                wet_l = read_grain(0u, grain_start_a, phase, grain_length, grain_speed) +
                        read_grain(0u, grain_start_b, phase_b, grain_length, grain_speed);
                wet_r = read_grain(1u, grain_start_a, phase, grain_length, grain_speed) +
                        read_grain(1u, grain_start_b, phase_b, grain_length, grain_speed);
            }
            ++grain_phase;
            if (grain_phase >= grain_length) grain_phase = 0u;
            break;
        }
        }

        /* Keep delay history warm while another effect is selected. */
        if (mode != DSP_DELAY) {
            delay_buffer[2u * delay_write] = clamp_sample(dry_l);
            delay_buffer[2u * delay_write + 1u] = clamp_sample(dry_r);
        }
        delay_write = (delay_write + 1u) & DELAY_MASK;

        if (!p->enabled) {
            wet_l = dry_l;
            wet_r = dry_r;
        } else {
            wet_l = dry_l + (wet_l - dry_l) * mix;
            wet_r = dry_r + (wet_r - dry_r) * mix;
        }
        out[2u * i] = clamp_sample(wet_l);
        out[2u * i + 1u] = clamp_sample(wet_r);
    }
}
