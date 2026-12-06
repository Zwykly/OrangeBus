/*
 * Internal parts of the I-BUS driver, shared only by the files in this
 * folder.
 */

#ifndef IBUS_PRIVATE_H
#define IBUS_PRIVATE_H

#include "ibus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define IBUS_UART_QUEUE_LEN 20   /* how many serial port events can wait to be handled */

/* Every message we send should come back to us, because we hear everything
 * on the line, including ourselves. If it does not come back unchanged,
 * another module probably talked at the same time and the message got
 * damaged, so we send it once more. We may send several messages in a row
 * (the navigation screen update is about 7) before we read the echoes, so we
 * remember the last few. */
#define IBUS_TX_HISTORY 8

/* One sent message we are still waiting to hear back. */
typedef struct {
    uint8_t buf[ORANGEBUS_IBUS_MAX_PKT];
    uint8_t len;
    bool pending;       /* not heard back yet */
    bool isRetry;       /* this is already the second try; it is never sent a third time */
    uint32_t doneMs;    /* when sending finished (0 = still sending) */
} ibus_tx_rec_t;

/* Everything the I-BUS driver keeps track of. */
struct ibus_t {
    uint8_t rxBuf[ORANGEBUS_IBUS_MAX_PKT];   /* the message being received */
    uint8_t rxLen;                           /* bytes of it received so far */
    uint32_t rxLastByte;                     /* when its last byte arrived, in ms */
    orangebus_ibus_cb_t callbacks[ORANGEBUS_IBUS_EVT_COUNT];   /* who to call for each message type */
    SemaphoreHandle_t txMutex;               /* lets only one task send at a time */
    /* Sent messages waiting to be heard back. Any task may add to this list,
     * the car loop checks it, so it is protected by txHistLock. */
    ibus_tx_rec_t txHist[IBUS_TX_HISTORY];
    uint8_t txHistNext;                      /* slot to use for the next message */
    portMUX_TYPE txHistLock;
    QueueHandle_t uartQueue;                 /* events from the serial port (data arrived, errors) */
    bool debugMode;                          /* see ibus_set_debug_mode */
    bool uart_installed;                     /* the serial port was set up successfully */
    bool firstFrameSeen;                     /* a valid message from another module has arrived since start-up */
    uint32_t lastRxFrameMs;                  /* when the last valid message from another module arrived */
    uint32_t lastRadFrameMs;                 /* when the last message from the radio arrived (test messages too) */
    /* Changed only by the car loop. Other tasks may read it: reading one
     * 32-bit number is always safe on the ESP32. */
    ibus_rx_stats_t rxStats;
    ibus_rx_stats_t rxStatsLogged;           /* the counters as they were at the last error report */
    uint32_t rxStatsLogMs;                   /* when the last error report was written */
    ibus_config_t *config;                   /* user settings */
};

/* Sends a finished message (checksum included) on the bus, or only logs it
 * in debug mode. In ibus_protocol.c. */
void ibus_send_raw(ibus_t *ibus, const uint8_t *buf, uint8_t len);

/* Checks whether a received message is one of our own coming back. Returns
 * true (and ticks it off the list) if it is. */
bool ibus_tx_match_echo(ibus_t *ibus, const uint8_t *frame, uint8_t len);
/* Received data was lost, so we can no longer tell whether our messages came
 * back. Forget the waiting list instead of resending by mistake. */
void ibus_tx_forget_pending(ibus_t *ibus);
/* Called by the car loop after it has read everything received up to
 * drainStartMs. Any message that should have come back by then but did not
 * is sent once more. */
void ibus_tx_check_echoes(ibus_t *ibus, uint32_t drainStartMs);

/* Readable names of modules and commands, used in the logs. In
 * ibus_debug.c. */
const char *ibus_describe_src(uint8_t src);
const char *ibus_describe_dst(uint8_t dst);
const char *ibus_describe_cmd(uint8_t src, uint8_t dst, uint8_t cmd);
const char *ibus_device_name(uint8_t addr);

/* Bus logger, in ibus_sniff.c. When the "ibus_sniff" setting is on, it
 * writes a readable line to the log for every message that matters to the
 * CD changer or audio; with force set it logs the message no matter what.
 * dir says where the message came from: "RX" received, "TX" sent, "TX*" sent
 * again, "INJ" made up for testing. */
void ibus_sniff(ibus_t *ibus, const char *dir, const uint8_t *frame, uint8_t len, bool force);

#endif
