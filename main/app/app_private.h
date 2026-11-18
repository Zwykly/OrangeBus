#ifndef APP_PRIVATE_H
#define APP_PRIVATE_H

#include <stdbool.h>
#include "orangebus.h"
#include "power_manager.h"
#include "tel.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/* Kontekst aplikacji - agreguje wszystkie moduly i stan komunikacji.
 * Shared by app.c and app_debug.c; everything except the fields noted below
 * belongs to ibus_task. */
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
    QueueHandle_t debugQueue;   /* DEBUG:* lines, filled by the SPP task */
    orangebus_a2dp_state_t lastA2dpState;
    orangebus_hfp_state_t lastHfpState;
    char lastTitle[81];
    char lastArtist[81];
    char lastCallerId[TEL_CALLER_ID_MAX];
    volatile bool uiModeChanged;
    /* Set once Bluetooth, audio and the power manager exist (release store).
     * Until then ibus_task and the I-BUS callbacks must not touch them. */
    volatile bool btReady;
    bool mflVoiceHeld;   /* R/T button was held: suppress the release action */
} ibus_ctx_t;

/* Aktywuje interfejs UI zgodnie z konfiguracja (ui_mode). ibus_task only. */
void set_active_ui(ibus_ctx_t *ic);
/* Formats track info for the configured UI and shows it. ibus_task only. */
void send_metadata_to_ui(ibus_ctx_t *ic, const orangebus_metadata_t *meta, bool playing);

#endif
