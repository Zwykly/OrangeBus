/*
 * Internal parts of the Bluetooth debug link (SPP), shared only by the
 * spp_*.c files.
 */

#ifndef SPP_PRIVATE_H
#define SPP_PRIVATE_H

#include "spp_server.h"
#include "eq_state.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/ringbuf.h"

#define SPP_MAX_CMD 256   /* longest command line accepted */

/* Everything sent to the debug app (command replies and copied log lines)
 * goes into one send buffer, which spp_tx_task empties. This is needed
 * because Bluetooth only accepts the next piece of data after it has
 * confirmed the previous one (and, if the link was busy, after it says the
 * link is free again). */
#define SPP_TX_BUF_SIZE 4096
#define SPP_TX_CHUNK 512            /* send at most this much at once (the link's limit is 990 bytes) */
#define SPP_TX_CONFIRM_MS 2000      /* stop waiting for Bluetooth's confirmation after this long */
#define SPP_REPLY_WAIT_MS 100       /* a reply waits at most this long for space in the send buffer */

/* Everything the debug link keeps track of. */
struct spp_server_t {
    volatile bool connected;        /* the debug app is connected */
    volatile uint32_t handle;       /* Bluetooth's number for the connection */
    eq_processor_t *eq;
    eq_state_t *eqState;            /* set via spp_server_set_eq_state() */
    hfp_client_t *hfp;              /* set via spp_server_set_hfp() */
    ibus_t *ibus;
    cdc_t *cdc;
    tel_t *tel;
    ibus_config_t *config;
    comfort_t *comfort;
    avrcp_controller_t *avrcp;
    volatile bool *uiModeChanged;   /* set when the display setting changes */
    SemaphoreHandle_t dataReady;    /* signals the command task that new data arrived */
    SemaphoreHandle_t bufMutex;     /* lets only one task at a time touch cmd_buf */
    char cmd_buf[SPP_MAX_CMD];      /* received text not yet handled */
    int cmd_len;

    /* Sending */
    RingbufHandle_t txBuf;          /* text waiting to be sent */
    SemaphoreHandle_t txDone;       /* signalled when Bluetooth confirms a piece was sent */
    TaskHandle_t txTask;

    /* Copying the log to the app (LOG:ON). Not saved; switched off when the
     * app disconnects. */
    volatile bool logMirror;
    uint32_t logDropped;            /* log lines lost because the send buffer was full */

    /* "DEBUG:..." commands are passed on to the application (see
     * app_debug.c) */
    spp_debug_handler_t debugHandler;
    void *debugCtx;
};

/* Queues text for the debug app (in spp_server.c). Waits at most
 * SPP_REPLY_WAIT_MS for space; does nothing if no app is connected. */
void spp_send_response(spp_server_t *spp, const char *msg);

/* Handles one command line (in spp_commands.c). */
void spp_process_line(spp_server_t *spp, const char *line);

/* Starts copying the log to the app when LOG:ON is set (in spp_log.c). */
void spp_log_install(spp_server_t *spp);
/* Called by spp_tx_task: once there is room again, tells the app how many
 * log lines were lost. */
void spp_log_report_drops(spp_server_t *spp);

#endif
