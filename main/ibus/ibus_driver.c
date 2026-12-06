/*
 * I-BUS driver: receiving.
 *
 * Bytes from the car arrive one by one over a serial port (9600 baud, even
 * parity). This file collects them into complete messages, checks each one,
 * throws away our own messages coming back to us, and calls the right
 * handler for the rest.
 */

#include "ibus.h"
#include "ibus_private.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "soc/uart_reg.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus_config.h"

#define TAG "IBUS"

/* Smallest possible value of the length byte: destination + command +
 * checksum, i.e. a message with no data. */
#define IBUS_MIN_LEN_FIELD 3
#define IBUS_MAX_LEN_FIELD (ORANGEBUS_IBUS_MAX_PKT - 2)
/* Smallest complete message: source + length + destination + command +
 * checksum. */
#define IBUS_MIN_FRAME_LEN 5
/* Bytes of one message follow each other closely. A pause longer than this
 * means the message was cut off, so we start over with the next byte. */
#define IBUS_RX_INTER_BYTE_TIMEOUT_MS 50
/* Receive errors are written to the log at most this often. */
#define IBUS_RX_REPORT_MS 10000

/* True if the length byte has a possible value. */
static bool ibus_len_field_valid(uint8_t pktLen)
{
    return pktLen >= IBUS_MIN_LEN_FIELD && pktLen <= IBUS_MAX_LEN_FIELD;
}

/* Throws away the first byte received and keeps the rest. Used when the
 * bytes so far do not form a valid message: the real start of a message
 * may be one of the later bytes. */
static void ibus_resync_shift(ibus_t *ibus)
{
    if (ibus->rxLen <= 1) {
        ibus->rxLen = 0;
        return;
    }
    memmove(ibus->rxBuf, ibus->rxBuf + 1, ibus->rxLen - 1);
    ibus->rxLen--;
}

/* Checksum of a message: all bytes combined with XOR. */
uint8_t ibus_crc(const uint8_t *buf, uint8_t len)
{
    uint8_t ck = 0;
    for (uint8_t i = 0; i < len; i++) {
        ck ^= buf[i];
    }
    return ck;
}

/* Calls the handler registered for this type of message, if there is one. */
static void dispatch_event(ibus_t *ibus, orangebus_ibus_event_t event, uint8_t *data, uint8_t len)
{
    if (event < ORANGEBUS_IBUS_EVT_COUNT && ibus->callbacks[event] != NULL) {
        ibus->callbacks[event](data, len);
    }
}

/* Looks at a valid message from another module (source, length,
 * destination, command, data, checksum) and decides which handler gets it. */
