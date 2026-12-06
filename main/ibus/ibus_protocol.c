/*
 * I-BUS driver: sending.
 *
 * Builds outgoing messages, waits for a quiet moment on the line before
 * sending, and checks that each message comes back to us unchanged (if it
 * does not, it was probably damaged and is sent once more).
 *
 * The layouts of the ready-made messages below (CD changer status, ignition request) 
 * follow BlueBus by Ted Salmon (https://github.com/tedsalmon/BlueBus), 
 * firmware/application/lib/ibus.c (IBusCommandCDCStatus, IBusCommandIKEGetIgnitionStatus).
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

#include "ibus.h"
#include "ibus_private.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define TAG "IBUS"

/* Before sending we wait until the line has been quiet for this long, so we
 * don't talk over another module. Our clock counts in 10 ms steps, so 10 ms
 * is the shortest wait we can measure. */
#define IBUS_TX_IDLE_MS 10
#define IBUS_TX_DEFER_RETRIES 5   /* give up waiting for quiet after this many 10 ms waits */
/* After a message is sent, allow this long for it to come back to us before
 * deciding it got lost. */
#define IBUS_ECHO_SETTLE_MS 50
/* Sent messages older than this are forgotten without checking (for example
 * when debug mode was on and nothing was read). */
#define IBUS_ECHO_STALE_MS 1000

/* Time since start-up in milliseconds. */
static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Adds a message to the "waiting to come back" list BEFORE it is sent, so
 * the car loop recognises it even if it hears it back before the sender has
 * finished. */
static ibus_tx_rec_t *tx_record_start(ibus_t *ibus, const uint8_t *buf, uint8_t len, bool isRetry)
{
    taskENTER_CRITICAL(&ibus->txHistLock);
    ibus_tx_rec_t *rec = &ibus->txHist[ibus->txHistNext];
    ibus->txHistNext = (ibus->txHistNext + 1) % IBUS_TX_HISTORY;
    memcpy(rec->buf, buf, len);
    rec->len = len;
    rec->doneMs = 0;
    rec->pending = true;
    rec->isRetry = isRetry;
    taskEXIT_CRITICAL(&ibus->txHistLock);
    return rec;
}

/* Notes the time when the message finished sending. */
static void tx_record_done(ibus_t *ibus, ibus_tx_rec_t *rec)
{
    uint32_t t = now_ms();
    taskENTER_CRITICAL(&ibus->txHistLock);
    rec->doneMs = t ? t : 1;
    taskEXIT_CRITICAL(&ibus->txHistLock);
}

/* Ticks a message off the waiting list if it matches one we sent. */
bool ibus_tx_match_echo(ibus_t *ibus, const uint8_t *frame, uint8_t len)
{
    bool match = false;
    taskENTER_CRITICAL(&ibus->txHistLock);
    for (int i = 0; i < IBUS_TX_HISTORY && !match; i++) {
        ibus_tx_rec_t *rec = &ibus->txHist[i];
        if (rec->pending && rec->len == len && memcmp(rec->buf, frame, len) == 0) {
            rec->pending = false;
            match = true;
        }
    }
    taskEXIT_CRITICAL(&ibus->txHistLock);
    return match;
}

/* Stops waiting for every message that has finished sending. */
void ibus_tx_forget_pending(ibus_t *ibus)
{
    taskENTER_CRITICAL(&ibus->txHistLock);
    for (int i = 0; i < IBUS_TX_HISTORY; i++) {
        if (ibus->txHist[i].doneMs != 0) ibus->txHist[i].pending = false;
    }
    taskEXIT_CRITICAL(&ibus->txHistLock);
}

static void send_raw_impl(ibus_t *ibus, const uint8_t *buf, uint8_t len, bool isRetry);

/* Everything received up to drainStartMs has been read. A message that
 * finished sending at least IBUS_ECHO_SETTLE_MS before that and still has
 * not come back was lost. Usually another module talked at the same time
 * and both messages were damaged (our line driver chip, the ATA663254,
 * cannot detect this while sending, unlike the TH3122 chip BlueBus uses).
 * It can also mean the line driver is off or missing. Each lost message is
 * sent once more, but never a third time, so a missing line driver cannot
 * cause endless resending. */
