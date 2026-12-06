/*
 * Bluetooth music remote control (AVRCP).
 *
 * Sends button presses to the phone (play, pause, next, previous, voice
 * assistant, shuffle) and collects the track info (title, artist, album)
 * the phone sends whenever the track changes.
 */

#include "avrcp_controller.h"
#include "a2dp_sink.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_avrc_api.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define TAG "AVRCP_CTL"

#define AVRCP_TL_MASK      0x0F   /* request numbers go from 0 to 15 and then start over */
#define AVRCP_CMD_QUEUE_LEN 8      /* how many button presses can wait to be sent */

/* One button press waiting to be sent. */
typedef struct {
    uint8_t cmd;
} avrcp_cmd_t;

struct avrcp_controller_t {
    QueueHandle_t cmd_queue;         /* button presses waiting to be sent */
    TaskHandle_t worker_task;        /* the task that sends them */
    TickType_t last_cmd_tick;        /* when the last button press was sent */
    uint32_t txn_count;              /* counter for numbering requests */
    SemaphoreHandle_t metaMutex;     /* lets only one task at a time touch the track info */
    orangebus_metadata_t metadata;   /* finished track info: what the display shows */
    orangebus_metadata_t pending;    /* track info being collected for the new track */
    uint8_t meta_field_count;        /* which parts have arrived: 1 = title, 2 = artist, 4 = album */
    TimerHandle_t meta_timer;        /* stops waiting for missing parts after 2 s */
    bool meta_requesting;            /* we are waiting for track info */
    struct a2dp_sink_t *a2dp_sink;
    orangebus_a2dp_state_t *a2dp_state_ref;   /* old way to report play/pause, see set_a2dp_sink */
    bool connected;            /* the remote-control link is up (read and written as one safe step) */
    int8_t shuffle_wanted;     /* -1 = not set since start-up, otherwise 0 off / 1 on (one safe step) */
};

/* The one remote control. A global because Bluetooth calls us without
 * passing any pointer of ours. */
static avrcp_controller_t *s_instance = NULL;

/* Each request to the phone carries a number (0-15) so the phone's answer
 * can be matched to it. Returns the next number. */
static uint8_t next_txn_label(avrcp_controller_t *ac)
{
    uint8_t tl = (uint8_t)(ac->txn_count & AVRCP_TL_MASK);
    ac->txn_count++;
    return tl;
}

/* Writes the new track info to the log. */
static void notify_metadata(avrcp_controller_t *ac)
{
    /* Take a copy while holding the lock: the Bluetooth task may be
     * writing new info at the same time. */
    orangebus_metadata_t snap;
    if (ac->metaMutex) xSemaphoreTake(ac->metaMutex, portMAX_DELAY);
    memcpy(&snap, &ac->metadata, sizeof(snap));
    if (ac->metaMutex) xSemaphoreGive(ac->metaMutex);
    ESP_LOGI(TAG, "Metadata: \"%s\" by %s (%s)",
             snap.title[0] ? snap.title : "-",
             snap.artist[0] ? snap.artist : "-",
             snap.album[0] ? snap.album : "-");
}

/* Makes the collected track info the current one. The caller must hold the
 * lock. Swapping it in all at once (instead of clearing it and filling it
 * part by part) means the display - and the I-BUS - is updated only once
 * per track. */
static void publish_pending_locked(avrcp_controller_t *ac)
{
    memcpy(&ac->metadata, &ac->pending, sizeof(ac->metadata));
    ac->meta_requesting = false;
}

/* Starts collecting new track info: asks the phone for the title, artist
 * and album. */
static void request_metadata_impl(avrcp_controller_t *ac)
{
    if (ac->metaMutex) xSemaphoreTake(ac->metaMutex, portMAX_DELAY);
    ac->meta_field_count = 0;
    memset(&ac->pending, 0, sizeof(ac->pending));
    ac->meta_requesting = true;
    if (ac->metaMutex) xSemaphoreGive(ac->metaMutex);
    esp_avrc_ct_send_metadata_cmd(next_txn_label(ac), ESP_AVRC_MD_ATTR_TITLE);
    esp_avrc_ct_send_metadata_cmd(next_txn_label(ac), ESP_AVRC_MD_ATTR_ARTIST);
    esp_avrc_ct_send_metadata_cmd(next_txn_label(ac), ESP_AVRC_MD_ATTR_ALBUM);
}

/* Called 2 s after the last part of the track info arrived, if not all
 * parts came. Uses whatever has arrived. */