static void process_packet(ibus_t *ibus, uint8_t *pkt, uint8_t len)
{
    if (!ibus || !pkt) return;
    if (len < IBUS_MIN_FRAME_LEN || len > ORANGEBUS_IBUS_MAX_PKT) return;
    uint8_t src = pkt[ORANGEBUS_IBUS_PKT_SRC];
    uint8_t dst = pkt[ORANGEBUS_IBUS_PKT_DST];
    uint8_t cmd = pkt[ORANGEBUS_IBUS_PKT_CMD];
    /* The data part, without the checksum at the end. */
    uint8_t dataLen = len - IBUS_MIN_FRAME_LEN;
    uint8_t *data = &pkt[ORANGEBUS_IBUS_PKT_DB1];

    ESP_LOGD(TAG, "RX: SRC=%02X DST=%02X CMD=%02X LEN=%d", src, dst, cmd, dataLen);
    if (src == ORANGEBUS_IBUS_DEV_RAD) {
        ibus->lastRadFrameMs = xTaskGetTickCount() * portTICK_PERIOD_MS;
    }

    if (dst == ORANGEBUS_IBUS_DEV_CDC && cmd == ORANGEBUS_IBUS_CMD_MOD_STATUS_REQ) {
        /* The radio asks "CD changer, are you there?" (68 03 18 01 72).
         * We answer right here, without waiting for the rest of the
         * application, because the radio forgets a changer that answers
         * slowly. */
        ibus_send_module_status(ibus, ORANGEBUS_IBUS_DEV_CDC, src, ORANGEBUS_IBUS_MOD_STATUS_READY);
        dispatch_event(ibus, ORANGEBUS_IBUS_EVT_CDC_PING, data, dataLen);
    } else if (src == ORANGEBUS_IBUS_DEV_RAD && dst == ORANGEBUS_IBUS_DEV_CDC
               && cmd == ORANGEBUS_IBUS_CMD_CDC_REQUEST) {
        /* Any command for the CD changer: status, play, stop, track
         * change... */
        if (dataLen > 0) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_CDC_REQUEST, data, dataLen);
        }
    } else if (src == ORANGEBUS_IBUS_DEV_RAD && dst == ORANGEBUS_IBUS_DEV_TEL
               && cmd == ORANGEBUS_IBUS_CMD_VOL_CTRL) {
        /* Only volume changes the radio sends to the telephone (it does
         * this while it is in phone mode). Volume changes sent to the amplifier are the
         * radio's own music volume; following those as well would lower
         * the music twice and could end up at silence. */
        dispatch_event(ibus, ORANGEBUS_IBUS_EVT_RAD_VOLUME, data, dataLen);
    } else if (src == ORANGEBUS_IBUS_DEV_RAD && dst == ORANGEBUS_IBUS_DEV_GT
               && cmd == ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE && dataLen >= 1
               && data[0] == ORANGEBUS_IBUS_RAD_TITLE_CDC_MIR) {
        /* The MIR radio wrote its own CD text ("CD 7-..") over ours. Our
         * own text uses a different layout byte (0x40), so it never ends up
         * here. */
        dispatch_event(ibus, ORANGEBUS_IBUS_EVT_RAD_CD_TEXT, data, dataLen);
    } else if (src == ORANGEBUS_IBUS_DEV_MFL) {
        if (cmd == ORANGEBUS_IBUS_MFL_CMD_BTN_PRESS) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_MFL_BUTTON, data, dataLen);
        } else if (cmd == ORANGEBUS_IBUS_MFL_CMD_VOL_PRESS) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_MFL_VOLUME, data, dataLen);
        }
    } else if (src == ORANGEBUS_IBUS_DEV_IKE && cmd == ORANGEBUS_IBUS_CMD_IKE_IGN_RESP) {
        dispatch_event(ibus, ORANGEBUS_IBUS_EVT_IGNITION_STATUS, data, dataLen);
    } else if (src == ORANGEBUS_IBUS_DEV_MID) {
        if (cmd == ORANGEBUS_IBUS_MID_BUTTON_PRESS) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_MID_BUTTON_PRESS, data, dataLen);
        } else if (cmd == ORANGEBUS_IBUS_MID_CMD_SET_MODE) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_MID_MODE_CHANGE, data, dataLen);
        }
    } else if (src == ORANGEBUS_IBUS_DEV_BMBT) {
        dispatch_event(ibus, ORANGEBUS_IBUS_EVT_BMBT_BUTTON_PRESS, data, dataLen);
    } else if (src == ORANGEBUS_IBUS_DEV_GT) {
        if (cmd == ORANGEBUS_IBUS_CMD_GT_MENU_SELECT) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_GT_MENU_SELECT, data, dataLen);
        } else if (cmd == ORANGEBUS_IBUS_CMD_GT_CHANGE_UI_REQ) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_GT_CHANGE_UI_REQ, data, dataLen);
        } else if (cmd == ORANGEBUS_IBUS_CMD_GT_SCREEN_MODE_SET && dataLen >= 1) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_GT_SCREEN_MODE, data, dataLen);
        }
    } else if (src == ORANGEBUS_IBUS_DEV_PDC) {
        dispatch_event(ibus, ORANGEBUS_IBUS_EVT_PDC_STATUS, data, dataLen);
    } else if (src == ORANGEBUS_IBUS_DEV_GM) {
        if (cmd == ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_GM_STATUS, data, dataLen);
        } else if (cmd == ORANGEBUS_IBUS_GM_CMD_REMOTE && dataLen >= 1) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_DOOR_LOCK, data, dataLen);
        }
    } else if (src == ORANGEBUS_IBUS_DEV_LCM) {
        if (cmd == ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP) {
            dispatch_event(ibus, ORANGEBUS_IBUS_EVT_LM_STATUS, data, dataLen);
        }
    }
}

