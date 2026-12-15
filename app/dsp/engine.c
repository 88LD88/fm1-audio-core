/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE DSP engine: low/high-pass, drive, tremolo, bitcrush, compressor and stereo delay.
 */
#include "plat.h"
#include "fastmath.h"
#include "engine.h"

#define AUDIO_MAX 8388607.0f
#define TWO_PI 6.2831853071795864769f
#define SAMPLE_RATE 44100.0f
#define DELAY_FRAMES 16384u
#define DELAY_MASK (DELAY_FRAMES - 1u)

/* 372 ms maximum stereo delay at 44.1 kHz. The linker accounts for this in .pool. */
static int32_t delay_buffer[DELAY_FRAMES * 2u] PLAT_POOL;
static uint32_t delay_write;
static float filter_l, filter_r;
static float tremolo_phase;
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

void dsp_init(void)
{
    delay_write = 0;
    filter_l = filter_r = 0.0f;
    tremolo_phase = 0.0f;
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

    for (i = 0; i < frames; ++i) {
        float dry_l = in ? (float)in[2u * i] : 0.0f;
        float dry_r = in ? (float)in[2u * i + 1u] : 0.0f;
        float wet_l = dry_l, wet_r = dry_r;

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
        }

        /* Keep the delay history warm when another effect is selected. */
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