static void meta_timer_cb(TimerHandle_t timer)
{
    avrcp_controller_t *ac = s_instance;
    if (!ac) return;
    bool pending = false;
    if (ac->metaMutex) xSemaphoreTake(ac->metaMutex, portMAX_DELAY);
    pending = ac->meta_requesting;
    /* Waited long enough: the phone did not send every part (for example
     * there is no album). */
    if (pending) publish_pending_locked(ac);
    if (ac->metaMutex) xSemaphoreGive(ac->metaMutex);
    if (pending) notify_metadata(ac);
}

/* One part of the track info (title, artist or album) arrived. Once all
 * three are in, they become the current track info. */
static void on_avrcp_meta(avrcp_controller_t *ac, uint8_t attr_id, const uint8_t *val, uint8_t len)
{
    char buf[81] = "";
    if (len > 80) len = 80;
    memcpy(buf, val, len);
    buf[len] = '\0';

    if (ac->metaMutex) xSemaphoreTake(ac->metaMutex, portMAX_DELAY);
    switch (attr_id) {
    case ESP_AVRC_MD_ATTR_TITLE:
        strncpy(ac->pending.title, buf, 80);
        ac->pending.title[80] = '\0';
        ac->meta_field_count |= 0x01;
        break;
    case ESP_AVRC_MD_ATTR_ARTIST:
        strncpy(ac->pending.artist, buf, 80);
        ac->pending.artist[80] = '\0';
        ac->meta_field_count |= 0x02;
        break;
    case ESP_AVRC_MD_ATTR_ALBUM:
        strncpy(ac->pending.album, buf, 80);
        ac->pending.album[80] = '\0';
        ac->meta_field_count |= 0x04;
        break;
    default:
        if (ac->metaMutex) xSemaphoreGive(ac->metaMutex);
        return;
    }

    bool complete = (ac->meta_field_count == 0x07);
    if (complete) publish_pending_locked(ac);
    if (ac->metaMutex) xSemaphoreGive(ac->metaMutex);

    if (complete) {
        notify_metadata(ac);
        if (ac->meta_timer) xTimerStop(ac->meta_timer, 0);
    } else if (ac->meta_timer) {
        xTimerReset(ac->meta_timer, 0);
    }
}

/* Tells the phone to switch shuffle on or off. */
static void send_shuffle(avrcp_controller_t *ac, bool on)
{
    esp_err_t ret = esp_avrc_ct_send_set_player_value_cmd(next_txn_label(ac),
        ESP_AVRC_PS_SHUFFLE_MODE, on ? ESP_AVRC_PS_SHUFFLE_ALL : ESP_AVRC_PS_SHUFFLE_OFF);
    ESP_LOGI(TAG, "Shuffle %s: %s", on ? "on" : "off", esp_err_to_name(ret));
}

/* Background task that sends the queued button presses one by one. Each
 * press is sent as "button down", then "button up" 50 ms later, with at
 * least 100 ms between presses, because some phones miss presses that come
 * too fast. */
static void avrcp_cmd_worker(void *arg)
{
    avrcp_controller_t *ac = (avrcp_controller_t *)arg;
    avrcp_cmd_t item;
    while (1) {
        if (xQueueReceive(ac->cmd_queue, &item, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        TickType_t now = xTaskGetTickCount();
        TickType_t min_interval = pdMS_TO_TICKS(AVRCP_CMD_MIN_INTERVAL_MS);
        if ((now - ac->last_cmd_tick) < min_interval) {
            vTaskDelay(min_interval - (now - ac->last_cmd_tick));
        }

        esp_err_t ret = esp_avrc_ct_send_passthrough_cmd(next_txn_label(ac), item.cmd, ESP_AVRC_PT_CMD_STATE_PRESSED);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "AVRCP PRESSED cmd 0x%02X failed: %s", item.cmd, esp_err_to_name(ret));
            ac->last_cmd_tick = xTaskGetTickCount();
            continue;
        }

        vTaskDelay(pdMS_TO_TICKS(AVRCP_PRESSED_RELEASED_GAP_MS));

        ret = esp_avrc_ct_send_passthrough_cmd(next_txn_label(ac), item.cmd, ESP_AVRC_PT_CMD_STATE_RELEASED);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "AVRCP RELEASED cmd 0x%02X failed: %s", item.cmd, esp_err_to_name(ret));
        }

        ac->last_cmd_tick = xTaskGetTickCount();
    }
}

/* Called by Bluetooth for remote-control events: connected or
 * disconnected, what the phone supports, track info, and "something
 * changed" notices (new track, play/pause). */