/* Creates the driver. Returns NULL if there is not enough memory. */
ibus_t *ibus_create(ibus_config_t *config)
{
    ibus_t *ibus = calloc(1, sizeof(ibus_t));
    if (!ibus) return NULL;
    ibus->config = config;
    portMUX_INITIALIZE(&ibus->txHistLock);
    ibus->txMutex = xSemaphoreCreateMutex();
    if (!ibus->txMutex) {
        free(ibus);
        return NULL;
    }
    return ibus;
}

/* Stops the serial port and frees the driver. */
void ibus_destroy(ibus_t *ibus)
{
    if (ibus) {
        if (ibus->uart_installed) {
            uart_driver_delete(ORANGEBUS_IBUS_UART_NUM);
        }
        ibus->uartQueue = NULL;
        ibus->uart_installed = false;
        if (ibus->txMutex) vSemaphoreDelete(ibus->txMutex);
        free(ibus);
    }
}

/* Sets up the serial port connected to the I-BUS: 9600 baud, 8 data bits,
 * even parity, 1 stop bit. If this fails the rest of the device still runs,
 * just without the car. */
esp_err_t ibus_init(ibus_t *ibus)
{
    if (!ibus) return ESP_ERR_INVALID_ARG;
    /* Start the "time since the last message" clocks now, before anything
     * can fail: the power control measures bus silence from here even if the
     * serial port cannot be used. */
    ibus->lastRxFrameMs = xTaskGetTickCount() * portTICK_PERIOD_MS;
    ibus->lastRadFrameMs = ibus->lastRxFrameMs;

    uart_config_t uart_config = {
        .baud_rate = ORANGEBUS_IBUS_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_EVEN,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t ret = uart_driver_install(ORANGEBUS_IBUS_UART_NUM,
        ORANGEBUS_IBUS_RX_BUF_SIZE, ORANGEBUS_IBUS_TX_BUF_SIZE,
        IBUS_UART_QUEUE_LEN, &ibus->uartQueue, 0);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "UART driver install failed: %s. I-BUS unavailable, continuing...", esp_err_to_name(ret));
        ibus->uart_installed = false;
        ibus->debugMode = false;
        return ESP_OK;
    }

    ret = uart_param_config(ORANGEBUS_IBUS_UART_NUM, &uart_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "UART param config failed: %s", esp_err_to_name(ret));
        uart_driver_delete(ORANGEBUS_IBUS_UART_NUM);
        ibus->uart_installed = false;
        return ESP_OK;
    }

    ret = uart_set_pin(ORANGEBUS_IBUS_UART_NUM,
        ORANGEBUS_IBUS_TX, ORANGEBUS_IBUS_RX,
        UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "UART set pin failed: %s", esp_err_to_name(ret));
        uart_driver_delete(ORANGEBUS_IBUS_UART_NUM);
        ibus->uart_installed = false;
        return ESP_OK;
    }

    gpio_pullup_en((gpio_num_t)ORANGEBUS_IBUS_RX);
    /* Parity and break errors are reported by default, framing errors are
     * not. We want those too: wrong signal levels or an inverted line show
     * up there first. */
    uart_enable_intr_mask(ORANGEBUS_IBUS_UART_NUM, UART_FRM_ERR_INT_ENA_M);

    ibus->uart_installed = true;
    ibus->debugMode = false;
    ESP_LOGI(TAG, "I-BUS UART initialized (9600 8E1, TX=%d, RX=%d, debug=%s)",
        ORANGEBUS_IBUS_TX, ORANGEBUS_IBUS_RX, ibus->debugMode ? "ON" : "OFF");
    return ESP_OK;
}

