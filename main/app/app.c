#include "app.h"
#include "app_private.h"
#include "app_debug.h"
#include "orangebus.h"
#include "audio_output.h"
#include "avrcp_controller.h"
#include "a2dp_sink.h"
#include "hfp_client.h"
#include "bt_manager.h"
#include "cli.h"
#include "eq_processor.h"
#include "eq_state.h"
#include "spp_server.h"
#include "ibus.h"
#include "ibus_config.h"
#include "cdc.h"
#include "tel.h"
#include "ui_cd53.h"
#include "ui_mir.h"
#include "ui_scroll.h"
#include "ui_mid.h"
#include "ui_bmbt.h"
#include "comfort.h"
#include "power_manager.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include <stdlib.h>
#include <string.h>
#include "esp_task_wdt.h"
#include "esp_gap_bt_api.h"
#include "esp_avrc_api.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "ORANGEBUS"

/* TODO: Globalna instancja kontekstu - wzorzec singleton wymagany przez model
 * callbackow ESP-IDF. Do refaktoryzacji gdyby zaszla potrzeba wielu instancji. */
static ibus_ctx_t *s_ibus_ctx = NULL;


static bool bt_ready(const ibus_ctx_t *ic)
{
    return __atomic_load_n(&ic->btReady, __ATOMIC_ACQUIRE);
}

/* Callback: first valid frame from another module since boot - the bus is
 * alive. Announce the CD changer and ask the IKE for the ignition state (we may
 * have missed its broadcast while booting). Never sent into a silent bus, so it
 * cannot wake a sleeping car. Same sequence as BlueBus. */
static void on_first_frame(uint8_t *data, uint8_t len)
{
    (void)data;
    (void)len;
    ibus_ctx_t *ic = s_ibus_ctx;
    cdc_announce(ic->cdc);
    ibus_send_ike_ignition_request(ic->ibus);
}

/* Callback: the radio pinged the CD changer (the driver already answered). */
static void on_cdc_ping(uint8_t *data, uint8_t len)
{
    (void)data;
    (void)len;
    cdc_on_ping(s_ibus_ctx->cdc);
}

/* Phones leave reconnecting to the car kit, and every drive starts from a cold
 * boot, so with the ignition on we page the phone saved in NVS ourselves (like
 * BlueBus reconnecting to its last device). Retried while the phone is not in
 * range yet - the driver is still walking to the car - then left to the phone. */
#define APP_BT_RECONNECT_INTERVAL_MS 15000
#define APP_BT_RECONNECT_MAX_TRIES   20     /* ~5 min of paging per ignition on */
#define APP_BT_RECONNECT_NO_IGN_MS   10000  /* bench: no IKE has answered by then */

static void bt_reconnect_restart(ibus_ctx_t *ic)
{
    ic->btReconnectTries = 0;
    ic->btReconnectAtMs = xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* A phone whose pairing we lost (bonds erased) would only fail authentication. */
static bool bt_is_bonded(const uint8_t bda[6])
{
    int num = esp_bt_gap_get_bond_device_num();
    if (num <= 0) return false;
    esp_bd_addr_t *list = malloc(num * sizeof(esp_bd_addr_t));
    if (!list) return true;   /* cannot tell: let the page decide */
    bool found = false;
    if (esp_bt_gap_get_bond_device_list(&num, list) == ESP_OK) {
        for (int i = 0; i < num && !found; i++) {
            found = memcmp(list[i], bda, sizeof(esp_bd_addr_t)) == 0;
        }
    }
    free(list);
    return found;
}

/* ibus_task tick, Bluetooth up. Stops for this ignition cycle once any phone
 * connects (A2DP or calls): a phone dropped later is not paged back, so the
 * driver can still disconnect it from the phone. */
static void bt_reconnect_tick(ibus_ctx_t *ic)
{
    if (ic->btReleased || ic->btReconnectTries >= APP_BT_RECONNECT_MAX_TRIES) return;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    if (ic->ignReported ? !cdc_is_ignition_on(ic->cdc) : now < APP_BT_RECONNECT_NO_IGN_MS) {
        return;
    }
    if (a2dp_sink_get_state(ic->a2dp) >= ORANGEBUS_A2DP_CONNECTED
        || hfp_client_get_state(ic->hfp) != ORANGEBUS_HFP_IDLE) {
        ic->btReconnectTries = APP_BT_RECONNECT_MAX_TRIES;
        return;
    }
    if ((int32_t)(now - ic->btReconnectAtMs) < 0) return;

    uint8_t bda[6];
    if (!a2dp_sink_get_peer(ic->a2dp, bda)) {
        ic->btReconnectTries = APP_BT_RECONNECT_MAX_TRIES;
        return;
    }
    if (!bt_is_bonded(bda)) {
        ESP_LOGI(TAG, "Last phone is no longer paired, not paging it");
        ic->btReconnectTries = APP_BT_RECONNECT_MAX_TRIES;
        return;
    }
    ic->btReconnectTries++;
    ic->btReconnectAtMs = now + APP_BT_RECONNECT_INTERVAL_MS;
    ESP_LOGI(TAG, "Paging last phone %02X:%02X:%02X:%02X:%02X:%02X (try %u/%u)",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5],
             ic->btReconnectTries, APP_BT_RECONNECT_MAX_TRIES);
    a2dp_sink_connect(ic->a2dp, bda);
    hfp_client_connect(ic->hfp, bda);
}

