#ifndef EQ_PROCESSOR_H
#define EQ_PROCESSOR_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/*
 * Equalizer: five tone bands (bass to treble) applied to the music, with
 * smooth changes and named presets saved in flash. See eq_processor.c.
 */

#define EQ_BANDS 5

/* One band: centre frequency (Hz), width (Q: small = wide, large = narrow)
 * and gain (dB: + boost, - cut). */
typedef struct {
    float freq;
    float q;
    float gain_db;
} eq_band_params_t;

typedef struct eq_processor_t eq_processor_t;

/* Who may call what:
 *  - The settings functions (set_band, set_enabled, load/save preset and
 *    the get/is functions) may be called from any task, such as the debug
 *    app or the console. They only store the new settings, under a short
 *    lock.
 *  - eq_processor_process(), eq_processor_set_sample_rate() and
 *    eq_processor_reset() may only be called from the sound task. It picks
 *    up new settings between pieces of music and slides the bands towards
 *    them, so a change never causes a click or a sudden jump in volume. */

eq_processor_t *eq_processor_create(void);
void eq_processor_destroy(eq_processor_t *eq);

esp_err_t eq_processor_init(eq_processor_t *eq, uint32_t sample_rate);

void eq_processor_set_band(eq_processor_t *eq, int index, float freq, float q, float gain_db);
const eq_band_params_t *eq_processor_get_band(const eq_processor_t *eq, int index);

void eq_processor_set_enabled(eq_processor_t *eq, bool enabled);
bool eq_processor_is_enabled(const eq_processor_t *eq);
bool eq_processor_is_flat(const eq_processor_t *eq);

/* Applies the equalizer to a piece of stereo music, in place (left and
 * right samples alternate). Sound task only. */
void eq_processor_process(eq_processor_t *eq, int16_t *samples, uint32_t frames);
/* Sound task only: recalculates the bands when the sample rate changes. */
void eq_processor_set_sample_rate(eq_processor_t *eq, uint32_t sample_rate);
void eq_processor_reset(eq_processor_t *eq);

esp_err_t eq_processor_save_preset(const eq_processor_t *eq, const char *name);
esp_err_t eq_processor_load_preset(eq_processor_t *eq, const char *name);

#endif
