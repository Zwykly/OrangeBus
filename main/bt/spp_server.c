/*
 * Bluetooth debug link (SPP): the connection itself.
 *
 * Accepts a connection from the phone debug app, collects the text it sends
 * into lines and hands each line to spp_commands.c, and sends replies and
 * log lines back. Receiving and sending each run in their own background
 * task, so a slow phone never holds up the rest of the device.
 */

#include "spp_server.h"
#include "spp_private.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_spp_api.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define TAG "SPP"
#define SPP_SERVER_NAME "BMW_OrangeBus_SPP"   /* the name phones see for this service */

/* The one debug link. A global because Bluetooth calls us without passing
 * any pointer of ours. */
static spp_server_t *s_instance = NULL;

/* Puts text into the send buffer; spp_tx_task sends it. */
static esp_err_t spp_tx_push(spp_server_t *spp, const char *msg, TickType_t wait)
{
    if (!spp || !msg || !spp->txBuf) return ESP_ERR_INVALID_ARG;
    if (!spp->connected) return ESP_ERR_INVALID_STATE;
    size_t len = strlen(msg);
    if (len == 0) return ESP_OK;
    if (len > SPP_TX_BUF_SIZE / 2) len = SPP_TX_BUF_SIZE / 2;
    return (xRingbufferSend(spp->txBuf, msg, len, wait) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

/* Queues a reply; logs a warning if it did not fit. */
void spp_send_response(spp_server_t *spp, const char *msg)
{
    if (spp_tx_push(spp, msg, pdMS_TO_TICKS(SPP_REPLY_WAIT_MS)) == ESP_ERR_TIMEOUT) {
        ESP_LOGW(TAG, "SPP reply dropped: TX buffer full");
    }
}

/* Background task that sends the buffered text - the only place that
 * actually sends. It sends one piece at a time and waits for Bluetooth to
 * confirm it (or to say the busy link is free again) before the next.
 * Text queued while no app is connected is thrown away. */
static void spp_tx_task(void *arg)
{
    spp_server_t *spp = (spp_server_t *)arg;
    while (1) {
        size_t len = 0;
        uint8_t *data = xRingbufferReceiveUpTo(spp->txBuf, &len, portMAX_DELAY, SPP_TX_CHUNK);
        if (!data) continue;
        uint32_t handle = spp->handle;
        if (spp->connected && handle != 0) {
            xSemaphoreTake(spp->txDone, 0);     /* clear an old confirmation left over from before */
            if (esp_spp_write(handle, (int)len, data) == ESP_OK
                && xSemaphoreTake(spp->txDone, pdMS_TO_TICKS(SPP_TX_CONFIRM_MS)) != pdTRUE) {
                ESP_LOGW(TAG, "SPP write not confirmed in %d ms", SPP_TX_CONFIRM_MS);
            }
        }
        vRingbufferReturnItem(spp->txBuf, data);
        spp_log_report_drops(spp);
    }
}

/* Takes the first complete line (ending in CR and/or LF) out of the
 * received text. The caller must hold bufMutex. If the buffer is full and
 * still has no line end, that line can never finish, so it is thrown away
 * instead of blocking every later command. */
static bool spp_take_line(spp_server_t *spp, char *line, size_t lineSize)
{
    int end = -1;
    for (int i = 0; i < spp->cmd_len; i++) {
        if (spp->cmd_buf[i] == '\r' || spp->cmd_buf[i] == '\n') {
            end = i;
            break;
        }
    }
    if (end < 0) {
        if (spp->cmd_len >= SPP_MAX_CMD - 1) {
            ESP_LOGW(TAG, "SPP line too long, discarded");
            spp->cmd_len = 0;
        }
        return false;
    }
    size_t copy = ((size_t)end < lineSize - 1) ? (size_t)end : lineSize - 1;
    memcpy(line, spp->cmd_buf, copy);
    line[copy] = '\0';
    int skip = end + 1;
    while (skip < spp->cmd_len && (spp->cmd_buf[skip] == '\r' || spp->cmd_buf[skip] == '\n')) {
        skip++;
    }
    memmove(spp->cmd_buf, spp->cmd_buf + skip, spp->cmd_len - skip);
    spp->cmd_len -= skip;
    return true;
}

/* Background task that handles received commands. It sleeps until new data
 * arrives (or 100 ms pass), then handles every complete line. */
static void spp_cmd_task(void *arg)
{
    spp_server_t *spp = (spp_server_t *)arg;
    char line[SPP_MAX_CMD];
    while (1) {
        if (spp->dataReady) {
            xSemaphoreTake(spp->dataReady, pdMS_TO_TICKS(100));
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        /* The lock is held only while a line is taken out, not while the
         * command runs. Bluetooth never waits for the lock (it drops data
         * instead), so holding it during a slow command - an I-BUS message
         * or a flash write - would lose the next lines. */
        while (1) {
            if (spp->bufMutex) xSemaphoreTake(spp->bufMutex, portMAX_DELAY);
            bool got = spp_take_line(spp, line, sizeof(line));
            if (spp->bufMutex) xSemaphoreGive(spp->bufMutex);
            if (!got) break;
            if (line[0]) spp_process_line(spp, line);
        }
    }
}

/* Called by Bluetooth for debug link events: started, app connected or
 * disconnected, data sent or received, link busy or free. */
static void spp_callback(esp_spp_cb_event_t event, esp_spp_cb_param_t *param)
{
    spp_server_t *spp = s_instance;
    if (!spp) return;

    switch (event) {
    case ESP_SPP_INIT_EVT:
        ESP_LOGI(TAG, "SPP init, starting server...");
        esp_spp_start_srv(ESP_SPP_SEC_AUTHENTICATE, ESP_SPP_ROLE_MASTER,
                          0, SPP_SERVER_NAME);
        break;

    case ESP_SPP_START_EVT:
        ESP_LOGI(TAG, "SPP server started, listening...");
        break;

    case ESP_SPP_SRV_OPEN_EVT:
        spp->handle = param->srv_open.handle;
        spp->connected = true;
        if (spp->txDone) xSemaphoreGive(spp->txDone);
        ESP_LOGI(TAG, "SPP client connected (handle %lu)", spp->handle);
        break;

    case ESP_SPP_CLOSE_EVT:
        spp->connected = false;
        spp->handle = 0;
        /* Switch the log copy off, so the next app to connect (often the
         * equalizer app) is not flooded with log lines. */
        spp->logMirror = false;
        if (spp->txDone) xSemaphoreGive(spp->txDone);
        ESP_LOGI(TAG, "SPP client disconnected");
        break;

    case ESP_SPP_WRITE_EVT:
        /* If the link was busy, the "free again" event below signals
         * instead. */
        if (!param->write.cong || param->write.status != ESP_SPP_SUCCESS) {
            xSemaphoreGive(spp->txDone);
        }
        break;

    case ESP_SPP_CONG_EVT:
        if (!param->cong.cong) xSemaphoreGive(spp->txDone);
        break;

    case ESP_SPP_DATA_IND_EVT:
        if (param->data_ind.len > 0) {
            /* We are in Bluetooth's own task and must never wait here. If
             * the command task holds the lock (only ever for a moment), the
             * data is dropped. */
            bool taken = spp->bufMutex
                ? (xSemaphoreTake(spp->bufMutex, 0) == pdTRUE)
                : true;
            if (taken) {
                int space = SPP_MAX_CMD - 1 - spp->cmd_len;
                int copy = (param->data_ind.len < space) ? param->data_ind.len : space;
                if (copy > 0) {
                    memcpy(spp->cmd_buf + spp->cmd_len, param->data_ind.data, copy);
                    spp->cmd_len += copy;
                }
                if (spp->bufMutex) xSemaphoreGive(spp->bufMutex);
            } else {
                ESP_LOGW(TAG, "SPP data dropped: cmd buffer busy");
            }
            if (spp->dataReady) xSemaphoreGive(spp->dataReady);
        }
        break;

    default:
        break;
    }
}

/* Creates the debug link with everything its commands need. Returns NULL if
 * there is not enough memory. */
spp_server_t *spp_server_create(eq_processor_t *eq, ibus_t *ibus, cdc_t *cdc, tel_t *tel, ibus_config_t *config, comfort_t *comfort, avrcp_controller_t *avrcp, volatile bool *uiModeChanged)
{
    spp_server_t *spp = calloc(1, sizeof(spp_server_t));
    if (!spp) return NULL;
    spp->eq = eq;
    spp->ibus = ibus;
    spp->cdc = cdc;
    spp->tel = tel;
    spp->config = config;
    spp->comfort = comfort;
    spp->avrcp = avrcp;
    spp->uiModeChanged = uiModeChanged;
    spp->dataReady = xSemaphoreCreateBinary();
    spp->bufMutex = xSemaphoreCreateMutex();
    spp->txDone = xSemaphoreCreateBinary();
    spp->txBuf = xRingbufferCreate(SPP_TX_BUF_SIZE, RINGBUF_TYPE_BYTEBUF);
    if (!spp->dataReady || !spp->bufMutex || !spp->txDone || !spp->txBuf) {
        spp_server_destroy(spp);
        return NULL;
    }
    return spp;
}

void spp_server_destroy(spp_server_t *spp)
{
    if (!spp) return;
    if (s_instance == spp) s_instance = NULL;
    if (spp->dataReady) vSemaphoreDelete(spp->dataReady);
    if (spp->bufMutex) vSemaphoreDelete(spp->bufMutex);
    if (spp->txDone) vSemaphoreDelete(spp->txDone);
    if (spp->txBuf) vRingbufferDelete(spp->txBuf);
    free(spp);
}

void spp_server_set_eq_state(spp_server_t *spp, eq_state_t *eqState)
{
    if (spp) spp->eqState = eqState;
}

void spp_server_set_hfp(spp_server_t *spp, hfp_client_t *hfp)
{
    if (spp) spp->hfp = hfp;
}

void spp_server_set_debug_handler(spp_server_t *spp, spp_debug_handler_t handler, void *ctx)
{
    if (!spp) return;
    spp->debugCtx = ctx;
    spp->debugHandler = handler;
}

/* Registers with Bluetooth and starts the receive and send tasks. */
esp_err_t spp_server_init(spp_server_t *spp)
{
    if (!spp) return ESP_ERR_INVALID_ARG;
    s_instance = spp;

    esp_err_t ret = esp_spp_register_callback(spp_callback);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPP register callback failed: %s", esp_err_to_name(ret));
        return ret;
    }

    esp_spp_cfg_t spp_cfg = BT_SPP_DEFAULT_CONFIG();
    spp_cfg.mode = ESP_SPP_MODE_CB;
    ret = esp_spp_enhanced_init(&spp_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPP init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Lower priority than the car loop, so handling many commands never
     * makes us answer the radio late. */
    xTaskCreate(spp_cmd_task, "spp_cmd", 4096, spp, 4, NULL);
    /* Lowest priority of the three: sending log lines must never compete
     * with car work. */
    if (xTaskCreate(spp_tx_task, "spp_tx", 3072, spp, 3, &spp->txTask) != pdPASS) {
        ESP_LOGE(TAG, "spp_tx task create failed");
        return ESP_ERR_NO_MEM;
    }
    spp_log_install(spp);
    ESP_LOGI(TAG, "SPP server initialized");
    return ESP_OK;
}

/* True while the debug app is connected. */
bool spp_server_is_connected(const spp_server_t *spp)
{
    return spp ? spp->connected : false;
}

/* Queues text for the debug app. */
esp_err_t spp_server_send(spp_server_t *spp, const char *msg)
{
    return spp_tx_push(spp, msg, pdMS_TO_TICKS(SPP_REPLY_WAIT_MS));
}