/* Like BlueBus HandlerIBusIKEIgnitionStatus: ignition off drops the phone's
 * audio links, so nothing plays into a radio that is off. Unlike BlueBus
 * (whose debug console is a UART) we stay connectable - only hidden from
 * discovery - because the SPP debug app must always be able to get back in.
 * Ignition on makes us discoverable again and pages the last phone again (see
 * bt_reconnect_tick). Runs only once Bluetooth is up; ibus_task re-applies
 * the state then (see bt_sync_ignition). */
static void bt_follow_ignition(ibus_ctx_t *ic, bool on)
{
    if (!bt_ready(ic)) return;
    if (!on) {
        if (ic->btReleased) return;
        ic->btReleased = true;
        ESP_LOGI(TAG, "Ignition off: dropping A2DP/HFP, Bluetooth hidden (SPP still connectable)");
        a2dp_sink_disconnect(ic->a2dp);
        hfp_client_disconnect(ic->hfp);
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    } else if (ic->btReleased) {
        ic->btReleased = false;
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
        ESP_LOGI(TAG, "Ignition on: Bluetooth discoverable");
        bt_reconnect_restart(ic);
    }
}

/* ibus_task tick: an ignition state reported before Bluetooth was up (cold
 * boot on a bus wake-up) is applied to it once. With no state reported (bench,
 * no bus) Bluetooth stays connectable. */
static void bt_sync_ignition(ibus_ctx_t *ic)
{
    if (ic->btIgnSynced || !bt_ready(ic)) return;
    ic->btIgnSynced = true;
    if (ic->ignReported) {
        bt_follow_ignition(ic, cdc_is_ignition_on(ic->cdc));
    }
}

/* Ignition state for every module. Used for real IKE broadcasts and for the
 * internal KL-99 state (BlueBus IBusSetInternalIgnitionStatus). */
static void apply_ignition(ibus_ctx_t *ic, bool on)
{
    ic->ignReported = true;
    bt_follow_ignition(ic, on);
    cdc_on_ignition(ic->cdc, on);
    tel_on_ignition(ic->tel, on);
    ui_cd53_on_ignition(ic->uiCd53, on);
    ui_mir_on_ignition(ic->uiMir, on);
    ui_mid_on_ignition(ic->uiMid, on);
    ui_bmbt_on_ignition(ic->uiBmbt, on);
    comfort_on_ignition(ic->comfort, on);
    if (on) {
        set_active_ui(ic);
    }
}

/* KL-99 ends after this long without any frame from the radio
 * (BlueBus HANDLER_KL99_RAD_TIMEOUT_MILLIS). */
#define APP_KL99_RAD_TIMEOUT_MS 60000

static void kl99_set(ibus_ctx_t *ic, bool on)
{
    if (ic->kl99 == on) return;
    ic->kl99 = on;
    ESP_LOGW(TAG, "KL-99 %s (radio %s with the ignition off)", on ? "ON" : "OFF",
             on ? "started CD playback" : "stopped or went silent");
    apply_ignition(ic, on);
}

/* ibus_task tick: the radio went quiet, so it was switched off. */
static void kl99_tick(ibus_ctx_t *ic)
{
    if (!ic->kl99) return;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    if ((now - ibus_get_last_rad_ms(ic->ibus)) >= APP_KL99_RAD_TIMEOUT_MS) {
        kl99_set(ic, false);
    }
}

