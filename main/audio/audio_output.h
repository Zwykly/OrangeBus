#ifndef AUDIO_OUTPUT_H
#define AUDIO_OUTPUT_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

audio_output_t *audio_output_create(void);
void audio_output_destroy(audio_output_t *ao);

esp_err_t audio_output_init(audio_output_t *ao, uint32_t rate);
void audio_output_set_eq(audio_output_t *ao, eq_processor_t *eq);

void audio_output_switch_a2dp(audio_output_t *ao);
/* ESP_A2D_AUDIO_CFG_EVT: the phone's codec choice. For SBC the I2S (and EQ)
 * follow the negotiated sampling frequency instead of assuming 44.1 kHz. */
void audio_output_set_a2dp_codec(audio_output_t *ao, uint8_t codecType, uint8_t sbcSampFreq);
/* Current I2S sample rate in Hz. */
uint32_t audio_output_get_rate(const audio_output_t *ao);
void audio_output_switch_sco(audio_output_t *ao, bool msbc);

void audio_output_set_volume(audio_output_t *ao, uint8_t vol);
void audio_output_adjust_volume(audio_output_t *ao, int8_t delta);
void audio_output_set_mute(audio_output_t *ao, bool mute);
void audio_output_toggle_mute(audio_output_t *ao);

uint8_t audio_output_get_volume(const audio_output_t *ao);
bool audio_output_is_muted(const audio_output_t *ao);
bool audio_output_is_a2dp_mode(const audio_output_t *ao);

void audio_output_a2dp_data_cb(audio_output_t *ao, const uint8_t *data, uint32_t len);
void audio_output_hfp_recv_cb(audio_output_t *ao, const uint8_t *data, uint32_t len);
uint32_t audio_output_hfp_send_cb(audio_output_t *ao, uint8_t *data, uint32_t len);
uint32_t audio_output_get_drop_count(const audio_output_t *ao);
uint32_t audio_output_get_processed_count(const audio_output_t *ao);

#endif
