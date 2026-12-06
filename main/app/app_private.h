/*
 * Shared state of the main application, used by app.c and app_debug.c only.
 *
 * The KL-99 idea (radio on with the key out) comes from BlueBus by Ted Salmon
 * (https://github.com/tedsalmon/BlueBus), Copyright 2018 Ted Salmon, BlueBus
 * License - see THIRD_PARTY_NOTICES.md.
 */

#ifndef APP_PRIVATE_H
#define APP_PRIVATE_H

#include <stdbool.h>
#include "orangebus.h"
#include "power_manager.h"
#include "tel.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/* Everything the application works with: a handle to each part of the
 * device, plus what we last saw on the phone side. Unless a field says
 * otherwise, only the car loop (ibus_task) reads or changes it. */
typedef struct {
    ibus_t *ibus;
    ibus_config_t *config;
    cdc_t *cdc;
    tel_t *tel;
    ui_cd53_t *uiCd53;
    ui_mir_t *uiMir;
    ui_mid_t *uiMid;
    ui_bmbt_t *uiBmbt;
    comfort_t *comfort;
    avrcp_controller_t *avrcp;
    a2dp_sink_t *a2dp;
    hfp_client_t *hfp;
    audio_output_t *audio;
    power_manager_t *power;
    eq_processor_t *eq;
    spp_server_t *spp;
    QueueHandle_t debugQueue;   /* test commands ("DEBUG:...") waiting to run; filled by the Bluetooth debug link */
    orangebus_a2dp_state_t lastA2dpState;   /* music state last shown to the car */
    orangebus_hfp_state_t lastHfpState;     /* call state last shown to the car */
    char lastTitle[81];                     /* track title last shown */
    char lastArtist[81];                    /* artist last shown */
    char lastCallerId[TEL_CALLER_ID_MAX];   /* caller name/number last shown */
    volatile bool uiModeChanged;   /* the display setting was changed; switch display on the next turn */
    /* Becomes true once Bluetooth and audio have started. Until then, the
     * car loop and the I-BUS callbacks must not use them. */
    volatile bool btReady;
    bool mflVoiceHeld;   /* the R/T button was held down, so ignore its release */
    /* KL-99 mode (idea from BlueBus): the radio started CD playback while the
     * car says the ignition is off (radio on, key out). We act as if the
     * ignition were on until the radio stops playback, stays silent for
     * APP_KL99_RAD_TIMEOUT_MS, or the car reports a real ignition state. */
    bool kl99;
    bool ignReported;   /* we have been told an ignition state (by the car or by KL-99) */
    bool btReleased;    /* ignition is off: phone disconnected and we are hidden */
    bool btIgnSynced;   /* the ignition state was applied to Bluetooth after it started */
    /* Calling the last phone back (see bt_reconnect_tick in app.c). */
    uint32_t btReconnectAtMs;   /* when the next attempt is due, in ms since start-up */
    uint8_t btReconnectTries;   /* attempts made since the ignition went on; at the maximum we stop */
} ibus_ctx_t;

/* Switches on the display driver chosen in the settings ("ui_mode").
 * Call from the car loop only. */
void set_active_ui(ibus_ctx_t *ic);
/* Shows the track info on the display in use. Call from the car loop only. */
void send_metadata_to_ui(ibus_ctx_t *ic, const orangebus_metadata_t *meta, bool playing);

#endif
