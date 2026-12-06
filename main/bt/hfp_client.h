#ifndef HFP_CLIENT_H
#define HFP_CLIENT_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* Bluetooth hands-free link (HFP): lets the car act as a hands-free kit for
 * phone calls - call state, caller number, answer/end, redial, voice
 * assistant, and the call sound in both directions. */

hfp_client_t *hfp_client_create(audio_output_t *audio, avrcp_controller_t *avrcp, a2dp_sink_t *a2dp);
void hfp_client_destroy(hfp_client_t *hf);

esp_err_t hfp_client_init(hfp_client_t *hf);

/* Current call state. */
orangebus_hfp_state_t hfp_client_get_state(const hfp_client_t *hf);
/* Direct access to the call state; prefer hfp_client_get_state. */
orangebus_hfp_state_t *hfp_client_get_state_ptr(hfp_client_t *hf);
/* Readable name of a call state, for logs. */
const char *hfp_client_state_str(orangebus_hfp_state_t state);
/* The caller's number ("" if unknown). */
const char *hfp_client_get_caller_id(const hfp_client_t *hf);
/* True while the phone's voice assistant is listening. */
bool hfp_client_is_vra_active(const hfp_client_t *hf);

/* Call controls: answer a ringing call, end or reject a call, call the last
 * number again, start or stop the voice assistant. */
void hfp_client_answer(hfp_client_t *hf);
void hfp_client_reject(hfp_client_t *hf);
void hfp_client_redial(hfp_client_t *hf);
void hfp_client_toggle_voice_recognition(hfp_client_t *hf);

/* Disconnects the hands-free link (does nothing if not connected). */
void hfp_client_disconnect(hfp_client_t *hf);
/* Asks the given phone to connect for calls. */
void hfp_client_connect(hfp_client_t *hf, const uint8_t bda[6]);

/* Switches music-only mode. With hands-free disabled, we stop offering
 * hands-free to phones, so calls and the voice assistant stay on the
 * phone's own microphone and speaker (the assistant's spoken answers still
 * play through the car, over the music link). Call this before
 * hfp_client_register_callbacks to apply the saved setting at start-up.
 * Later it disconnects a phone's hands-free link, or offers hands-free
 * again. */
void hfp_client_set_enabled(hfp_client_t *hf, bool enabled);
bool hfp_client_is_enabled(const hfp_client_t *hf);

/* Connects the hands-free part to Bluetooth (not started in music-only
 * mode). */
esp_err_t hfp_client_register_callbacks(hfp_client_t *hf);

#endif