static void avrcp_ct_cb(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *param)
{
    avrcp_controller_t *ac = s_instance;
    if (!ac) return;

    switch (event) {
    case ESP_AVRC_CT_CONNECTION_STATE_EVT:
        __atomic_store_n(&ac->connected, param->conn_stat.connected, __ATOMIC_RELAXED);
        if (param->conn_stat.connected) {
            ESP_LOGI(TAG, "AVRCP Connected");
        } else {
            ESP_LOGI(TAG, "AVRCP Disconnected");
            if (ac->metaMutex) xSemaphoreTake(ac->metaMutex, portMAX_DELAY);
            memset(&ac->metadata, 0, sizeof(ac->metadata));
            memset(&ac->pending, 0, sizeof(ac->pending));
            ac->meta_field_count = 0;
            ac->meta_requesting = false;
            if (ac->metaMutex) xSemaphoreGive(ac->metaMutex);
        }
        break;
    case ESP_AVRC_CT_REMOTE_FEATURES_EVT:
        if (param->rmt_feats.feat_mask & ESP_AVRC_FEAT_META_DATA) {
            esp_avrc_ct_send_get_rn_capabilities_cmd(next_txn_label(ac));
            request_metadata_impl(ac);
            /* A phone that reconnects gets the radio's random setting
             * again. */
            int8_t want = __atomic_load_n(&ac->shuffle_wanted, __ATOMIC_RELAXED);
            if (want >= 0) send_shuffle(ac, want != 0);
        }
        ESP_LOGI(TAG, "AVRCP Remote features received");
        break;
    case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT: {
        /* Ask the phone to tell us when the track changes and when music
         * starts or pauses. */
        esp_avrc_rn_evt_cap_mask_t evt_mask = param->get_rn_caps_rsp.evt_set;
        if (esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &evt_mask, ESP_AVRC_RN_TRACK_CHANGE)) {
            esp_avrc_ct_send_register_notification_cmd(next_txn_label(ac), ESP_AVRC_RN_TRACK_CHANGE, 0);
        }
        if (esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &evt_mask, ESP_AVRC_RN_PLAY_STATUS_CHANGE)) {
            esp_avrc_ct_send_register_notification_cmd(next_txn_label(ac), ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0);
        }
        break;
    }
    case ESP_AVRC_CT_METADATA_RSP_EVT: {
        const char *txt = (const char *)param->meta_rsp.attr_text;
        if (txt) {
            on_avrcp_meta(ac, param->meta_rsp.attr_id, (const uint8_t *)txt, param->meta_rsp.attr_length);
        }
        break;
    }
    case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
        /* Each notice is sent only once, so we ask for the next one right
         * after it arrives. */
        if (param->change_ntf.event_id == ESP_AVRC_RN_TRACK_CHANGE) {
            request_metadata_impl(ac);
            esp_avrc_ct_send_register_notification_cmd(next_txn_label(ac), ESP_AVRC_RN_TRACK_CHANGE, 0);
        } else if (param->change_ntf.event_id == ESP_AVRC_RN_PLAY_STATUS_CHANGE) {
            esp_avrc_playback_stat_t play_status = param->change_ntf.event_parameter.playback;
            if (play_status == ESP_AVRC_PLAYBACK_PLAYING) {
                if (ac->a2dp_sink) {
                    a2dp_sink_set_state(ac->a2dp_sink, ORANGEBUS_A2DP_PLAYING);
                } else if (ac->a2dp_state_ref) {
                    *ac->a2dp_state_ref = ORANGEBUS_A2DP_PLAYING;
                }
            } else if (play_status == ESP_AVRC_PLAYBACK_PAUSED) {
                if (ac->a2dp_sink) {
                    a2dp_sink_set_state(ac->a2dp_sink, ORANGEBUS_A2DP_PAUSED);
                } else if (ac->a2dp_state_ref) {
                    *ac->a2dp_state_ref = ORANGEBUS_A2DP_PAUSED;
                }
            }
            ESP_LOGI(TAG, "Play status: %d", play_status);
            esp_avrc_ct_send_register_notification_cmd(next_txn_label(ac), ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0);
        }
        break;
    default:
        break;
    }
}

/* Creates the remote control. Returns NULL if there is not enough memory. */
avrcp_controller_t *avrcp_controller_create(void)
{
    avrcp_controller_t *ac = calloc(1, sizeof(avrcp_controller_t));
    if (!ac) return NULL;
    ac->shuffle_wanted = -1;
    ac->metaMutex = xSemaphoreCreateMutex();
    if (!ac->metaMutex) {
        free(ac);
        return NULL;
    }
    return ac;
}

