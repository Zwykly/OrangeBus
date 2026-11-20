#ifndef A2DP_SINK_H
#define A2DP_SINK_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

a2dp_sink_t *a2dp_sink_create(audio_output_t *audio);
void a2dp_sink_destroy(a2dp_sink_t *sink);

esp_err_t a2dp_sink_init(a2dp_sink_t *sink);

orangebus_a2dp_state_t a2dp_sink_get_state(const a2dp_sink_t *sink);
void a2dp_sink_set_state(a2dp_sink_t *sink, orangebus_a2dp_state_t state);
/* Deprecated: exposes unlocked internal state. Use get/set_state instead. */
orangebus_a2dp_state_t *a2dp_sink_get_state_ptr(a2dp_sink_t *sink);
const char *a2dp_sink_state_str(orangebus_a2dp_state_t state);

/* Address of the phone connected now or last; kept in NVS across boots
 * (false if no phone ever connected). */
bool a2dp_sink_get_peer(a2dp_sink_t *sink, uint8_t bda[6]);
/* Drops the A2DP link (no-op when not connected). */
void a2dp_sink_disconnect(a2dp_sink_t *sink);
/* Pages the given phone for A2DP. */
void a2dp_sink_connect(a2dp_sink_t *sink, const uint8_t bda[6]);

void a2dp_sink_set_hfp_state_ref(a2dp_sink_t *sink, orangebus_hfp_state_t *ref);
esp_err_t a2dp_sink_register_callbacks(a2dp_sink_t *sink);

#endif
