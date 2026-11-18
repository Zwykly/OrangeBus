#ifndef IBUS_PRIVATE_H
#define IBUS_PRIVATE_H

#include "ibus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define IBUS_UART_QUEUE_LEN 20

/* Frames we sent whose echo has not been seen yet. ibus_task may send a burst
 * (the BMBT dashboard is ~7 frames) before it reads the echoes back, so one
 * "last TX" slot is not enough. */
#define IBUS_TX_HISTORY 8

typedef struct {
    uint8_t buf[ORANGEBUS_IBUS_MAX_PKT];
    uint8_t len;
    bool pending;       /* echo not seen yet */
    bool isRetry;       /* already the one retransmission: never resent again */
    uint32_t doneMs;    /* TX finished (0 = still being written) */
} ibus_tx_rec_t;

/* Definicja struktury ibus_t - wspoldzielona miedzy modulami implementacji */
struct ibus_t {
    uint8_t rxBuf[ORANGEBUS_IBUS_MAX_PKT];
    uint8_t rxLen;
    uint32_t rxLastByte;
    orangebus_ibus_cb_t callbacks[ORANGEBUS_IBUS_EVT_COUNT];
    SemaphoreHandle_t txMutex;
    /* Written by any sending task, matched by ibus_task: guarded by txHistLock. */
    ibus_tx_rec_t txHist[IBUS_TX_HISTORY];
    uint8_t txHistNext;
    portMUX_TYPE txHistLock;
    QueueHandle_t uartQueue;
    bool debugMode;
    bool uart_installed;
    bool firstFrameSeen;   /* set on the first valid foreign frame since boot */
    uint32_t lastRxFrameMs; /* last valid, non-echo frame from another module */
    uint32_t lastRadFrameMs; /* last frame from the radio (injected ones too) */
    /* Written by ibus_task only; 32-bit reads elsewhere are atomic on ESP32. */
    ibus_rx_stats_t rxStats;
    ibus_rx_stats_t rxStatsLogged; /* snapshot at the last error report */
    uint32_t rxStatsLogMs;
    ibus_config_t *config;
};

/* Wysyla surowy bufor na UART lub loguje w trybie debug - implementacja w ibus_protocol.c */
void ibus_send_raw(ibus_t *ibus, const uint8_t *buf, uint8_t len);

/* Our own frame echoed back by the transceiver: matched against txHist. */
bool ibus_tx_match_echo(ibus_t *ibus, const uint8_t *frame, uint8_t len);
/* RX data was lost (FIFO/buffer overflow): echoes can no longer be checked. */
void ibus_tx_forget_pending(ibus_t *ibus);
/* Called from ibus_task after RX was drained at drainStartMs: settles records
 * whose echo must have arrived by now and resends those frames once. */
void ibus_tx_check_echoes(ibus_t *ibus, uint32_t drainStartMs);

/* Opisowe nazwy urzadzen i komend dla logow debug - implementacja w ibus_debug.c */
const char *ibus_describe_src(uint8_t src);
const char *ibus_describe_dst(uint8_t dst);
const char *ibus_describe_cmd(uint8_t src, uint8_t dst, uint8_t cmd);
const char *ibus_device_name(uint8_t addr);

/* CDC bus sniffer - implementacja w ibus_sniff.c. Logs a CDC-relevant frame
 * when the "ibus_sniff" config key is set; force logs any frame regardless.
 * dir: "RX", "TX", "TX*" (resend) or "INJ" (simulated). */
void ibus_sniff(ibus_t *ibus, const char *dir, const uint8_t *frame, uint8_t len, bool force);

#endif