void avrcp_controller_destroy(avrcp_controller_t *ac)
{
    if (!ac) return;
    if (ac->meta_timer) xTimerDelete(ac->meta_timer, 0);
    if (ac->cmd_queue) vQueueDelete(ac->cmd_queue);
    if (ac->worker_task) vTaskDelete(ac->worker_task);
    if (ac->metaMutex) vSemaphoreDelete(ac->metaMutex);
    free(ac);
}

/* Prepares the track info timer, the button press queue and the task that
 * sends the presses. */
esp_err_t avrcp_controller_init(avrcp_controller_t *ac)
{
    if (!ac) return ESP_ERR_INVALID_ARG;

    ac->meta_timer = xTimerCreate("meta_tmr", pdMS_TO_TICKS(2000), pdFALSE, NULL, meta_timer_cb);
    ac->cmd_queue = xQueueCreate(AVRCP_CMD_QUEUE_LEN, sizeof(avrcp_cmd_t));
    if (!ac->cmd_queue) return ESP_ERR_NO_MEM;

    /* Priority 5: above the command consoles, below the audio task (10)
     * and the car loop (6), so sending button presses can never hold up
     * the car side. */
    BaseType_t ok = xTaskCreate(avrcp_cmd_worker, "avrcp_cmd", 3072, ac, 5, &ac->worker_task);
    if (ok != pdPASS) return ESP_ERR_NO_MEM;

    return ESP_OK;
}

/* Queues a button press. Waits at most 200 ms if the queue is full, then
 * drops the press. */
void avrcp_controller_send_passthrough(avrcp_controller_t *ac, uint8_t cmd)
{
    if (!ac || !ac->cmd_queue) return;
    avrcp_cmd_t item = { .cmd = cmd };
    if (xQueueSend(ac->cmd_queue, &item, pdMS_TO_TICKS(200)) != pdTRUE) {
        ESP_LOGW(TAG, "AVRCP cmd queue full, dropping cmd 0x%02X", cmd);
    }
}

/* Asks the phone again for the track info. */
void avrcp_controller_request_metadata(avrcp_controller_t *ac)
{
    if (ac) request_metadata_impl(ac);
}

/* Remembers the wanted shuffle setting and sends it now if a phone is
 * connected (otherwise when one connects). */
void avrcp_controller_set_shuffle(avrcp_controller_t *ac, bool on)
{
    if (!ac) return;
    __atomic_store_n(&ac->shuffle_wanted, (int8_t)(on ? 1 : 0), __ATOMIC_RELAXED);
    if (__atomic_load_n(&ac->connected, __ATOMIC_RELAXED)) {
        send_shuffle(ac, on);
    } else {
        ESP_LOGI(TAG, "Shuffle %s: applied when the phone connects", on ? "on" : "off");
    }
}

/* Direct access to the track info (see the warning in the header). */
const orangebus_metadata_t *avrcp_controller_get_metadata(const avrcp_controller_t *ac)
{
    return ac ? &ac->metadata : NULL;
}

/* Copies the track info while holding the lock, so the copy is never half
 * old and half new. Other tasks (such as the car loop) should use this
 * rather than reading the info directly. */
void avrcp_controller_copy_metadata(const avrcp_controller_t *ac, orangebus_metadata_t *out)
{
    if (!ac || !out) return;
    avrcp_controller_t *mut = (avrcp_controller_t *)ac;
    if (mut->metaMutex) xSemaphoreTake(mut->metaMutex, portMAX_DELAY);
    memcpy(out, &ac->metadata, sizeof(*out));
    if (mut->metaMutex) xSemaphoreGive(mut->metaMutex);
}

/* Old way to report play/pause; use avrcp_controller_set_a2dp_sink. */
void avrcp_controller_set_a2dp_state_ref(avrcp_controller_t *ac, orangebus_a2dp_state_t *ref)
{
    if (ac) ac->a2dp_state_ref = ref;
}

/* The preferred way to report play/pause: through the music link's own
 * a2dp_sink_set_state(), which is safe to call from any task. */
void avrcp_controller_set_a2dp_sink(avrcp_controller_t *ac, struct a2dp_sink_t *sink)
{
    if (ac) ac->a2dp_sink = sink;
}

/* Returns what was given to avrcp_controller_set_a2dp_state_ref. */
orangebus_a2dp_state_t *avrcp_controller_get_a2dp_state_ref(avrcp_controller_t *ac)
{
    return ac ? ac->a2dp_state_ref : NULL;
}

/* Connects the remote control to Bluetooth. */
esp_err_t avrcp_controller_register_callbacks(avrcp_controller_t *ac)
{
    if (!ac) return ESP_ERR_INVALID_ARG;
    s_instance = ac;
    esp_avrc_ct_register_callback(avrcp_ct_cb);
    return esp_avrc_ct_init();
}
