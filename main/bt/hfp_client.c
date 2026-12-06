/*
 * Bluetooth hands-free link (HFP).
 *
 * Makes the car a hands-free kit for the phone: follows the call state,
 * receives the caller's number, answers and ends calls, starts the voice
 * assistant, and carries the call sound (phone -> car speakers, microphone
 * -> phone). Music is paused during a call and resumed afterwards.
 */

#include "hfp_client.h"
#include <stdlib.h>
#include <string.h>
#include "audio_output.h"
#include "avrcp_controller.h"
#include "a2dp_sink.h"
#include "esp_log.h"
#include "esp_hf_client_api.h"
#include "esp_avrc_api.h"
#include "freertos/FreeRTOS.h"

#define TAG "HFP_CLIENT"

struct hfp_client_t {
    orangebus_hfp_state_t state;
    esp_bd_addr_t peer_bda;                 /* the connected phone's address */
    bool slc;                               /* the hands-free link to the phone is up */
    esp_hf_call_status_t call_ind;          /* the phone's last "call in progress" report */
    esp_hf_call_setup_status_t setup_ind;   /* the phone's last "call being set up" report (ringing, dialling) */
    bool sco_open;                          /* call sound is flowing between phone and car */
    bool sco_is_msbc;                       /* the call sound is wide-band (16 kHz) rather than 8 kHz */
    bool a2dp_was_playing;                  /* music was playing when the call started, so resume it after */
    bool vra_active;                        /* the phone's voice assistant is listening */
    bool enabled;                           /* false = music-only mode (hands-free switched off) */
    bool registered;                        /* hfp_client_register_callbacks has run */
    char caller_id[33];                     /* the caller's number */
    audio_output_t *audio;
    avrcp_controller_t *avrcp;
    a2dp_sink_t *a2dp;
};

/* The one hands-free link. A global because Bluetooth calls us without
 * passing any pointer of ours. */
static hfp_client_t *s_instance = NULL;

/* Called by Bluetooth with call sound from the phone; passes it to the
 * audio output (the car speakers). */
static void hfp_audio_recv_cb(const uint8_t *data, uint32_t len)
{
    if (s_instance) {
        audio_output_hfp_recv_cb(s_instance->audio, data, len);
    }
}

/* Called by Bluetooth when it needs microphone sound to send to the phone.
 * Sends silence if nothing is set up. */
static uint32_t hfp_audio_send_cb(uint8_t *data, uint32_t len)
{
    if (s_instance) {
        return audio_output_hfp_send_cb(s_instance->audio, data, len);
    }
    if (data && len) memset(data, 0, len);
    return len;
}

/* True for the states that count as "in a call" (ringing, dialling or
 * talking). */
static bool state_in_call(orangebus_hfp_state_t s)
{
    return s == ORANGEBUS_HFP_INCOMING || s == ORANGEBUS_HFP_OUTGOING || s == ORANGEBUS_HFP_ACTIVE;
}

/* A call started: pause the music and ask the phone to send the call sound
 * to us. */
static void on_call_start(hfp_client_t *hf)
{
    hf->a2dp_was_playing = (a2dp_sink_get_state(hf->a2dp) == ORANGEBUS_A2DP_PLAYING);
    if (hf->a2dp_was_playing) {
        avrcp_controller_send_passthrough(hf->avrcp, ESP_AVRC_PT_CMD_PAUSE);
    }
    if (!hf->sco_open) {
        esp_hf_client_connect_audio(hf->peer_bda);
    }
}

/* The call is over (ended, rejected, missed or the phone disconnected):
 * close the call sound, switch the audio back to music and resume the music
 * if it was playing before. */
static void on_call_end(hfp_client_t *hf)
{
    hf->caller_id[0] = '\0';
    if (hf->sco_open && hf->slc) {
        esp_hf_client_disconnect_audio(hf->peer_bda);
    }
    audio_output_switch_a2dp(hf->audio);
    if (hf->a2dp_was_playing && a2dp_sink_get_state(hf->a2dp) >= ORANGEBUS_A2DP_CONNECTED) {
        avrcp_controller_send_passthrough(hf->avrcp, ESP_AVRC_PT_CMD_PLAY);
    }
    hf->a2dp_was_playing = false;
    ESP_LOGI(TAG, "Call ended");
}