void ibus_tx_check_echoes(ibus_t *ibus, uint32_t drainStartMs)
{
    uint8_t resend[IBUS_TX_HISTORY][ORANGEBUS_IBUS_MAX_PKT];
    uint8_t resendLen[IBUS_TX_HISTORY];
    int count = 0;
    uint32_t lost = 0;
    taskENTER_CRITICAL(&ibus->txHistLock);
    for (int i = 0; i < IBUS_TX_HISTORY; i++) {
        ibus_tx_rec_t *rec = &ibus->txHist[i];
        if (!rec->pending || rec->doneMs == 0) continue;
        int32_t age = (int32_t)(drainStartMs - rec->doneMs);
        if (age < IBUS_ECHO_SETTLE_MS) continue;
        rec->pending = false;
        if (age >= IBUS_ECHO_STALE_MS) continue;
        if (rec->isRetry) {
            lost++;
        } else {
            memcpy(resend[count], rec->buf, rec->len);
            resendLen[count] = rec->len;
            count++;
        }
    }
    taskEXIT_CRITICAL(&ibus->txHistLock);
    if (count == 0 && lost == 0) return;

    /* Logged at most every 10 s: on the bench without a line driver, every
     * message ends up here. */
    static uint32_t lastLogMs = 0;
    static bool logged = false;
    uint32_t t = now_ms();
    if (!logged || (t - lastLogMs) >= 10000) {
        ESP_LOGW(TAG, "No echo for %d frame(s) (collision?), resending once; %lu lost after retry",
                 count, (unsigned long)lost);
        lastLogMs = t;
        logged = true;
    }
    for (int i = 0; i < count; i++) {
        send_raw_impl(ibus, resend[i], resendLen[i], true);
    }
}

/* Sends a finished message. In debug mode it is only written to the log,
 * with a readable description. Only one task can send at a time, so
 * messages from the car loop, the debug app and the console never get mixed
 * together. */
void ibus_send_raw(ibus_t *ibus, const uint8_t *buf, uint8_t len)
{
    send_raw_impl(ibus, buf, len, false);
}

