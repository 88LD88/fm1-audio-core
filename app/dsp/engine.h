/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE DSP engine.
 */
#pragma once
#include <stdint.h>

enum {
    DSP_LOWPASS = 0,
    DSP_HIGHPASS,
    DSP_DRIVE,
    DSP_TREMOLO,
    DSP_BITCRUSH,
    DSP_COMPRESSOR,
    DSP_DELAY,
    DSP_WAVEFOLD,
    DSP_RINGMOD,
    DSP_STUTTER,
    DSP_GRAIN,
    DSP_SPECTRAL,
    DSP_SHATTER,
    DSP_FREEZE,
    DSP_REVERSE,
    DSP_MICROLOOP,
    DSP_PITCHGRAIN,
    DSP_MODE_COUNT
};

typedef struct {
    uint8_t mode;
    uint8_t enabled;
    uint8_t mix;
    uint8_t p1;
    uint8_t p2;
} dsp_params_t;

void dsp_init(void);
uint32_t dsp_spectral_frozen(void);
int32_t dsp_spectral_peak(void);
uint32_t dsp_buffer_frozen(void);
int32_t dsp_buffer_peak(void);
void dsp_process(int32_t *out, const int32_t *in, uint32_t frames, const dsp_params_t *params);
