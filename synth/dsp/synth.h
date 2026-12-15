/* SPDX-License-Identifier: MPL-2.0
 * AUDIO CORE Synth polyphonic DSP engine.
 */
#pragma once
#include <stdint.h>

enum {
    SYNTH_WAVE_SINE = 0,
    SYNTH_WAVE_TRIANGLE,
    SYNTH_WAVE_SAW,
    SYNTH_WAVE_PULSE,
    SYNTH_WAVE_COUNT
};

typedef struct {
    uint8_t wave;
    uint8_t fm_enabled;
    uint8_t fm_algorithm;
    uint8_t unison;
    float level;
    float attack;
    float decay;
    float sustain;
    float release;
    float cutoff;
    float resonance;
    float fm_ratio;
    float fm_index;
    float lfo_rate;
    float lfo_depth;
} synth_params_t;

void synth_init(void);
void synth_note_on(uint8_t note, uint8_t velocity);
void synth_note_off(uint8_t note);
void synth_all_notes_off(void);
void synth_process(int32_t *stereo, uint32_t frames, const synth_params_t *params, uint32_t master_q12);
uint32_t synth_active_voices(void);
