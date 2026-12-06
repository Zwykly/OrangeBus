#ifndef AVRCP_CONTROLLER_H
#define AVRCP_CONTROLLER_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* Bluetooth music remote control (AVRCP): sends button presses (play,
 * pause, next...) to the phone and receives the track info. */

#define AVRCP_CMD_MIN_INTERVAL_MS  100    /* at least this long between two button presses */
#define AVRCP_PRESSED_RELEASED_GAP_MS 50  /* how long each button is "held down" */
#define AVRCP_PT_CMD_VOICE_RECOG   0x30   /* the "voice assistant" button code */

avrcp_controller_t *avrcp_controller_create(void);
void avrcp_controller_destroy(avrcp_controller_t *ac);

esp_err_t avrcp_controller_init(avrcp_controller_t *ac);

/* Presses a remote-control button on the phone (play, pause, next...). The
 * press is queued and sent shortly after; this never waits long. */
void avrcp_controller_send_passthrough(avrcp_controller_t *ac, uint8_t cmd);
/* Asks the phone again for the title, artist and album. */
void avrcp_controller_request_metadata(avrcp_controller_t *ac);
/* Switches the phone's shuffle on or off, and does it again whenever the
 * phone reconnects. Only works if the phone and its music app support it;
 * the phone does not tell us whether it worked. */
void avrcp_controller_set_shuffle(avrcp_controller_t *ac, bool on);
/* Gives direct access to the track info. Not safe if the track can change
 * at the same time from another task; use copy_metadata instead. */
const orangebus_metadata_t *avrcp_controller_get_metadata(const avrcp_controller_t *ac);
/* Copies the current track info safely. */
void avrcp_controller_copy_metadata(const avrcp_controller_t *ac, orangebus_metadata_t *out);

/* Old way to report play/pause to the music link; use set_a2dp_sink. */
void avrcp_controller_set_a2dp_state_ref(avrcp_controller_t *ac, orangebus_a2dp_state_t *ref);
/* Connects to the music link, so play/pause reported by the phone updates
 * the music state. */
void avrcp_controller_set_a2dp_sink(avrcp_controller_t *ac, struct a2dp_sink_t *sink);
orangebus_a2dp_state_t *avrcp_controller_get_a2dp_state_ref(avrcp_controller_t *ac);

/* Connects this part to Bluetooth. */
esp_err_t avrcp_controller_register_callbacks(avrcp_controller_t *ac);

#endif