/* Sets the function to call when a message of the given type arrives. */
void ibus_register_callback(ibus_t *ibus, orangebus_ibus_event_t event, orangebus_ibus_cb_t cb)
{
    if (ibus && event < ORANGEBUS_IBUS_EVT_COUNT) {
        ibus->callbacks[event] = cb;
    }
}

/* Bytes came in faster than we read them and some were lost. What we have
 * collected is incomplete, so start over. Our own messages coming back may
 * have been lost too, so stop waiting for them. */
static void ibus_rx_overflow(ibus_t *ibus)
{
    ibus->rxStats.overflows++;
    ibus->rxLen = 0;
    uart_flush_input(ORANGEBUS_IBUS_UART_NUM);
    xQueueReset(ibus->uartQueue);
    ibus_tx_forget_pending(ibus);
}

/* Handles every waiting serial port event (data arrived, errors) without
 * waiting for new ones. Returns true if new data arrived. When data was lost
 * we start over, so a noisy line can never leave us stuck. */
static bool ibus_drain_events(ibus_t *ibus)
{
    if (!ibus->uartQueue) return false;
    bool dataSeen = false;
    uart_event_t evt;
    while (xQueueReceive(ibus->uartQueue, &evt, 0) == pdTRUE) {
        switch (evt.type) {
        case UART_DATA:
            dataSeen = true;
            break;
        case UART_FIFO_OVF:
        case UART_BUFFER_FULL:
            ibus_rx_overflow(ibus);
            break;
        case UART_PARITY_ERR:
            ibus->rxStats.parityErrs++;
            break;
        case UART_FRAME_ERR:
            ibus->rxStats.framingErrs++;
            break;
        case UART_BREAK:
            ibus->rxStats.breaks++;
            break;
        default:
            break;
        }
    }
    return dataSeen;
}

/* Waits up to timeout_ms for new data from the car. This lets the car loop
 * rest instead of checking over and over, and still wake up right away when
 * something arrives. */