/* Callback: radio -> CDC command (status poll, play, stop, next/prev...).
 * The CDC reply goes out first - the radio drops a changer that answers late -
 * then the matching Bluetooth action is queued. */
static void on_cdc_request(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    if (len < 1) return;
    cdc_on_request(ic->cdc, data, len);

    uint8_t command = data[0];
    /* After the reply, so the radio never waits on it. */
    if (command == ORANGEBUS_IBUS_CDC_CMD_START_PLAYING && !cdc_is_ignition_on(ic->cdc)) {
        kl99_set(ic, true);
    } else if (command == ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING && ic->kl99) {
        kl99_set(ic, false);
    }
    if (command == ORANGEBUS_IBUS_CDC_CMD_START_PLAYING) {
        ui_mid_on_cdc_start(ic->uiMid);
        ui_mir_on_cdc_start(ic->uiMir);
    } else if (command == ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING) {
        ui_mid_on_cdc_stop(ic->uiMid);
        ui_mir_on_cdc_stop(ic->uiMir);
    }
    if (!bt_ready(ic)) return;

    orangebus_a2dp_state_t a2dpState = a2dp_sink_get_state(ic->a2dp);
    switch (command) {
    case ORANGEBUS_IBUS_CDC_CMD_START_PLAYING:
        if (a2dpState >= ORANGEBUS_A2DP_CONNECTED && a2dpState != ORANGEBUS_A2DP_PLAYING) {
            avrcp_controller_send_passthrough(ic->avrcp, ESP_AVRC_PT_CMD_PLAY);
        }
        break;
    case ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING:
    case ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING:
        if (a2dpState == ORANGEBUS_A2DP_PLAYING) {
            avrcp_controller_send_passthrough(ic->avrcp, ESP_AVRC_PT_CMD_PAUSE);
        }
        break;
    case ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK:
    case ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL: {
        /* Direction is in the second byte for both variants: 0x00 = next. */
        bool next = (len < 2) || (data[1] == ORANGEBUS_IBUS_CDC_TRACK_NEXT);
        avrcp_controller_send_passthrough(ic->avrcp,
            next ? ESP_AVRC_PT_CMD_FORWARD : ESP_AVRC_PT_CMD_BACKWARD);
        break;
    }
    case ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE:
        /* The radio's RND button: second byte 0x01 = on. Mirrored to the
         * phone's shuffle (BlueBus only echoes it back to the radio). */
        avrcp_controller_set_shuffle(ic->avrcp, len >= 2 && data[1] == 0x01);
        break;
    default:
        break;
    }
}

/* Callback: steering wheel R/T (voice) button. Mirrors BlueBus: a short press
 * answers / ends calls (or toggles playback when we are the active source),
 * a long hold toggles the phone's voice assistant. Next/Prev are ignored here:
 * the radio turns them into CDC track-change commands. */
static void on_mfl_button(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    if (len < 1 || !bt_ready(ic)) return;
    uint8_t button = data[0];

    if (button == ORANGEBUS_IBUS_MFL_BTN_VOICE_PRESS) {
        ic->mflVoiceHeld = false;
    } else if (button == ORANGEBUS_IBUS_MFL_BTN_VOICE_HOLD) {
        ic->mflVoiceHeld = true;
        if (hfp_client_is_enabled(ic->hfp)) {
            hfp_client_toggle_voice_recognition(ic->hfp);
        } else if (a2dp_sink_get_state(ic->a2dp) >= ORANGEBUS_A2DP_CONNECTED) {
            /* Media-only: no HFP to start the assistant with. The AVRCP
             * voice key works on some phones; it then listens on the
             * phone's own mic. */
            avrcp_controller_send_passthrough(ic->avrcp, AVRCP_PT_CMD_VOICE_RECOG);
        }
    } else if (button == ORANGEBUS_IBUS_MFL_BTN_VOICE_REL && !ic->mflVoiceHeld) {
        orangebus_hfp_state_t hfpState = hfp_client_get_state(ic->hfp);
        if (hfpState == ORANGEBUS_HFP_INCOMING) {
            hfp_client_answer(ic->hfp);
        } else if (hfpState == ORANGEBUS_HFP_ACTIVE || hfpState == ORANGEBUS_HFP_OUTGOING
                   || hfpState == ORANGEBUS_HFP_AUDIO_OPEN) {
            hfp_client_reject(ic->hfp);
        } else if (cdc_is_playing(ic->cdc)) {
            orangebus_a2dp_state_t a2dpState = a2dp_sink_get_state(ic->a2dp);
            if (a2dpState == ORANGEBUS_A2DP_PLAYING) {
                avrcp_controller_send_passthrough(ic->avrcp, ESP_AVRC_PT_CMD_PAUSE);
            } else if (a2dpState >= ORANGEBUS_A2DP_CONNECTED) {
                avrcp_controller_send_passthrough(ic->avrcp, ESP_AVRC_PT_CMD_PLAY);
            }
        }
    }
}