/* Does the actual sending. isRetry marks the second (and last) try. */
static void send_raw_impl(ibus_t *ibus, const uint8_t *buf, uint8_t len, bool isRetry)
{
    if (!ibus || !buf || len == 0 || len > ORANGEBUS_IBUS_MAX_PKT) return;
    if (ibus->debugMode) {
        char hex[ORANGEBUS_IBUS_MAX_PKT * 3 + 1];
        int pos = 0;
        for (uint8_t i = 0; i < len; i++) {
            pos += snprintf(hex + pos, sizeof(hex) - pos, "%02X ", buf[i]);
        }
        if (len >= 4) {
            ESP_LOGI(TAG, "[DBG-TX] %s| %s->%s %s", hex,
                     ibus_describe_src(buf[0]), ibus_describe_dst(buf[2]), ibus_describe_cmd(buf[0], buf[2], buf[3]));
        } else {
            ESP_LOGI(TAG, "[DBG-TX] %s", hex);
        }
        return;
    }
    if (!ibus->uart_installed) return;
    if (ibus->txMutex) xSemaphoreTake(ibus->txMutex, portMAX_DELAY);
    /* Listen before talking: if a byte arrived very recently, another module
     * is sending, so wait a little. We only wait a limited number of times,
     * so a line that never goes quiet cannot block us forever. */
    for (int i = 0; i < IBUS_TX_DEFER_RETRIES; i++) {
        if ((now_ms() - ibus->rxLastByte) >= IBUS_TX_IDLE_MS) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ibus_tx_rec_t *rec = tx_record_start(ibus, buf, len, isRetry);
    uart_write_bytes(ORANGEBUS_IBUS_UART_NUM, buf, len);
    /* Logged while the message is still being sent, so the logging costs
     * no extra time. */
    ibus_sniff(ibus, isRetry ? "TX*" : "TX", buf, len, false);
    /* Wait until it is fully sent. The longest message (64 bytes) takes
     * about 73 ms at 9600 baud. */
    uart_wait_tx_done(ORANGEBUS_IBUS_UART_NUM, pdMS_TO_TICKS(100));
    tx_record_done(ibus, rec);
    if (ibus->txMutex) xSemaphoreGive(ibus->txMutex);
}

/* Builds a complete message (source, length, destination, command, data,
 * checksum) and sends it. Each call builds its message in its own memory,
 * so several tasks can call this at the same time safely. */
void ibus_send_packet(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t dataLen)
{
    if (!ibus) return;
    /* 5 bytes of every message are not data (source, length, destination,
     * command, checksum), so at most 59 bytes of data fit. */
    if (dataLen > ORANGEBUS_IBUS_MAX_PKT - 5) return;
    uint8_t pkt[ORANGEBUS_IBUS_MAX_PKT];
    uint8_t len = 3 + dataLen;
    pkt[0] = src;
    pkt[1] = len;
    pkt[2] = dst;
    pkt[3] = cmd;
    if (dataLen > 0 && data != NULL) {
        memcpy(&pkt[4], data, dataLen);
    }
    uint8_t crcPos = 4 + dataLen;
    pkt[crcPos] = ibus_crc(pkt, crcPos);
    ibus_send_raw(ibus, pkt, crcPos + 1);
}

/* CD changer status reply to the radio. The layout is the one used by real
 * changers and by BlueBus IBusCommandCDCStatus:
 *   39 <status> <function|0x80> 00 <discsLoaded> 00 <discNumber> 01 00 01 01 01
 * The radio repeats a command until it gets a status that matches it. */
void ibus_send_cdc_status(ibus_t *ibus, uint8_t status, uint8_t function,
                          uint8_t discsLoaded, uint8_t discNumber)
{
    uint8_t data[] = {
        status,
        (uint8_t)(function | ORANGEBUS_IBUS_CDC_FUNC_FLAG),
        0x00,           /* error flags */
        discsLoaded,
        0x00,           /* unused */
        discNumber,
        0x01,           /* track number */
        0x00,           /* unused */
        0x01,           /* "MP3 / text available" flag */
        0x01,           /* folder number */
        0x01,           /* file number */
    };
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_CMD_CDC_RESPONSE, data, sizeof(data));
}

/* "I am here" reply. READY answers an "are you there?" question, ANNOUNCE
 * tells everyone we have just started. */
void ibus_send_module_status(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t status)
{
    uint8_t data[] = {status};
    ibus_send_packet(ibus, src, dst, ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP, data, sizeof(data));
}

/* Asks a module "are you there?". It answers with an "I am here" reply. */
void ibus_send_module_status_request(ibus_t *ibus, uint8_t src, uint8_t dst)
{
    ibus_send_packet(ibus, src, dst, ORANGEBUS_IBUS_CMD_MOD_STATUS_REQ, NULL, 0);
}

/* Asks the instrument cluster for the ignition state (message:
 * 18 03 80 10 8B). */
void ibus_send_ike_ignition_request(ibus_t *ibus)
{
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_IKE, ORANGEBUS_IBUS_CMD_IKE_IGN_REQ, NULL, 0);
}

/* Phone status, sent to the front displays the same way a factory phone
 * does. */
void ibus_send_tel_status(ibus_t *ibus, uint8_t status)
{
    uint8_t data[] = {status};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_DEV_ANZV, ORANGEBUS_IBUS_TEL_CMD_STATUS, data, sizeof(data));
}

/* Phone light (red/green/yellow) on the navigation buttons or MID display. */
void ibus_send_tel_led_status(ibus_t *ibus, uint8_t ledStatus)
{
    uint8_t data[] = {ledStatus};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_DEV_ANZV, ORANGEBUS_IBUS_TEL_CMD_LED_STATUS, data, sizeof(data));
}

/* Phone text (for example the caller's name) on the MID display. */
void ibus_send_tel_title_text(ibus_t *ibus, uint8_t titleType, const char *text, uint8_t options)
{
    uint8_t buf[ORANGEBUS_IBUS_MAX_PKT - 6];
    uint8_t idx = 0;
    buf[idx++] = titleType;
    buf[idx++] = options;
    if (text != NULL) {
        uint8_t textLen = strlen(text);
        for (uint8_t i = 0; i < textLen && idx < sizeof(buf) - 1; i++) {
            buf[idx++] = text[i];
        }
    }
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_DEV_MID, ORANGEBUS_IBUS_TEL_CMD_TITLE_TEXT, buf, idx);
}