/* Works out the call state from everything the phone has reported so far,
 * rather than reacting to single events. Different phones send their
 * reports ("ringing", "call set-up", "call sound open"...) in different
 * orders, and the result must be the same either way. In particular, open
 * call sound must never hide a ringing call - otherwise the steering-wheel
 * button would end the call instead of answering it. */
static void update_state(hfp_client_t *hf)
{
    orangebus_hfp_state_t prev = hf->state;
    orangebus_hfp_state_t next;
    if (!hf->slc) {
        next = ORANGEBUS_HFP_IDLE;
    } else if (hf->call_ind == ESP_HF_CALL_STATUS_CALL_IN_PROGRESS) {
        next = ORANGEBUS_HFP_ACTIVE;
    } else if (hf->setup_ind == ESP_HF_CALL_SETUP_STATUS_INCOMING) {
        next = ORANGEBUS_HFP_INCOMING;
    } else if (hf->setup_ind == ESP_HF_CALL_SETUP_STATUS_OUTGOING_DIALING
               || hf->setup_ind == ESP_HF_CALL_SETUP_STATUS_OUTGOING_ALERTING) {
        next = ORANGEBUS_HFP_OUTGOING;
    } else if (hf->sco_open) {
        next = ORANGEBUS_HFP_AUDIO_OPEN;
    } else {
        next = ORANGEBUS_HFP_CONNECTED;
    }
    if (next == prev) return;
    hf->state = next;
    if (!state_in_call(prev) && state_in_call(next)) {
        on_call_start(hf);
    } else if (state_in_call(prev) && !state_in_call(next)) {
        on_call_end(hf);
    }
}

/* Called by Bluetooth for hands-free events: phone connected or
 * disconnected, call sound opened or closed, ringing, caller number, call
 * state reports, voice assistant on/off. */
static void hfp_client_cb(esp_hf_client_cb_event_t event, esp_hf_client_cb_param_t *param)
{
    hfp_client_t *hf = s_instance;
    if (!hf) return;

    switch (event) {
    case ESP_HF_CLIENT_CONNECTION_STATE_EVT: {
        esp_hf_client_connection_state_t state = param->conn_stat.state;
        if (state == ESP_HF_CLIENT_CONNECTION_STATE_CONNECTED ||
            state == ESP_HF_CLIENT_CONNECTION_STATE_SLC_CONNECTED) {
            hf->slc = true;
            memcpy(hf->peer_bda, param->conn_stat.remote_bda, sizeof(esp_bd_addr_t));
            ESP_LOGI(TAG, "HFP Connected");
            if (!__atomic_load_n(&hf->enabled, __ATOMIC_ACQUIRE)) {
                /* Music-only mode was switched on while this phone was
                 * connecting: disconnect it again. */
                esp_hf_client_disconnect(hf->peer_bda);
            }
        } else if (state == ESP_HF_CLIENT_CONNECTION_STATE_DISCONNECTED) {
            hf->slc = false;
            hf->sco_open = false;
            hf->vra_active = false;
            hf->call_ind = ESP_HF_CALL_STATUS_NO_CALLS;
            hf->setup_ind = ESP_HF_CALL_SETUP_STATUS_IDLE;
            ESP_LOGI(TAG, "HFP Disconnected");
            if (!__atomic_load_n(&hf->enabled, __ATOMIC_ACQUIRE)) {
                /* Second step of hfp_client_set_enabled(false): now that
                 * the phone is disconnected, stop offering hands-free. */
                esp_hf_client_deinit();
            }
        }
        update_state(hf);
        break;
    }
    case ESP_HF_CLIENT_AUDIO_STATE_EVT: {
        esp_hf_client_audio_state_t audio_state = param->audio_stat.state;
        if (audio_state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED_MSBC) {
            hf->sco_open = true;
            hf->sco_is_msbc = true;
            audio_output_switch_sco(hf->audio, true);
            ESP_LOGI(TAG, "SCO Audio Open (mSBC 16kHz)");
        } else if (audio_state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED) {
            hf->sco_open = true;
            hf->sco_is_msbc = false;
            audio_output_switch_sco(hf->audio, false);
            ESP_LOGI(TAG, "SCO Audio Open (CVSD 8kHz)");
        } else if (audio_state == ESP_HF_CLIENT_AUDIO_STATE_DISCONNECTED) {
            hf->sco_open = false;
            /* Switch the audio back to music (44.1 kHz). Otherwise music
             * stays silent after using the voice assistant, or after a
             * call was moved to the phone's own speaker. */
            audio_output_switch_a2dp(hf->audio);
            ESP_LOGI(TAG, "SCO Audio Closed");
        }
        update_state(hf);
        break;
    }
    case ESP_HF_CLIENT_RING_IND_EVT:
        ESP_LOGI(TAG, "HFP Ring!");
        /* Phones normally report "incoming call" before they ring. If one
         * did not, treat the ring itself as an incoming call. */
        if (hf->call_ind != ESP_HF_CALL_STATUS_CALL_IN_PROGRESS
            && hf->setup_ind != ESP_HF_CALL_SETUP_STATUS_INCOMING) {
            hf->setup_ind = ESP_HF_CALL_SETUP_STATUS_INCOMING;
            update_state(hf);
        }
        break;
    case ESP_HF_CLIENT_CLIP_EVT: {
        const char *num = param->clip.number;
        if (num) {
            strncpy(hf->caller_id, num, sizeof(hf->caller_id) - 1);
            hf->caller_id[sizeof(hf->caller_id) - 1] = '\0';
            ESP_LOGI(TAG, "Caller ID: %s", num);
        }
        break;
    }
    case ESP_HF_CLIENT_CIND_CALL_SETUP_EVT:
        hf->setup_ind = param->call_setup.status;
        update_state(hf);
        break;
    case ESP_HF_CLIENT_CIND_CALL_EVT:
        hf->call_ind = param->call.status;
        if (hf->call_ind == ESP_HF_CALL_STATUS_CALL_IN_PROGRESS) {
            ESP_LOGI(TAG, "Call active");
        }
        update_state(hf);
        break;
    case ESP_HF_CLIENT_PROF_STATE_EVT:
        ESP_LOGI(TAG, "HFP profile state: %d", param->prof_stat.state);
        break;
    case ESP_HF_CLIENT_BVRA_EVT:
        hf->vra_active = (param->bvra.value == ESP_HF_VR_STATE_ENABLED);
        ESP_LOGI(TAG, "Voice recognition %s", hf->vra_active ? "ENABLED" : "DISABLED");
        break;
    default:
        break;
    }
}

