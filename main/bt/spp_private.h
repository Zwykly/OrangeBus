#ifndef SPP_PRIVATE_H
#define SPP_PRIVATE_H

#include "spp_server.h"
#include "eq_state.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/ringbuf.h"

#define SPP_MAX_CMD 256

/* Everything sent to the client (command replies and mirrored log lines) goes
 * through one byte ring drained by spp_tx_task, because esp_spp_write() may
 * only be called again after the previous ESP_SPP_WRITE_EVT (and, when that
 * reported congestion, after ESP_SPP_CONG_EVT clears it). */
#define SPP_TX_BUF_SIZE 4096
#define SPP_TX_CHUNK 512            /* below the 990 byte SPP MTU */
#define SPP_TX_CONFIRM_MS 2000      /* give up waiting for WRITE/CONG_EVT */
#define SPP_REPLY_WAIT_MS 100       /* replies wait this long for ring space */

/* Definicja struktury spp_server_t - wspoldzielona miedzy transportem a komendami */
struct spp_server_t {
    volatile bool connected;
    volatile uint32_t handle;
    eq_processor_t *eq;
    eq_state_t *eqState;            /* set via spp_server_set_eq_state() */
    hfp_client_t *hfp;              /* set via spp_server_set_hfp() */
    ibus_t *ibus;
    cdc_t *cdc;
    tel_t *tel;
    ibus_config_t *config;
    comfort_t *comfort;
    avrcp_controller_t *avrcp;
    volatile bool *uiModeChanged;
    SemaphoreHandle_t dataReady;
    SemaphoreHandle_t bufMutex;
    char cmd_buf[SPP_MAX_CMD];
    int cmd_len;

    /* TX path */
    RingbufHandle_t txBuf;
    SemaphoreHandle_t txDone;       /* given by WRITE_EVT / CONG_EVT (uncongested) */
    TaskHandle_t txTask;

    /* Log mirror (LOG:ON) - runtime only, switched off on disconnect */
    volatile bool logMirror;
    uint32_t logDropped;            /* atomic: lines lost to a full ring */

    /* DEBUG:* commands are handed to the application (see app_debug.c) */
    spp_debug_handler_t debugHandler;
    void *debugCtx;
};

/* Queues text for the connected client - implementacja w spp_server.c.
 * Waits up to SPP_REPLY_WAIT_MS for ring space, silently drops when no client. */
void spp_send_response(spp_server_t *spp, const char *msg);

/* Przetwarza pojedyncza linie komendy - implementacja w spp_commands.c */
void spp_process_line(spp_server_t *spp, const char *line);

/* Log mirror - implementacja w spp_log.c */
void spp_log_install(spp_server_t *spp);
/* Called by spp_tx_task: queues a "N lines dropped" note once there is room. */
void spp_log_report_drops(spp_server_t *spp);

#endif