/* Converts a volume data byte (bit0 = up, high nibble = steps) to a signed
 * percentage change. */
static int8_t volume_delta(uint8_t volumeByte, int8_t percentPerStep)
{
    uint8_t steps = ORANGEBUS_IBUS_VOL_STEPS(volumeByte);
    if (steps == 0) steps = 1;
    int16_t delta = (int16_t)steps * percentPerStep;
    if (delta > 100) delta = 100;
    return (volumeByte & ORANGEBUS_IBUS_VOL_DIR_UP_MASK) ? (int8_t)delta : (int8_t)-delta;
}

/* Callback: steering wheel volume keys. Outside a call the radio already
 * applies them to its own output, so we only follow them while call audio
 * (which we generate) is open - otherwise the volume would be applied twice. */
static void on_mfl_volume(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    if (len < 1 || !bt_ready(ic)) return;
    orangebus_hfp_state_t hfpState = hfp_client_get_state(ic->hfp);
    if (hfpState == ORANGEBUS_HFP_AUDIO_OPEN || hfpState == ORANGEBUS_HFP_ACTIVE) {
        audio_output_adjust_volume(ic->audio, volume_delta(data[0], 5));
    }
}

/* Callback: ignition status from the IKE - notifies every module. */
static void on_ignition_status(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    if (len < 1) return;
    bool on = (data[0] != ORANGEBUS_IBUS_IGNITION_OFF);
    /* A real IKE state always wins over the internal KL-99 one. */
    if (ic->kl99) {
        ic->kl99 = false;
        ESP_LOGI(TAG, "KL-99 cleared by the IKE (ignition %s)", on ? "on" : "off");
    }
    apply_ignition(ic, on);
}

/* Callback: radio -> TEL volume step (bit0 = up, high nibble = steps). The
 * radio controls the music volume itself; only call audio, which we generate,
 * follows the knob (BlueBus HandlerIBusTELVolumeChange). */
static void on_rad_volume(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    if (len < 1 || !bt_ready(ic)) return;
    orangebus_hfp_state_t hfpState = hfp_client_get_state(ic->hfp);
    if (hfpState == ORANGEBUS_HFP_AUDIO_OPEN || hfpState == ORANGEBUS_HFP_ACTIVE) {
        audio_output_adjust_volume(ic->audio, volume_delta(data[0], 2));
    }
}

/* Callback: the MIR radio wrote its own CD text ("CD 7-..") - ours goes
 * straight back over it (BlueBus CD53IBusRADWriteDisplay). */
static void on_rad_cd_text(uint8_t *data, uint8_t len)
{
    (void)data;
    (void)len;
    ui_mir_on_radio_text(s_ibus_ctx->uiMir);
}

/* Callback: GT screen owner (0x45, bit0 = navigation). */
static void on_gt_screen_mode(uint8_t *data, uint8_t len)
{
    if (len < 1) return;
    ui_mir_on_screen_mode(s_ibus_ctx->uiMir, (data[0] & 0x01) != 0);
}

/* Callback: status GM (wariant ZKE) - wykrywanie sprzetu dla komfortu */
static void on_gm_status(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    comfort_on_gm_status(ic->comfort, data, len);
}

/* Callback: status LCM (wariant swiatel) - wykrywanie sprzetu dla komfortu */
static void on_lm_status(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    comfort_on_lm_status(ic->comfort, data, len);
}

/* Callback: key-fob frame from the GM (00 04 BF 72 xx). The action is the high
 * nibble of xx: 1 = lock, 2 = unlock (low nibble = key number). */
