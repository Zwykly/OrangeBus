#ifndef A2DP_SINK_H
#define A2DP_SINK_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* Bluetooth music link (A2DP): receives the music stream from the phone and
 * passes it to the audio output. */

a2dp_sink_t *a2dp_sink_create(audio_output_t *audio);
void a2dp_sink_destroy(a2dp_sink_t *sink);

esp_err_t a2dp_sink_init(a2dp_sink_t *sink);

/* Current music state (no phone, connected, playing, paused...). */
orangebus_a2dp_state_t a2dp_sink_get_state(const a2dp_sink_t *sink);
void a2dp_sink_set_state(a2dp_sink_t *sink, orangebus_a2dp_state_t state);
/* Old function, do not use: gives direct access to the state without the
 * protection against two tasks using it at once. Use get/set_state. */
orangebus_a2dp_state_t *a2dp_sink_get_state_ptr(a2dp_sink_t *sink);
/* Readable name of a music state, for logs. */
const char *a2dp_sink_state_str(orangebus_a2dp_state_t state);

/* Address of the phone connected now, or the last one. It is kept in flash,
 * so it survives power-off. Returns false if no phone has ever connected. */
bool a2dp_sink_get_peer(a2dp_sink_t *sink, uint8_t bda[6]);
/* Disconnects the music link (does nothing if not connected). */
void a2dp_sink_disconnect(a2dp_sink_t *sink);
/* Asks the given phone to connect for music. */
void a2dp_sink_connect(a2dp_sink_t *sink, const uint8_t bda[6]);

/* Old function that does nothing; kept so existing code still builds. */
void a2dp_sink_set_hfp_state_ref(a2dp_sink_t *sink, orangebus_hfp_state_t *ref);
/* Connects this part to Bluetooth and loads the last phone's address. */
esp_err_t a2dp_sink_register_callbacks(a2dp_sink_t *sink);

#endif
