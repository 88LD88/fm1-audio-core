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
#define FFT_SIZE 256u
#define FFT_MASK (FFT_SIZE - 1u)
#define FFT_HALF (FFT_SIZE / 2u)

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
static uint32_t shatter_phase, shatter_start, shatter_length;
static uint32_t shatter_rng;
static uint32_t freeze_start, freeze_length, freeze_phase;
static uint8_t freeze_captured;
static uint32_t buffer_activity;
static uint32_t micro_start, micro_phase, micro_length;
static uint8_t micro_captured;
static uint32_t pitch_phase;
static uint32_t pitch_start_a, pitch_start_b;
static uint8_t pitch_ready;
static float smooth_p1, smooth_p2, smooth_mix, mode_fade;
static uint32_t previous_mode;
static float filter_l, filter_r;
static float tremolo_phase;
static float ring_phase;
static float comp_env_l, comp_env_r;
static uint32_t crush_count;
static int32_t crush_l, crush_r;

/* 256-point stereo spectral freeze. All storage is static and pool-resident. */
static float spec_re_l[FFT_SIZE] PLAT_POOL, spec_im_l[FFT_SIZE] PLAT_POOL;
static float spec_re_r[FFT_SIZE] PLAT_POOL, spec_im_r[FFT_SIZE] PLAT_POOL;
static float spec_tmp_re_l[FFT_SIZE] PLAT_POOL, spec_tmp_im_l[FFT_SIZE] PLAT_POOL;
static float spec_tmp_re_r[FFT_SIZE] PLAT_POOL, spec_tmp_im_r[FFT_SIZE] PLAT_POOL;
static float spectral_loop_l[FFT_SIZE] PLAT_POOL, spectral_loop_r[FFT_SIZE] PLAT_POOL;
static float fft_tw_re[FFT_HALF] PLAT_POOL, fft_tw_im[FFT_HALF] PLAT_POOL;
static float fft_window[FFT_SIZE] PLAT_POOL;
static uint32_t spectral_capture_pos, spectral_play_pos;
static uint8_t spectral_frozen;
static float spectral_peak;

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

