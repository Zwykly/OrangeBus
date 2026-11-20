#include "a2dp_sink.h"
#include <stdlib.h>
#include <string.h>
#include "audio_output.h"
#include "esp_log.h"
#include "esp_a2dp_api.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define TAG "A2DP_SINK"

/* The last connected phone survives the cold boot at every bus wake-up, so
 * the next drive can page it (see app.c bt_reconnect_tick). */
#define PEER_NAMESPACE "bt"
#define PEER_KEY       "last_peer"

struct a2dp_sink_t {
    SemaphoreHandle_t lock;
    orangebus_a2dp_state_t state;
    audio_output_t *audio;
    esp_bd_addr_t peer;     /* guarded by lock */
    bool hasPeer;
};

static a2dp_sink_t *s_instance = NULL;

static void peer_load(a2dp_sink_t *sink)
{
    esp_bd_addr_t bda;
    size_t size = sizeof(bda);
    nvs_handle_t h;
    esp_err_t ret = nvs_open(PEER_NAMESPACE, NVS_READONLY, &h);
    if (ret == ESP_OK) {
        ret = nvs_get_blob(h, PEER_KEY, bda, &size);
        nvs_close(h);
    }
    if (ret != ESP_OK || size != sizeof(bda)) return;
    xSemaphoreTake(sink->lock, portMAX_DELAY);
    memcpy(sink->peer, bda, sizeof(bda));
    sink->hasPeer = true;
    xSemaphoreGive(sink->lock);
    ESP_LOGI(TAG, "Last phone: %02X:%02X:%02X:%02X:%02X:%02X",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);
}

/* Written only when the phone changes, to spare the flash. */
static void peer_save(const esp_bd_addr_t bda)
{
    nvs_handle_t h;
    esp_err_t ret = nvs_open(PEER_NAMESPACE, NVS_READWRITE, &h);
    if (ret == ESP_OK) {
        ret = nvs_set_blob(h, PEER_KEY, bda, sizeof(esp_bd_addr_t));
        if (ret == ESP_OK) ret = nvs_commit(h);
        nvs_close(h);
    }
    if (ret != ESP_OK) ESP_LOGW(TAG, "Saving last phone failed: %s", esp_err_to_name(ret));
}

/* Callback przekazujacy przychodzace dane audio A2DP do wyjscia audio */
static void a2dp_data_cb(const uint8_t *data, uint32_t len)
{
    if (s_instance) {
        audio_output_a2dp_data_cb(s_instance->audio, data, len);
    }
}

/* Glowny callback zdarzen A2DP (polaczenie, stan audio) */
static void a2dp_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param)
{
    a2dp_sink_t *sink = s_instance;
    if (!sink) return;

    switch (event) {
    case ESP_A2D_CONNECTION_STATE_EVT:
        if (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
            if (sink->lock) xSemaphoreTake(sink->lock, portMAX_DELAY);
            bool changed = !sink->hasPeer
                || memcmp(sink->peer, param->conn_stat.remote_bda, sizeof(esp_bd_addr_t)) != 0;
            memcpy(sink->peer, param->conn_stat.remote_bda, sizeof(esp_bd_addr_t));
            sink->hasPeer = true;
            if (sink->lock) xSemaphoreGive(sink->lock);
            if (changed) peer_save(param->conn_stat.remote_bda);
            a2dp_sink_set_state(sink, ORANGEBUS_A2DP_CONNECTED);
            ESP_LOGI(TAG, "A2DP Connected");
        } else if (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
            a2dp_sink_set_state(sink, ORANGEBUS_A2DP_IDLE);
            ESP_LOGI(TAG, "A2DP Disconnected");
        }
        break;
    case ESP_A2D_AUDIO_CFG_EVT:
        /* The phone picked the codec settings: the I2S must run at the same
         * rate or audio plays slow and the excess is dropped. */
        audio_output_set_a2dp_codec(sink->audio, param->audio_cfg.mcc.type,
                                    param->audio_cfg.mcc.cie.sbc_info.samp_freq);
        break;
    case ESP_A2D_AUDIO_STATE_EVT:
        if (param->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED) {
            a2dp_sink_set_state(sink, ORANGEBUS_A2DP_PLAYING);
            audio_output_switch_a2dp(sink->audio);
            audio_output_set_mute(sink->audio, false);
            ESP_LOGI(TAG, "A2DP Playing");
        } else if (param->audio_stat.state == ESP_A2D_AUDIO_STATE_SUSPEND) {
            a2dp_sink_set_state(sink, ORANGEBUS_A2DP_PAUSED);
            ESP_LOGI(TAG, "A2DP Suspended");
        }
        break;
    default:
        break;
    }
}