static void on_door_lock(uint8_t *data, uint8_t len)
{
    ibus_ctx_t *ic = s_ibus_ctx;
    if (len < 1) return;
    uint8_t keyAction = ORANGEBUS_IBUS_GM_REMOTE_ACTION(data[0]);
    if (keyAction == ORANGEBUS_IBUS_GM_REMOTE_LOCK) {
        comfort_on_door_lock(ic->comfort, true);
    } else if (keyAction == ORANGEBUS_IBUS_GM_REMOTE_UNLOCK) {
        comfort_on_door_lock(ic->comfort, false);
    }
}

/* Aktywuje interfejs UI zgodnie z konfiguracja (ui_mode), deaktywuje pozostale */
void set_active_ui(ibus_ctx_t *ic)
{
    uint8_t uiMode = ibus_config_get(ic->config, "ui_mode");
    ui_cd53_set_active(ic->uiCd53, uiMode == ORANGEBUS_UI_MODE_CD53);
    ui_bmbt_set_active(ic->uiBmbt, uiMode == ORANGEBUS_UI_MODE_BMBT);
    ui_mid_set_active(ic->uiMid, uiMode == ORANGEBUS_UI_MODE_MID);
    ui_mir_set_active(ic->uiMir, uiMode == ORANGEBUS_UI_MODE_MIR);
}

/* Formats the track info. metaMode: 0=title-artist, 1=artist-title,
 * 2=title, 3=title|artist. compact caps each field so the line fits 24
 * characters (displays that cannot scroll); otherwise the text is complete. */
static void format_metadata(const orangebus_metadata_t *meta, bool playing, uint8_t metaMode,
                            bool compact, char *out, size_t outSize)
{
    const int all = (int)sizeof(meta->title);
    if (!meta->title[0]) {
        snprintf(out, outSize, "%s", playing ? "Streaming" : "Bluetooth");
    } else if (!meta->artist[0] || metaMode == 2) {
        snprintf(out, outSize, "%.*s", compact ? 24 : all, meta->title);
    } else if (metaMode == 1) {
        int cap = compact ? 8 : all;
        snprintf(out, outSize, "%.*s - %.*s", cap, meta->artist, cap, meta->title);
    } else if (metaMode == 3) {
        snprintf(out, outSize, "%.*s|%.*s", compact ? 12 : all, meta->title,
                 compact ? 11 : all, meta->artist);
    } else {
        int cap = compact ? 10 : all;
        snprintf(out, outSize, "%.*s - %.*s", cap, meta->title, cap, meta->artist);
    }
}

/* Formats track info for the active UI and shows it. The MIR scrolls, so it
 * gets the full text; the MID and CD53 keep the compact 24-char version. */
void send_metadata_to_ui(ibus_ctx_t *ic, const orangebus_metadata_t *meta, bool playing)
{
    if (!meta) return;
    uint8_t uiMode = ibus_config_get(ic->config, "ui_mode");
    uint8_t metaMode = ibus_config_get(ic->config, "meta_mode");

    char metaText[ORANGEBUS_IBUS_MID_MAX_CHARS + 1];
    format_metadata(meta, playing, metaMode, true, metaText, sizeof(metaText));

    switch (uiMode) {
    case ORANGEBUS_UI_MODE_CD53:
        ui_cd53_show_title(ic->uiCd53, metaText);
        break;
    case ORANGEBUS_UI_MODE_MIR: {
        char fullText[UI_SCROLL_TEXT_MAX];
        format_metadata(meta, playing, metaMode, false, fullText, sizeof(fullText));
        ui_mir_show_title(ic->uiMir, fullText);
        break;
    }
    case ORANGEBUS_UI_MODE_MID:
        ui_mid_show_title(ic->uiMid, metaText);
        break;
    case ORANGEBUS_UI_MODE_BMBT:
        ui_bmbt_on_metadata(ic->uiBmbt, meta->title, meta->artist, meta->album);
        break;
    }
}

/* Every 100 ms, once Bluetooth is up: follows A2DP/AVRCP/HFP state changes
 * and mirrors them onto the I-BUS emulators. */