/* Text on the MID display, using the given command code. */
void ibus_send_mid_text(ibus_t *ibus, uint8_t cmd, const char *text, uint8_t len)
{
    uint8_t buf[ORANGEBUS_IBUS_MAX_PKT - 6];
    uint8_t idx = 0;
    if (text != NULL && len > 0) {
        uint8_t copyLen = len < sizeof(buf) ? len : sizeof(buf);
        memcpy(buf, text, copyLen);
        idx = copyLen;
    }
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_MID, ORANGEBUS_IBUS_DEV_RAD, cmd, buf, idx);
}

/* Switches the MID display mode. */
void ibus_send_mid_set_mode(ibus_t *ibus, uint8_t mode, uint8_t type)
{
    uint8_t data[] = {mode, type};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_MID, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_MID_CMD_SET_MODE, data, sizeof(data));
}

/* Title line on the navigation screen. */
void ibus_send_gt_title(ibus_t *ibus, const char *text)
{
    uint8_t buf[48];
    uint8_t idx = 0;
    if (text) {
        uint8_t tlen = strlen(text);
        for (uint8_t i = 0; i < tlen && idx < sizeof(buf); i++) {
            buf[idx++] = text[i];
        }
    }
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_DEV_BMBT, ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE, buf, idx);
}

/* Text in one of the fixed areas (zones) of the navigation screen. */
void ibus_send_gt_write_zone(ibus_t *ibus, uint8_t zone, const char *text)
{
    uint8_t buf[48];
    uint8_t idx = 0;
    buf[idx++] = zone;
    buf[idx++] = 0x40;   /* layout byte */
    if (text) {
        uint8_t tlen = strlen(text);
        for (uint8_t i = 0; i < tlen && idx < sizeof(buf) - 1; i++) {
            buf[idx++] = text[i];
        }
    }
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_DEV_BMBT, ORANGEBUS_IBUS_CMD_GT_WRITE_ZONE, buf, idx);
}

/* Text in one line (index) of a list on the navigation screen. */
void ibus_send_gt_write_index(ibus_t *ibus, uint8_t index, const char *text)
{
    uint8_t buf[48];
    uint8_t idx = 0;
    buf[idx++] = 0x01;
    buf[idx++] = index;
    if (text) {
        uint8_t tlen = strlen(text);
        for (uint8_t i = 0; i < tlen && idx < sizeof(buf) - 1; i++) {
            buf[idx++] = text[i];
        }
    }
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_DEV_BMBT, ORANGEBUS_IBUS_CMD_GT_WRITE_INDEX, buf, idx);
}

/* Clears our text from the navigation screen. */
void ibus_send_gt_clear(ibus_t *ibus)
{
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_DEV_BMBT, ORANGEBUS_IBUS_CMD_GT_CLEAR, NULL, 0);
}

/* Text on the MIR radio display (Business navigation), at most 11
 * characters. Sent as if from the radio. */
void ibus_send_business_nav_title(ibus_t *ibus, const char *text)
{
    if (!ibus || !text) return;
    uint8_t length = strlen(text);
    if (length > ORANGEBUS_IBUS_MIR_MAX_CHARS) {
        length = ORANGEBUS_IBUS_MIR_MAX_CHARS;
    }
    uint8_t buf[ORANGEBUS_IBUS_MIR_MAX_CHARS + 3];
    buf[0] = 0x40;   /* layout byte for our text (the radio's own CD text uses 0xC4) */
    buf[1] = 0x30;   /* text options */
    memcpy(buf + 2, text, length);
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE, buf, length + 2);
}

/* Tells the sound processor (DSP) which input to play. */
void ibus_send_dsp_config(ibus_t *ibus, uint8_t mode)
{
    uint8_t data[] = {mode};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_DEV_DSP, ORANGEBUS_IBUS_DSP_CMD_CONFIG_SET, data, sizeof(data));
}