/* Konstruktor sinka A2DP - alokuje strukture i wiaze z wyjsciem audio */
a2dp_sink_t *a2dp_sink_create(audio_output_t *audio)
{
    a2dp_sink_t *sink = calloc(1, sizeof(a2dp_sink_t));
    if (!sink) return NULL;
    sink->audio = audio;
    sink->lock = xSemaphoreCreateMutex();
    if (!sink->lock) {
        free(sink);
        return NULL;
    }
    return sink;
}

void a2dp_sink_destroy(a2dp_sink_t *sink)
{
    if (!sink) return;
    if (sink->lock) vSemaphoreDelete(sink->lock);
    free(sink);
}

/* Init is intentionally minimal: allocation happens in create, stack
 * registration in register_callbacks; kept as a checked no-op for API symmetry. */
esp_err_t a2dp_sink_init(a2dp_sink_t *sink)
{
    if (!sink) return ESP_ERR_INVALID_ARG;
    return ESP_OK;
}

orangebus_a2dp_state_t a2dp_sink_get_state(const a2dp_sink_t *sink)
{
    if (!sink) {
        ESP_LOGW(TAG, "get_state called with NULL handle");
        return ORANGEBUS_A2DP_IDLE;
    }
    a2dp_sink_t *mut = (a2dp_sink_t *)sink;
    orangebus_a2dp_state_t st = ORANGEBUS_A2DP_IDLE;
    if (mut->lock) xSemaphoreTake(mut->lock, portMAX_DELAY);
    st = sink->state;
    if (mut->lock) xSemaphoreGive(mut->lock);
    return st;
}

void a2dp_sink_set_state(a2dp_sink_t *sink, orangebus_a2dp_state_t state)
{
    if (!sink) return;
    if (sink->lock) xSemaphoreTake(sink->lock, portMAX_DELAY);
    sink->state = state;
    if (sink->lock) xSemaphoreGive(sink->lock);
}

orangebus_a2dp_state_t *a2dp_sink_get_state_ptr(a2dp_sink_t *sink)
{
    return sink ? &sink->state : NULL;
}

const char *a2dp_sink_state_str(orangebus_a2dp_state_t state)
{
    switch (state) {
    case ORANGEBUS_A2DP_PLAYING:    return "PLAYING";
    case ORANGEBUS_A2DP_CONNECTED:  return "CONNECTED";
    case ORANGEBUS_A2DP_PAUSED:     return "PAUSED";
    case ORANGEBUS_A2DP_CONNECTING: return "CONNECTING";
    default:                      return "IDLE";
    }
}

void a2dp_sink_set_hfp_state_ref(a2dp_sink_t *sink, orangebus_hfp_state_t *ref)
{
    /* Deprecated no-op: the raw HFP pointer was never read and bypassed the
     * owning module's invariants (CODE_REVIEW 1.6). Kept for ABI compat;
     * read HFP state via hfp_client_get_state() instead. */
    (void)sink;
    (void)ref;
}

/* Rejestruje callbacki A2DP w stosie Bluetooth i inicjalizuje sink */
bool a2dp_sink_get_peer(a2dp_sink_t *sink, uint8_t bda[6])
{
    if (!sink || !bda) return false;
    if (sink->lock) xSemaphoreTake(sink->lock, portMAX_DELAY);
    bool has = sink->hasPeer;
    if (has) memcpy(bda, sink->peer, sizeof(esp_bd_addr_t));
    if (sink->lock) xSemaphoreGive(sink->lock);
    return has;
}

void a2dp_sink_disconnect(a2dp_sink_t *sink)
{
    esp_bd_addr_t bda;
    if (a2dp_sink_get_state(sink) < ORANGEBUS_A2DP_CONNECTED) return;
    if (!a2dp_sink_get_peer(sink, bda)) return;
    esp_err_t ret = esp_a2d_sink_disconnect(bda);
    ESP_LOGI(TAG, "A2DP disconnect: %s", esp_err_to_name(ret));
}

void a2dp_sink_connect(a2dp_sink_t *sink, const uint8_t bda[6])
{
    if (!sink || !bda) return;
    esp_bd_addr_t addr;
    memcpy(addr, bda, sizeof(addr));
    esp_err_t ret = esp_a2d_sink_connect(addr);
    ESP_LOGI(TAG, "A2DP connect: %s", esp_err_to_name(ret));
}

esp_err_t a2dp_sink_register_callbacks(a2dp_sink_t *sink)
{
    if (!sink) return ESP_ERR_INVALID_ARG;
    peer_load(sink);
    s_instance = sink;
    esp_a2d_register_callback(a2dp_cb);
    esp_err_t ret = esp_a2d_sink_init();
    esp_a2d_sink_register_data_callback(a2dp_data_cb);
    return ret;
}