static void bt_sync_tick(ibus_ctx_t *ic)
{
    orangebus_a2dp_state_t a2dpState = a2dp_sink_get_state(ic->a2dp);
    if (a2dpState != ic->lastA2dpState) {
        orangebus_a2dp_state_t prev = ic->lastA2dpState;
        ic->lastA2dpState = a2dpState;
        if (a2dpState == ORANGEBUS_A2DP_PLAYING) {
            orangebus_metadata_t metaCopy;
            avrcp_controller_copy_metadata(ic->avrcp, &metaCopy);
            send_metadata_to_ui(ic, &metaCopy, true);
            ui_bmbt_on_playback(ic->uiBmbt, true);
        } else if (a2dpState == ORANGEBUS_A2DP_PAUSED || a2dpState == ORANGEBUS_A2DP_CONNECTED) {
            ui_bmbt_on_playback(ic->uiBmbt, false);
        }
        if (a2dpState >= ORANGEBUS_A2DP_CONNECTED
            && prev < ORANGEBUS_A2DP_CONNECTED
            && ibus_config_get(ic->config, "autoplay") != 0
            && !cdc_is_playing(ic->cdc)) {
            cdc_set_playing(ic->cdc, true);
            avrcp_controller_send_passthrough(ic->avrcp, ESP_AVRC_PT_CMD_PLAY);
        }
    }

    orangebus_metadata_t metaCopy;
    avrcp_controller_copy_metadata(ic->avrcp, &metaCopy);
    if (strcmp(metaCopy.title, ic->lastTitle) != 0 || strcmp(metaCopy.artist, ic->lastArtist) != 0) {
        strncpy(ic->lastTitle, metaCopy.title, sizeof(ic->lastTitle) - 1);
        ic->lastTitle[sizeof(ic->lastTitle) - 1] = '\0';
        strncpy(ic->lastArtist, metaCopy.artist, sizeof(ic->lastArtist) - 1);
        ic->lastArtist[sizeof(ic->lastArtist) - 1] = '\0';
        send_metadata_to_ui(ic, &metaCopy, a2dpState == ORANGEBUS_A2DP_PLAYING);
    }

    orangebus_hfp_state_t hfpState = hfp_client_get_state(ic->hfp);
    if (hfpState != ic->lastHfpState) {
        ic->lastHfpState = hfpState;
        /* Mirror the whole state each time, so leaving a call (ended,
         * rejected or missed) clears the TEL flags as well. Active
         * first: clearing "incoming" while a call is active is silent. */
        tel_set_connected(ic->tel, hfpState != ORANGEBUS_HFP_IDLE);
        tel_set_call_active(ic->tel, hfpState == ORANGEBUS_HFP_ACTIVE
                                     || hfpState == ORANGEBUS_HFP_AUDIO_OPEN);
        tel_set_call_incoming(ic->tel, hfpState == ORANGEBUS_HFP_INCOMING);
        if (hfpState != ORANGEBUS_HFP_INCOMING && hfpState != ORANGEBUS_HFP_ACTIVE) {
            ic->lastCallerId[0] = '\0';
        }
    }
    /* +CLIP usually arrives after the ring, so keep checking. */
    if (hfpState == ORANGEBUS_HFP_INCOMING || hfpState == ORANGEBUS_HFP_ACTIVE) {
        const char *callerId = hfp_client_get_caller_id(ic->hfp);
        if (callerId[0] && strcmp(callerId, ic->lastCallerId) != 0) {
            strncpy(ic->lastCallerId, callerId, sizeof(ic->lastCallerId) - 1);
            ic->lastCallerId[sizeof(ic->lastCallerId) - 1] = '\0';
            tel_set_caller_id(ic->tel, ic->lastCallerId);
        }
    }
}

/* Glowne zadanie I-BUS: odbiera pakiety, co 100ms wywoluje tick() wszystkich
 * modulow i synchronizuje stany A2DP/HFP z emulatorami I-BUS */