/* Creates the hands-free link, connected to the audio output, the music
 * remote control and the music link. Returns NULL if there is not enough
 * memory. */
hfp_client_t *hfp_client_create(audio_output_t *audio, avrcp_controller_t *avrcp, a2dp_sink_t *a2dp)
{
    hfp_client_t *hf = calloc(1, sizeof(hfp_client_t));
    if (!hf) return NULL;
    hf->audio = audio;
    hf->avrcp = avrcp;
    hf->a2dp = a2dp;
    hf->enabled = true;
    return hf;
}

void hfp_client_destroy(hfp_client_t *hf)
{
    if (hf) free(hf);
}

/* Nothing to do here: memory is set up in hfp_client_create and Bluetooth
 * in hfp_client_register_callbacks. Kept so every part starts the same way. */
esp_err_t hfp_client_init(hfp_client_t *hf)
{
    if (!hf) return ESP_ERR_INVALID_ARG;
    return ESP_OK;
}

/* Current call state. */
orangebus_hfp_state_t hfp_client_get_state(const hfp_client_t *hf)
{
    if (!hf) {
        ESP_LOGW(TAG, "get_state called with NULL handle");
        return ORANGEBUS_HFP_IDLE;
    }
    return hf->state;
}

/* Direct access to the call state. */
orangebus_hfp_state_t *hfp_client_get_state_ptr(hfp_client_t *hf)
{
    return hf ? &hf->state : NULL;
}

/* Readable name of a call state, for logs. */
const char *hfp_client_state_str(orangebus_hfp_state_t state)
{
    switch (state) {
    case ORANGEBUS_HFP_ACTIVE:     return "ACTIVE";
    case ORANGEBUS_HFP_INCOMING:   return "INCOMING";
    case ORANGEBUS_HFP_OUTGOING:   return "OUTGOING";
    case ORANGEBUS_HFP_AUDIO_OPEN: return "SCO OPEN";
    case ORANGEBUS_HFP_CONNECTED:  return "CONNECTED";
    default:                     return "IDLE";
    }
}

/* The caller's number ("" if unknown). */
const char *hfp_client_get_caller_id(const hfp_client_t *hf)
{
    if (!hf) {
        ESP_LOGW(TAG, "get_caller_id called with NULL handle");
        return "";
    }
    return hf->caller_id;
}