bool ibus_wait_for_data(ibus_t *ibus, uint32_t timeout_ms)
{
    if (!ibus || !ibus->uart_installed || !ibus->uartQueue) {
        vTaskDelay(pdMS_TO_TICKS(timeout_ms));
        return false;
    }
    if (ibus_drain_events(ibus)) return true;
    uart_event_t evt;
    if (xQueueReceive(ibus->uartQueue, &evt, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return false;
    }
    bool dataSeen = (evt.type == UART_DATA);
    if (evt.type == UART_FIFO_OVF || evt.type == UART_BUFFER_FULL) {
        ibus_rx_overflow(ibus);
    } else if (evt.type == UART_PARITY_ERR) {
        ibus->rxStats.parityErrs++;
    } else if (evt.type == UART_FRAME_ERR) {
        ibus->rxStats.framingErrs++;
    } else if (evt.type == UART_BREAK) {
        ibus->rxStats.breaks++;
    }
    if (!dataSeen) dataSeen = ibus_drain_events(ibus);
    return dataSeen;
}

/* Removes the first `count` bytes collected (a finished message) and keeps
 * the rest. */
static void ibus_rx_consume(ibus_t *ibus, uint8_t count)
{
    if (count >= ibus->rxLen) {
        ibus->rxLen = 0;
        return;
    }
    memmove(ibus->rxBuf, ibus->rxBuf + count, ibus->rxLen - count);
    ibus->rxLen -= count;
}

/* A complete, valid message has been collected. If it is one of our own
 * coming back, tick it off; otherwise pass it on to be handled. */
static void ibus_rx_handle_frame(ibus_t *ibus, uint8_t frameLen, uint32_t now)
{
    /* We hear everything on the line, including our own messages. */
    if (ibus_tx_match_echo(ibus, ibus->rxBuf, frameLen)) {
        ibus->rxStats.echoes++;
        return;
    }
    ibus->rxStats.frames++;
    /* Only messages from other modules count as "the car is awake". Our own
     * messages must never keep the board powered. */
    ibus->lastRxFrameMs = now;

    if (!ibus->firstFrameSeen) {
        /* The car is awake (it just woke up, or we started in a running
         * car). */
        ibus->firstFrameSeen = true;
        dispatch_event(ibus, ORANGEBUS_IBUS_EVT_FIRST_FRAME, NULL, 0);
    }
    ibus_sniff(ibus, "RX", ibus->rxBuf, frameLen, false);
    process_packet(ibus, ibus->rxBuf, frameLen);
}

/* Takes as many complete messages as possible out of the bytes collected.
 * If the length or checksum is wrong, the first byte was not really the
 * start of a message: drop it and look again right away, so a good message
 * hiding behind some noise is handled at once. */
static void ibus_rx_parse_buffer(ibus_t *ibus, uint32_t now)
{
    while (ibus->rxLen >= 2) {
        uint8_t lenField = ibus->rxBuf[ORANGEBUS_IBUS_PKT_LEN];
        if (!ibus_len_field_valid(lenField)) {
            ibus->rxStats.badLen++;
            ibus_resync_shift(ibus);
            continue;
        }
        uint8_t frameLen = lenField + 2;
        if (ibus->rxLen < frameLen) return; /* the rest of the message has not arrived yet */

        uint8_t expectedCrc = ibus_crc(ibus->rxBuf, frameLen - 1);
        if (expectedCrc == ibus->rxBuf[frameLen - 1]) {
            ibus_rx_handle_frame(ibus, frameLen, now);
            ibus_rx_consume(ibus, frameLen);
        } else {
            ibus->rxStats.badCrc++;
            ibus_resync_shift(ibus);
        }
    }
}

/* Writes the receive errors since the last report to the log, at most once
 * every IBUS_RX_REPORT_MS. Writes nothing while there are no errors. */
static void ibus_rx_report_errors(ibus_t *ibus, uint32_t now)
{
    if ((now - ibus->rxStatsLogMs) < IBUS_RX_REPORT_MS) return;
    const ibus_rx_stats_t *c = &ibus->rxStats;
    ibus_rx_stats_t *l = &ibus->rxStatsLogged;
    uint32_t parity = c->parityErrs - l->parityErrs;
    uint32_t framing = c->framingErrs - l->framingErrs;
    uint32_t breaks = c->breaks - l->breaks;
    uint32_t badLen = c->badLen - l->badLen;
    uint32_t badCrc = c->badCrc - l->badCrc;
    uint32_t timeouts = c->timeouts - l->timeouts;
    uint32_t overflows = c->overflows - l->overflows;
    if (parity || framing || breaks || badLen || badCrc || timeouts || overflows) {
        ESP_LOGW(TAG, "RX errors in last %lus: parity=%lu framing=%lu break=%lu badLen=%lu "
                 "badCrc=%lu timeout=%lu overflow=%lu (bytes=%lu frames=%lu echoes=%lu)",
                 (unsigned long)((now - ibus->rxStatsLogMs) / 1000),
                 (unsigned long)parity, (unsigned long)framing, (unsigned long)breaks,
                 (unsigned long)badLen, (unsigned long)badCrc, (unsigned long)timeouts,
                 (unsigned long)overflows, (unsigned long)(c->bytes - l->bytes),
                 (unsigned long)(c->frames - l->frames), (unsigned long)(c->echoes - l->echoes));
    }
    *l = *c;
    ibus->rxStatsLogMs = now;
}

/* Reads everything received so far (it does not wait for more;
 * ibus_wait_for_data does the waiting) and handles every complete message.
 * Afterwards it resends any of our messages that did not come back, and
 * reports receive errors. */
void ibus_process(ibus_t *ibus)
{
    if (!ibus) return;
    if (ibus->debugMode) return;
    if (!ibus->uart_installed) return;
    uint32_t drainStartMs = xTaskGetTickCount() * portTICK_PERIOD_MS;
    ibus_drain_events(ibus);
    uint8_t chunk[32];
    int readLen;
    while ((readLen = uart_read_bytes(ORANGEBUS_IBUS_UART_NUM, chunk, sizeof(chunk), 0)) > 0) {
        uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
        ibus->rxStats.bytes += (uint32_t)readLen;
        /* There was a long pause since the last byte, so what we had
         * collected is a cut-off message. Start over with the new bytes. */
        if (ibus->rxLen > 0 && (now - ibus->rxLastByte) > IBUS_RX_INTER_BYTE_TIMEOUT_MS) {
            ibus->rxStats.timeouts++;
            ibus->rxLen = 0;
        }
        ibus->rxLastByte = now;
        for (int i = 0; i < readLen; i++) {
            if (ibus->rxLen >= ORANGEBUS_IBUS_MAX_PKT) {
                ibus_resync_shift(ibus);
            }
            ibus->rxBuf[ibus->rxLen++] = chunk[i];
            ibus_rx_parse_buffer(ibus, now);
        }
    }
    ibus_tx_check_echoes(ibus, drainStartMs);
    ibus_rx_report_errors(ibus, drainStartMs);
}

/* For testing: handles a made-up message exactly as if another module had
 * sent it. Must be called from the car loop, because the handlers expect to
 * run only there. The message itself is not sent; only the replies the
 * handlers would normally send go out. It also does not count as "the car is
 * awake", so it cannot keep the board powered. */
void ibus_inject_packet(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t dataLen)
{
    if (!ibus || dataLen > ORANGEBUS_IBUS_MAX_PKT - IBUS_MIN_FRAME_LEN) return;
    uint8_t pkt[ORANGEBUS_IBUS_MAX_PKT];
    uint8_t len = dataLen + IBUS_MIN_FRAME_LEN;
    pkt[ORANGEBUS_IBUS_PKT_SRC] = src;
    pkt[ORANGEBUS_IBUS_PKT_LEN] = len - 2;
    pkt[ORANGEBUS_IBUS_PKT_DST] = dst;
    pkt[ORANGEBUS_IBUS_PKT_CMD] = cmd;
    if (dataLen > 0) memcpy(&pkt[ORANGEBUS_IBUS_PKT_DB1], data, dataLen);
    pkt[len - 1] = ibus_crc(pkt, len - 1);
    ibus_sniff(ibus, "INJ", pkt, len, true);
    process_packet(ibus, pkt, len);
}

uint32_t ibus_get_last_rx_ms(const ibus_t *ibus)
{
    return ibus ? ibus->lastRxFrameMs : 0;
}

uint32_t ibus_get_last_rad_ms(const ibus_t *ibus)
{
    return ibus ? ibus->lastRadFrameMs : 0;
}

uint32_t ibus_get_last_rx_byte_ms(const ibus_t *ibus)
{
    return ibus ? ibus->rxLastByte : 0;
}

bool ibus_get_rx_stats(const ibus_t *ibus, ibus_rx_stats_t *out)
{
    if (!ibus || !out) return false;
    *out = ibus->rxStats;
    return ibus->uart_installed;
}

int ibus_get_rx_pin_level(void)
{
    return gpio_get_level((gpio_num_t)ORANGEBUS_IBUS_RX);
}

bool ibus_is_debug_mode(const ibus_t *ibus)
{
    return ibus ? ibus->debugMode : false;
}

void ibus_set_debug_mode(ibus_t *ibus, bool enabled)
{
    if (!ibus) return;
    ibus->debugMode = enabled;
    ESP_LOGI(TAG, "Debug mode: %s (runtime only, not persisted)", enabled ? "ON" : "OFF");
}