static void ibus_task(void *arg)
{
    ibus_ctx_t *ic = (ibus_ctx_t *)arg;
    uint32_t lastTick = xTaskGetTickCount() * portTICK_PERIOD_MS;

    /* This task runs the power policy: if it ever hangs with PWR_HOLD released
     * the board would stay on forever. The task watchdog (panic enabled in
     * sdkconfig) resets the chip instead. Out of the box it only watches the
     * idle tasks, so subscribe explicitly. */
    esp_err_t wdtRet = esp_task_wdt_add(NULL);
    if (wdtRet != ESP_OK) {
        ESP_LOGW(TAG, "ibus_task not watched by the task WDT: %s", esp_err_to_name(wdtRet));
    }

    while (1) {
        if (wdtRet == ESP_OK) esp_task_wdt_reset();
        if (ibus_is_debug_mode(ic->ibus)) {
            vTaskDelay(pdMS_TO_TICKS(100));
        } else {
            ibus_process(ic->ibus);
        }

        uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
        if (now - lastTick >= 100) {
            lastTick = now;
            kl99_tick(ic);
            bt_sync_ignition(ic);
            cdc_tick(ic->cdc);
            tel_tick(ic->tel);
            ui_cd53_tick(ic->uiCd53);
            ui_mir_tick(ic->uiMir);
            ui_mid_tick(ic->uiMid);
            ui_bmbt_tick(ic->uiBmbt);
            comfort_tick(ic->comfort);
            power_manager_tick(ic->power);

            if (ic->uiModeChanged) {
                ic->uiModeChanged = false;
                set_active_ui(ic);
            }

            /* Bluetooth/audio come up after the I-BUS (see app_run). */
            if (bt_ready(ic)) {
                bt_sync_tick(ic);
                bt_reconnect_tick(ic);
            }
        }

        /* DEBUG:* commands from SPP run here, next to the real RX handlers. */
        if (bt_ready(ic)) app_debug_poll(ic);

        /* Event-driven idle: wake early on UART RX, else re-check 100 ms
         * ticks at 10 ms granularity (CODE_REVIEW 3.3). */
        if (!ibus_is_debug_mode(ic->ibus)) {
            ibus_wait_for_data(ic->ibus, 10);
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

/* Comfort callbacks (door lock, GM/LCM variant detection) are wired to the
 * I-BUS dispatcher below; variant pings are polled in comfort_tick. */

/* NVS holds the I-BUS config, the EQ state and the Bluetooth bonds. */
static void nvs_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

/* With power gating the ESP32 cold-boots on every bus wake-up, so the I-BUS
 * side (which needs no Bluetooth) is started first and answers the radio
 * within a few hundred ms; Bluetooth and audio follow in phase 2. */
void app_run(void)
{
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, " ESP32 OrangeBus BT Test (ESP-IDF v6.0)");
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "Pair phone with 'BMW-OrangeBus'");
    ESP_LOGI(TAG, "Commands: +/- vol, m mute, p play, s pause");
    ESP_LOGI(TAG, " n next, b prev, a answer, r reject, d redial");
    ESP_LOGI(TAG, " v voice (AVRCP), V voice (HFP), h status");
    ESP_LOGI(TAG, " e toggle EQ, E show EQ bands");
    ESP_LOGI(TAG, " i ibus debug, I ibus status, x CDC bus sniffer, u cycle UI mode");
    ESP_LOGI(TAG, " U autoplay, c blink, C locks+mirrors");
    ESP_LOGI(TAG, " P power status, z force power-off");

    nvs_init();

    /* ---------- Phase 1: I-BUS, power ---------- */
    ibus_config_t *ibusConfig = ibus_config_create();
    ibus_config_init(ibusConfig);

    ibus_t *ibus = ibus_create(ibusConfig);
    if (!ibus) {
        ESP_LOGE(TAG, "I-BUS create failed (low heap), aborting init");
        return;
    }
    ibus_init(ibus);

    cdc_t *cdc = cdc_create(ibus, ibusConfig);
    cdc_init(cdc);

    tel_t *tel = tel_create(ibus, ibusConfig);
    tel_init(tel);

    ui_cd53_t *uiCd53 = ui_cd53_create(ibus, ibusConfig);
    ui_cd53_init(uiCd53);

    ui_mir_t *uiMir = ui_mir_create(ibus, ibusConfig);
    ui_mir_init(uiMir);

    ui_mid_t *uiMid = ui_mid_create(ibus, ibusConfig);
    ui_mid_init(uiMid);

    ui_bmbt_t *uiBmbt = ui_bmbt_create(ibus, ibusConfig);
    ui_bmbt_init(uiBmbt);

    comfort_t *comfort = comfort_create(ibus, ibusConfig);
    comfort_init(comfort);

    ibus_ctx_t *ic = calloc(1, sizeof(ibus_ctx_t));
    if (!ic) {
        ESP_LOGE(TAG, "Context alloc failed (low heap), aborting init");
        return;
    }
    s_ibus_ctx = ic;
    ic->ibus = ibus;
    ic->config = ibusConfig;
    ic->cdc = cdc;
    ic->tel = tel;
    ic->uiCd53 = uiCd53;
    ic->uiMir = uiMir;
    ic->uiMid = uiMid;
    ic->uiBmbt = uiBmbt;
    ic->comfort = comfort;

    /* Needs only the I-BUS: runs from boot like BlueBus, so a Bluetooth
     * start-up that hangs cannot keep the board powered. */
    power_manager_deps_t pmDeps = { .ibus = ibus, .config = ibusConfig };
    ic->power = power_manager_create(&pmDeps);
    power_manager_init(ic->power);

    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_FIRST_FRAME, on_first_frame);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_CDC_REQUEST, on_cdc_request);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_CDC_PING, on_cdc_ping);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_MFL_BUTTON, on_mfl_button);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_MFL_VOLUME, on_mfl_volume);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_IGNITION_STATUS, on_ignition_status);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_RAD_VOLUME, on_rad_volume);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_GM_STATUS, on_gm_status);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_LM_STATUS, on_lm_status);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_DOOR_LOCK, on_door_lock);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_RAD_CD_TEXT, on_rad_cd_text);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_GT_SCREEN_MODE, on_gt_screen_mode);

    set_active_ui(ic);

    /* Time-critical bus task runs above CLI/SPP so radio polls are not
     * delayed by command parsing (CODE_REVIEW 3.5). */
    if (xTaskCreate(ibus_task, "ibus_task", 6144, ic, 6, NULL) != pdPASS) {
        ESP_LOGE(TAG, "ibus_task create failed");
    }
    ESP_LOGI(TAG, "I-BUS active on UART2 (9600 8E1), starting Bluetooth...");

    /* ---------- Phase 2: Bluetooth, audio, SPP, CLI ---------- */
    bt_manager_init();

    audio_output_t *audio = audio_output_create();
    audio_output_init(audio, 44100);

    eq_processor_t *eq = eq_processor_create();
    eq_processor_init(eq, 44100);
    /* Bring back the bands, on/off switch and preset name from the last drive. */
    eq_state_t *eqState = eq_state_create(eq);
    eq_state_restore_and_start(eqState);
    audio_output_set_eq(audio, eq);

    avrcp_controller_t *avrcp = avrcp_controller_create();
    avrcp_controller_init(avrcp);

    a2dp_sink_t *a2dp = a2dp_sink_create(audio);
    a2dp_sink_init(a2dp);

    avrcp_controller_set_a2dp_sink(avrcp, a2dp);

    hfp_client_t *hfp = hfp_client_create(audio, avrcp, a2dp);
    hfp_client_init(hfp);
    hfp_client_set_enabled(hfp, !ibus_config_get(ibusConfig, "media_only"));

    esp_err_t ret = avrcp_controller_register_callbacks(avrcp);
    ESP_LOGI(TAG, "AVRCP CT init: %s", esp_err_to_name(ret));

    ret = a2dp_sink_register_callbacks(a2dp);
    ESP_LOGI(TAG, "A2DP sink init: %s", esp_err_to_name(ret));

    ret = hfp_client_register_callbacks(hfp);
    ESP_LOGI(TAG, "HFP client init: %s", esp_err_to_name(ret));

    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);

    ic->avrcp = avrcp;
    ic->a2dp = a2dp;
    ic->hfp = hfp;
    ic->audio = audio;

    spp_server_t *spp = spp_server_create(eq, ibus, cdc, tel, ibusConfig, comfort, avrcp, &ic->uiModeChanged);
    spp_server_set_eq_state(spp, eqState);
    spp_server_set_hfp(spp, hfp);
    ic->eq = eq;
    ic->spp = spp;
    app_debug_init(ic);
    ret = spp_server_init(spp);
    ESP_LOGI(TAG, "SPP server init: %s", esp_err_to_name(ret));

    cli_t *cli_inst = cli_create(audio, avrcp, a2dp, hfp, eq, ibus, cdc, tel, ibusConfig,
                                &ic->uiModeChanged, ic->power);
    cli_start(cli_inst);

    /* Publishes every ic field written above to ibus_task. Set even if a
     * Bluetooth step failed: the power manager must run regardless. */
    __atomic_store_n(&ic->btReady, true, __ATOMIC_RELEASE);

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, " INIT COMPLETE - BT discoverable!");
    ESP_LOGI(TAG, "========================================");
}