/* True while the voice assistant is listening. */
bool hfp_client_is_vra_active(const hfp_client_t *hf)
{
    return hf ? hf->vra_active : false;
}

/* Answers the call, if the phone is ringing. */
void hfp_client_answer(hfp_client_t *hf)
{
    if (hf && hf->state == ORANGEBUS_HFP_INCOMING) {
        esp_hf_client_answer_call();
    }
}

/* Rejects a ringing call, or ends a call in progress or being dialled. */
void hfp_client_reject(hfp_client_t *hf)
{
    if (!hf) return;
    if (hf->state == ORANGEBUS_HFP_INCOMING || hf->state == ORANGEBUS_HFP_ACTIVE ||
        hf->state == ORANGEBUS_HFP_OUTGOING) {
        esp_hf_client_reject_call();
    }
}

/* Calls the last dialled number again. */
void hfp_client_redial(hfp_client_t *hf)
{
    if (hf && hf->state >= ORANGEBUS_HFP_CONNECTED) {
        esp_hf_client_dial(NULL);
    }
}

/* Disconnects the hands-free link, if connected. */
void hfp_client_disconnect(hfp_client_t *hf)
{
    if (!hf || !hf->slc) return;
    esp_err_t ret = esp_hf_client_disconnect(hf->peer_bda);
    ESP_LOGI(TAG, "HFP disconnect: %s", esp_err_to_name(ret));
}

/* Asks the given phone to connect for calls (not in music-only mode, and
 * not if already connected). */
void hfp_client_connect(hfp_client_t *hf, const uint8_t bda[6])
{
    if (!hf || !bda || hf->slc || !hfp_client_is_enabled(hf)) return;
    esp_bd_addr_t addr;
    memcpy(addr, bda, sizeof(addr));
    esp_err_t ret = esp_hf_client_connect(addr);
    ESP_LOGI(TAG, "HFP connect: %s", esp_err_to_name(ret));
}

/* Starts the phone's voice assistant, or stops it if it is listening. */
void hfp_client_toggle_voice_recognition(hfp_client_t *hf)
{
    if (!hf || hf->state < ORANGEBUS_HFP_CONNECTED) return;
    if (hf->vra_active) {
        esp_hf_client_stop_voice_recognition();
    } else {
        esp_hf_client_start_voice_recognition();
    }
}

/* False in music-only mode. */
bool hfp_client_is_enabled(const hfp_client_t *hf)
{
    return hf ? __atomic_load_n(&hf->enabled, __ATOMIC_ACQUIRE) : false;
}

/* Switches hands-free on or off (music-only mode).
 * Switching off must also stop us advertising hands-free to phones, or the
 * phone keeps trying to connect for calls and sends calls to us anyway.
 * esp_hf_client_deinit does that, but only once no phone is connected. So a
 * connected phone is disconnected first, and the rest happens when the
 * "disconnected" event arrives in hfp_client_cb. */
void hfp_client_set_enabled(hfp_client_t *hf, bool enabled)
{
    if (!hf) return;
    bool was = __atomic_exchange_n(&hf->enabled, enabled, __ATOMIC_ACQ_REL);
    if (was == enabled || !hf->registered) return;

    if (enabled) {
        esp_err_t ret = esp_hf_client_init();
        ESP_LOGI(TAG, "HFP enabled: %s", esp_err_to_name(ret));
    } else if (hf->slc) {
        ESP_LOGI(TAG, "HFP disabled (media-only), dropping the phone's HFP link");
        esp_hf_client_disconnect(hf->peer_bda);
    } else {
        esp_err_t ret = esp_hf_client_deinit();
        ESP_LOGI(TAG, "HFP disabled (media-only): %s", esp_err_to_name(ret));
    }
}

/* Connects the hands-free part to Bluetooth and starts it, unless music-only
 * mode is on. The sound callbacks stay registered even if hands-free is
 * later switched off and on again. */
esp_err_t hfp_client_register_callbacks(hfp_client_t *hf)
{
    if (!hf) return ESP_ERR_INVALID_ARG;
    s_instance = hf;
    esp_hf_client_register_callback(hfp_client_cb);
    esp_hf_client_register_data_callback(hfp_audio_recv_cb, hfp_audio_send_cb);
    hf->registered = true;
    if (!hfp_client_is_enabled(hf)) {
        ESP_LOGI(TAG, "Media-only mode: HFP not started");
        return ESP_OK;
    }
    return esp_hf_client_init();
}