static void fft_complex(float *re, float *im, uint32_t inverse)
{
    uint32_t i, j = 0, len;
    for (i = 1; i < FFT_SIZE; ++i) {
        uint32_t bit = FFT_HALF;
        while (j & bit) { j ^= bit; bit >>= 1; }
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (len = 2u; len <= FFT_SIZE; len <<= 1u) {
        uint32_t half = len >> 1u, step = FFT_SIZE / len, base;
        for (base = 0; base < FFT_SIZE; base += len) {
            uint32_t k;
            for (k = 0; k < half; ++k) {
                uint32_t wi = k * step;
                float wr = fft_tw_re[wi];
                float wim = inverse ? -fft_tw_im[wi] : fft_tw_im[wi];
                uint32_t a = base + k, b = a + half;
                float tr = wr * re[b] - wim * im[b];
                float ti = wr * im[b] + wim * re[b];
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
    if (inverse) {
        float scale = 1.0f / (float)FFT_SIZE;
        for (i = 0; i < FFT_SIZE; ++i) { re[i] *= scale; im[i] *= scale; }
    }
}

static void spectral_make_frame(uint8_t shift_control, uint8_t blur_control)
{
    int32_t shift = ((int32_t)shift_control - 50) * 24 / 50;
    uint32_t radius = (uint32_t)blur_control * 6u / 100u;
    uint32_t k, d;
    fft_complex(spec_re_l, spec_im_l, 0u);
    fft_complex(spec_re_r, spec_im_r, 0u);

    for (k = 0; k < FFT_SIZE; ++k) {
        spec_tmp_re_l[k] = spec_re_l[k]; spec_tmp_im_l[k] = spec_im_l[k];
        spec_tmp_re_r[k] = spec_re_r[k]; spec_tmp_im_r[k] = spec_im_r[k];
        spec_re_l[k] = spec_im_l[k] = spec_re_r[k] = spec_im_r[k] = 0.0f;
    }
    spec_re_l[0] = spec_tmp_re_l[0]; spec_re_r[0] = spec_tmp_re_r[0];
    for (k = 1u; k < FFT_HALF; ++k) {
        int32_t dest = (int32_t)k + shift;
        if (dest > 0 && dest < (int32_t)FFT_HALF) {
            uint32_t mirror = FFT_SIZE - (uint32_t)dest;
            spec_re_l[dest] = spec_tmp_re_l[k]; spec_im_l[dest] = spec_tmp_im_l[k];
            spec_re_r[dest] = spec_tmp_re_r[k]; spec_im_r[dest] = spec_tmp_im_r[k];
            spec_re_l[mirror] = spec_tmp_re_l[k]; spec_im_l[mirror] = -spec_tmp_im_l[k];
            spec_re_r[mirror] = spec_tmp_re_r[k]; spec_im_r[mirror] = -spec_tmp_im_r[k];
        }
    }

    if (radius) {
        for (k = 0; k < FFT_SIZE; ++k) {
            spec_tmp_re_l[k] = spec_re_l[k]; spec_tmp_im_l[k] = spec_im_l[k];
            spec_tmp_re_r[k] = spec_re_r[k]; spec_tmp_im_r[k] = spec_im_r[k];
        }
        for (k = 1u; k < FFT_HALF; ++k) {
            float sl = 0.0f, sil = 0.0f, sr = 0.0f, sir = 0.0f, weight = 0.0f;
            for (d = 0u; d <= radius * 2u; ++d) {
                int32_t bin = (int32_t)k + (int32_t)d - (int32_t)radius;
                float w = (float)(radius + 1u - (d > radius ? d - radius : radius - d));
                if (bin > 0 && bin < (int32_t)FFT_HALF) {
                    sl += spec_tmp_re_l[bin] * w; sil += spec_tmp_im_l[bin] * w;
                    sr += spec_tmp_re_r[bin] * w; sir += spec_tmp_im_r[bin] * w;
                    weight += w;
                }
            }
            if (weight > 0.0f) {
                float il = sl / weight, iil = sil / weight;
                float ir = sr / weight, iir = sir / weight;
                uint32_t mirror = FFT_SIZE - k;
                spec_re_l[k] = il; spec_im_l[k] = iil;
                spec_re_r[k] = ir; spec_im_r[k] = iir;
                spec_re_l[mirror] = il; spec_im_l[mirror] = -iil;
                spec_re_r[mirror] = ir; spec_im_r[mirror] = -iir;
            }
        }
    }
    fft_complex(spec_re_l, spec_im_l, 1u);
    fft_complex(spec_re_r, spec_im_r, 1u);
    spectral_peak = 0.0f;
    for (k = 0; k < FFT_SIZE; ++k) {
        spectral_loop_l[k] = spec_re_l[k];
        spectral_loop_r[k] = spec_re_r[k];
        if (fm_fabsf(spec_re_l[k]) > spectral_peak) spectral_peak = fm_fabsf(spec_re_l[k]);
        if (fm_fabsf(spec_re_r[k]) > spectral_peak) spectral_peak = fm_fabsf(spec_re_r[k]);
    }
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
    shatter_phase = shatter_start = 0u;
    shatter_length = 128u;
    shatter_rng = 0x6D2B79F5u;
    freeze_start = freeze_length = freeze_phase = 0u;
    freeze_captured = 0u;
    buffer_activity = 0u;
    micro_start = micro_phase = micro_length = 0u;
    micro_captured = 0u;
    pitch_phase = pitch_start_a = pitch_start_b = 0u;
    pitch_ready = 0u;
    smooth_p1 = smooth_p2 = smooth_mix = 0.0f;
    mode_fade = 0.0f;
    previous_mode = DSP_MODE_COUNT;
    filter_l = filter_r = 0.0f;
    tremolo_phase = 0.0f;
    ring_phase = 0.0f;
    comp_env_l = comp_env_r = 0.0f;
    crush_count = 0;
    crush_l = crush_r = 0;
    spectral_capture_pos = spectral_play_pos = 0u;
    spectral_frozen = 0u;
    spectral_peak = 0.0f;
    for (uint32_t i = 0; i < FFT_HALF; ++i) {
        float phase = -6.2831853071795864769f * (float)i / (float)FFT_SIZE;
        fft_tw_re[i] = fm_cosf(phase);
        fft_tw_im[i] = fm_sinf(phase);
    }
    for (uint32_t i = 0; i < FFT_SIZE; ++i) {
        float phase = 6.2831853071795864769f * (float)i / (float)(FFT_SIZE - 1u);
        fft_window[i] = 0.5f - 0.5f * fm_cosf(phase);
    }
}

uint32_t dsp_spectral_frozen(void) { return (uint32_t)spectral_frozen; }
int32_t dsp_spectral_peak(void) { return (int32_t)spectral_peak; }
uint32_t dsp_buffer_frozen(void) { return (uint32_t)freeze_captured; }
int32_t dsp_buffer_peak(void)
{
    uint32_t i;
    float peak = 0.0f;
    if (!freeze_captured) return 0;
    for (i = 0; i < freeze_length; ++i) {
        float l = fm_fabsf((float)manip_buffer[2u * ((freeze_start + i) & MANIP_MASK)]);
        float r = fm_fabsf((float)manip_buffer[2u * ((freeze_start + i) & MANIP_MASK) + 1u]);
        if (l > peak) peak = l;
        if (r > peak) peak = r;
    }
    return (int32_t)peak;
}

void dsp_process(int32_t *out, const int32_t *in, uint32_t frames, const dsp_params_t *p)
{
    uint32_t i;
    uint32_t mode = p->mode < DSP_MODE_COUNT ? p->mode : DSP_LOWPASS;
    float mix_target = (float)p->mix * 0.01f;
    float control_slew = clampf((float)frames * 0.00065f, 0.0f, 0.25f);
    uint8_t p1, p2;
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
    float grain_speed;
    float shatter_speed;
    uint32_t hold_length = 256u + (uint32_t)p->p1 * 3584u / 100u;
    float hold_speed = 0.25f + (float)p->p2 * 0.0175f;
    uint32_t micro_target = 32u + (uint32_t)p->p1 * 480u / 100u;
    float micro_speed = 0.25f + (float)p->p2 * 0.0375f;
    float pitch_ratio;
    uint32_t pitch_length;

    if (previous_mode != mode) {
        previous_mode = mode;
        mode_fade = 0.0f;
        if (mode == DSP_FREEZE || mode == DSP_REVERSE || mode == DSP_MICROLOOP) {
            freeze_captured = 0u;
            micro_captured = 0u;
            buffer_activity = 0u;
        }
    }
    smooth_p1 += ((float)p->p1 - smooth_p1) * control_slew;
    smooth_p2 += ((float)p->p2 - smooth_p2) * control_slew;
    p1 = (uint8_t)(smooth_p1 + 0.5f);
    p2 = (uint8_t)(smooth_p2 + 0.5f);
    cutoff = 100.0f + (float)p1 * 179.0f;
    x = TWO_PI * cutoff / SAMPLE_RATE;
    alpha = x / (1.0f + x);
    drive = 1.0f + (float)p1 * 0.10f;
    tremolo_rate = 0.1f + (float)p1 * 0.119f;
    tremolo_depth = (float)p2 * 0.01f;
    crush_bits = 4u + (uint32_t)p1 * 12u / 100u;
    crush_step = (int32_t)1u << (24u - crush_bits);
    crush_hold = 1u + (uint32_t)p2 * 31u / 100u;
    threshold = 0.05f + (float)p1 * 0.0075f;
    ratio = 1.0f + (float)p2 * 0.09f;
    delay_feedback = (float)p2 * 0.0085f;
    delay_samples = 441u + (uint32_t)p1 * (15435u - 441u) / 100u;
    ring_rate = 20.0f + (float)p1 * 9.8f;
    fold_gain = 1.0f + (float)p1 * 0.12f;
    fold_bias = ((float)p2 - 50.0f) * 0.02f;
    loop_length = 128u + (uint32_t)p1 * 3968u / 100u;
    stutter_rate = 0.5f + (float)p2 * 0.015f;
    grain_length = 256u + (uint32_t)p1 * 1792u / 100u;
    grain_speed = ((float)p2 - 50.0f) * 0.02f;
    shatter_length = 32u + (uint32_t)p1 * 480u / 100u;
    shatter_speed = 0.5f + (float)p2 * 0.025f;
    hold_length = 256u + (uint32_t)p1 * 3584u / 100u;
    hold_speed = p2 < 50u ? 0.25f + (float)p2 * 0.015f : 1.0f + (float)(p2 - 50u) * 0.02f;
    micro_target = 32u + (uint32_t)p1 * 480u / 100u;
    micro_speed = p2 < 50u ? 0.25f + (float)p2 * 0.015f : 1.0f + (float)(p2 - 50u) * 0.06f;
    pitch_ratio = p2 < 50u ? 0.5f + (float)p2 * 0.01f : 1.0f + (float)(p2 - 50u) * 0.02f;
    pitch_length = grain_length;
    if (pitch_length > (MANIP_FRAMES - 64u) / 2u)
        pitch_length = (MANIP_FRAMES - 64u) / 2u;

    for (i = 0; i < frames; ++i) {
        smooth_mix += (mix_target - smooth_mix) * 0.0025f;
        if (mode_fade < 1.0f) mode_fade += 0.0015f;
        if (mode_fade > 1.0f) mode_fade = 1.0f;
        float dry_l = in ? (float)in[2u * i] : 0.0f;
        float dry_r = in ? (float)in[2u * i + 1u] : 0.0f;
        float wet_l = dry_l, wet_r = dry_r;
        if ((mode == DSP_FREEZE || mode == DSP_REVERSE || mode == DSP_MICROLOOP) &&
            (fm_fabsf(dry_l) > 128.0f || fm_fabsf(dry_r) > 128.0f) &&
            buffer_activity < MANIP_FRAMES)
            ++buffer_activity;

        if (mode != DSP_SPECTRAL) {
            spectral_frozen = 0u;
            spectral_capture_pos = 0u;
            spectral_play_pos = 0u;
        }

        /* Stutter freezes a captured loop; granular and spectral modes use input history. */
        if (mode != DSP_STUTTER) stutter_captured = 0u;
        if (mode != DSP_FREEZE && mode != DSP_REVERSE) freeze_captured = 0u;
        if (mode != DSP_MICROLOOP) micro_captured = 0u;
        if (mode != DSP_PITCHGRAIN) pitch_ready = 0u;
        if ((mode != DSP_STUTTER || !stutter_captured) &&
            ((mode != DSP_FREEZE && mode != DSP_REVERSE) || !freeze_captured) &&
            (mode != DSP_MICROLOOP || !micro_captured)) {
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

        case DSP_FREEZE:
        case DSP_REVERSE: {
            uint32_t length = hold_length;
            if (length > MANIP_FRAMES - 128u) length = MANIP_FRAMES - 128u;
            if (!freeze_captured && manip_filled >= length + 64u &&
                buffer_activity >= length + 64u) {
                freeze_length = length;
                freeze_start = (manip_write - 64u - length) & MANIP_MASK;
                freeze_phase = 0u;
                freeze_captured = 1u;
            }
            if (freeze_captured && freeze_length > 1u) {
                uint32_t whole = freeze_phase >> 8;
                uint32_t next = (whole + 1u) % freeze_length;
                float frac = (float)(freeze_phase & 255u) * (1.0f / 256.0f);
                uint32_t read_a, read_b;
                if (mode == DSP_REVERSE) {
                    read_a = (freeze_start + freeze_length - 1u - whole) & MANIP_MASK;
                    read_b = (freeze_start + freeze_length - 1u - next) & MANIP_MASK;
                } else {
                    read_a = (freeze_start + whole) & MANIP_MASK;
                    read_b = (freeze_start + next) & MANIP_MASK;
                }
                wet_l = (float)manip_buffer[2u * read_a] +
                        ((float)manip_buffer[2u * read_b] - (float)manip_buffer[2u * read_a]) * frac;
                wet_r = (float)manip_buffer[2u * read_a + 1u] +
                        ((float)manip_buffer[2u * read_b + 1u] - (float)manip_buffer[2u * read_a + 1u]) * frac;
                freeze_phase += (uint32_t)(hold_speed * 256.0f);
                if (freeze_phase >= (freeze_length << 8)) freeze_phase %= (freeze_length << 8);
            }
            break;
        }

        case DSP_MICROLOOP: {
            uint32_t length = micro_target;
            if (length > 512u) length = 512u;
            if (!micro_captured && manip_filled >= length + 64u &&
                buffer_activity >= length + 64u) {
                micro_length = length;
                micro_start = (manip_write - 64u - length) & MANIP_MASK;
                micro_phase = 0u;
                micro_captured = 1u;
            }
            if (micro_captured && micro_length > 1u) {
                uint32_t whole = (micro_phase >> 8) % micro_length;
                uint32_t next = (whole + 1u) % micro_length;
                float frac = (float)(micro_phase & 255u) * (1.0f / 256.0f);
                uint32_t ra = (micro_start + whole) & MANIP_MASK;
                uint32_t rb = (micro_start + next) & MANIP_MASK;
                wet_l = (float)manip_buffer[2u * ra] + ((float)manip_buffer[2u * rb] - (float)manip_buffer[2u * ra]) * frac;
                wet_r = (float)manip_buffer[2u * ra + 1u] + ((float)manip_buffer[2u * rb + 1u] - (float)manip_buffer[2u * ra + 1u]) * frac;
                micro_phase += (uint32_t)(micro_speed * 256.0f);
                if (micro_phase >= (micro_length << 8)) micro_phase %= (micro_length << 8);
            }
            break;
        }

        case DSP_PITCHGRAIN: {
            float phase = (float)pitch_phase / (float)pitch_length;
            float phase_b = phase < 0.5f ? phase + 0.5f : phase - 0.5f;
            uint32_t source = (manip_write - 64u - pitch_length * 2u) & MANIP_MASK;
            if (manip_filled >= pitch_length * 2u + 64u) {
                if (!pitch_ready) {
                    pitch_start_a = source;
                    pitch_start_b = (source + pitch_length) & MANIP_MASK;
                    pitch_phase = 0u;
                    phase = 0.0f;
                    phase_b = 0.5f;
                    pitch_ready = 1u;
                }
                if (pitch_phase == 0u) pitch_start_a = source;
                if (pitch_phase == pitch_length / 2u) pitch_start_b = source;
                wet_l = read_grain(0u, pitch_start_a, phase, pitch_length, pitch_ratio) * 0.7f +
                        read_grain(0u, pitch_start_b, phase_b, pitch_length, pitch_ratio) * 0.7f;
                wet_r = read_grain(1u, pitch_start_a, phase, pitch_length, pitch_ratio) * 0.7f +
                        read_grain(1u, pitch_start_b, phase_b, pitch_length, pitch_ratio) * 0.7f;
            }
            ++pitch_phase;
            if (pitch_phase >= pitch_length) pitch_phase = 0u;
            break;
        }

        case DSP_SHATTER: {
            if (manip_filled >= shatter_length + 64u) {
                if (shatter_phase == 0u) {
                    uint32_t available = manip_filled - shatter_length - 32u;
                    shatter_rng = shatter_rng * 1664525u + 1013904223u;
                    shatter_start = (manip_write - 32u - (shatter_rng % (available + 1u))) & MANIP_MASK;
                    if (shatter_rng & 0x80000000u)
                        shatter_start = (shatter_start + shatter_length - 1u) & MANIP_MASK;
                }
                {
                    uint32_t offset = (uint32_t)((float)shatter_phase * shatter_speed / 256.0f);
                    uint32_t read = (shatter_rng & 0x80000000u)
                        ? (shatter_start - offset) & MANIP_MASK
                        : (shatter_start + offset) & MANIP_MASK;
                    wet_l = (float)manip_buffer[2u * read];
                    wet_r = (float)manip_buffer[2u * read + 1u];
                }
                shatter_phase += 256u;
                if (shatter_phase >= shatter_length * 256u) shatter_phase = 0u;
            }
            break;
        }

        case DSP_SPECTRAL: {
            if (!spectral_frozen) {
                /* Don't freeze the idle USB stream's silence before Ableton starts playback. */
                if (fm_fabsf(dry_l) > 128.0f || fm_fabsf(dry_r) > 128.0f) {
                    uint32_t pos = spectral_capture_pos;
                    spec_re_l[pos] = dry_l * fft_window[pos];
                    spec_re_r[pos] = dry_r * fft_window[pos];
                    spec_im_l[pos] = spec_im_r[pos] = 0.0f;
                    ++spectral_capture_pos;
                    if (spectral_capture_pos >= FFT_SIZE) {
                        spectral_make_frame(p->p1, p->p2);
                        spectral_frozen = 1u;
                        spectral_play_pos = 0u;
                    }
                }
            } else {
                uint32_t a = spectral_play_pos;
                uint32_t b = (a + FFT_HALF) & FFT_MASK;
                float phase = (float)a / (float)FFT_SIZE;
                float wa = 0.5f - 0.5f * fm_cosf(phase * TWO_PI);
                wet_l = spectral_loop_l[a] * wa + spectral_loop_l[b] * (1.0f - wa);
                wet_r = spectral_loop_r[a] * wa + spectral_loop_r[b] * (1.0f - wa);
                spectral_play_pos = (spectral_play_pos + 1u) & FFT_MASK;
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
            float effective_mix = smooth_mix * mode_fade;
            wet_l = dry_l + (wet_l - dry_l) * effective_mix;
            wet_r = dry_r + (wet_r - dry_r) * effective_mix;
        }
        out[2u * i] = clamp_sample(wet_l);
        out[2u * i + 1u] = clamp_sample(wet_r);
    }
}
