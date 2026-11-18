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

/* Bus-idle arbitration (CODE_REVIEW 1.3): HZ=100 quantizes ms timing to
 * 10 ms ticks, so the idle threshold must be >= 1 tick to be observable. */
#define IBUS_TX_IDLE_MS 10
#define IBUS_TX_DEFER_RETRIES 5
/* Echo check: after the TX finished, give the last bytes this long to pass the
 * UART RX timeout (~10 bit times) and reach the driver buffer, plus one tick. */
#define IBUS_ECHO_SETTLE_MS 50
/* Records older than this are dropped unchecked (e.g. debug mode was on). */
#define IBUS_ECHO_STALE_MS 1000

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Registers a frame BEFORE it goes out, so ibus_task can recognise the echo
 * even if it reads it while the sending task is still waiting for TX done. */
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

static void tx_record_done(ibus_t *ibus, ibus_tx_rec_t *rec)
{
    uint32_t t = now_ms();
    taskENTER_CRITICAL(&ibus->txHistLock);
    rec->doneMs = t ? t : 1;
    taskEXIT_CRITICAL(&ibus->txHistLock);
}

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

void ibus_tx_forget_pending(ibus_t *ibus)
{
    taskENTER_CRITICAL(&ibus->txHistLock);
    for (int i = 0; i < IBUS_TX_HISTORY; i++) {
        if (ibus->txHist[i].doneMs != 0) ibus->txHist[i].pending = false;
    }
    taskEXIT_CRITICAL(&ibus->txHistLock);
}

static void send_raw_impl(ibus_t *ibus, const uint8_t *buf, uint8_t len, bool isRetry);

/* RX was fully drained at drainStartMs. A frame that finished sending at least
 * IBUS_ECHO_SETTLE_MS before that and is still pending lost its echo: a bus
 * collision (unlike the TH3122, the ATA663254 has no bit-compare, so both
 * frames are corrupted), or the transceiver is asleep / missing. Resend once;
 * a second attempt is never retried, so a dead transceiver cannot loop. */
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

    /* Rate-limited: on the bench without a transceiver every frame lands here. */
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

/* Wysyla surowy bufor: w trybie debug loguje z opisem, w normalnym trybie zapisuje na UART.
 * Serialized by txMutex so ibus_task, spp_cmd_task and CLI cannot interleave. */
void ibus_send_raw(ibus_t *ibus, const uint8_t *buf, uint8_t len)
{
    send_raw_impl(ibus, buf, len, false);
}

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
    /* Listen-before-talk: defer while a byte arrived within the idle window
     * so we do not collide with radio/GM/LCM frames. Bounded so a babbling
     * bus cannot stall the caller forever.
     * NOTE: HZ=100 quantizes timing to 10 ms ticks, hence a full-tick delay. */
    for (int i = 0; i < IBUS_TX_DEFER_RETRIES; i++) {
        if ((now_ms() - ibus->rxLastByte) >= IBUS_TX_IDLE_MS) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ibus_tx_rec_t *rec = tx_record_start(ibus, buf, len, isRetry);
    uart_write_bytes(ORANGEBUS_IBUS_UART_NUM, buf, len);
    /* Logged while the frame is on the wire, so the 9600 baud TX covers it. */
    ibus_sniff(ibus, isRetry ? "TX*" : "TX", buf, len, false);
    /* 64 bytes at 9600 8E1 take ~73 ms on the wire. */
    uart_wait_tx_done(ORANGEBUS_IBUS_UART_NUM, pdMS_TO_TICKS(100));
    tx_record_done(ibus, rec);
    if (ibus->txMutex) xSemaphoreGive(ibus->txMutex);
}

/* Skladaje pakiet I-BUS (src|len|dst|cmd|data...|crc) i wysyla przez send_raw.
 * Packet is staged in a stack-local buffer so concurrent callers never share
 * mutable state; the UART write itself is serialized inside ibus_send_raw. */
void ibus_send_packet(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t cmd, const uint8_t *data, uint8_t dataLen)
{
    if (!ibus) return;
    /* Frame overhead is 5 bytes (src/len/dst/cmd/crc), so 59 data bytes max. */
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

/* CDC status reply to the radio (layout matches BlueBus / factory changers):
 *   39 <status> <function|0x80> 00 <discsLoaded> 00 <discNumber> 01 00 01 01 01
 * The radio keeps re-sending a command until it sees a status reflecting it. */
void ibus_send_cdc_status(ibus_t *ibus, uint8_t status, uint8_t function,
                          uint8_t discsLoaded, uint8_t discNumber)
{
    uint8_t data[] = {
        status,
        (uint8_t)(function | ORANGEBUS_IBUS_CDC_FUNC_FLAG),
        0x00,           /* error flags */
        discsLoaded,
        0x00,
        discNumber,
        0x01,           /* track number */
        0x00,
        0x01,           /* MP3 / audio-text bit */
        0x01,           /* folder number */
        0x01,           /* file number */
    };
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_CMD_CDC_RESPONSE, data, sizeof(data));
}

/* Module status response ("pong"): READY answers a ping, ANNOUNCE is the
 * "I'm here after a reset" broadcast. */
void ibus_send_module_status(ibus_t *ibus, uint8_t src, uint8_t dst, uint8_t status)
{
    uint8_t data[] = {status};
    ibus_send_packet(ibus, src, dst, ORANGEBUS_IBUS_CMD_MOD_STATUS_RESP, data, sizeof(data));
}

/* Module status request ("ping") - the target answers with CMD_MOD_STATUS_RESP. */
void ibus_send_module_status_request(ibus_t *ibus, uint8_t src, uint8_t dst)
{
    ibus_send_packet(ibus, src, dst, ORANGEBUS_IBUS_CMD_MOD_STATUS_REQ, NULL, 0);
}

/* Asks the IKE for the ignition state (raw: 18 03 80 10 8B). */
void ibus_send_ike_ignition_request(ibus_t *ibus)
{
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_IKE, ORANGEBUS_IBUS_CMD_IKE_IGN_REQ, NULL, 0);
}

/* Telephone status bits go to the front displays (ANZV, 0xE7) like a factory TEL. */
void ibus_send_tel_status(ibus_t *ibus, uint8_t status)
{
    uint8_t data[] = {status};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_DEV_ANZV, ORANGEBUS_IBUS_TEL_CMD_STATUS, data, sizeof(data));
}

/* Telephone LED (red/green/yellow) on the BMBT / MID - single data byte. */
void ibus_send_tel_led_status(ibus_t *ibus, uint8_t ledStatus)
{
    uint8_t data[] = {ledStatus};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_TEL, ORANGEBUS_IBUS_DEV_ANZV, ORANGEBUS_IBUS_TEL_CMD_LED_STATUS, data, sizeof(data));
}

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

void ibus_send_mid_set_mode(ibus_t *ibus, uint8_t mode, uint8_t type)
{
    uint8_t data[] = {mode, type};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_MID, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_MID_CMD_SET_MODE, data, sizeof(data));
}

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

void ibus_send_gt_write_zone(ibus_t *ibus, uint8_t zone, const char *text)
{
    uint8_t buf[48];
    uint8_t idx = 0;
    buf[idx++] = zone;
    buf[idx++] = 0x40;
    if (text) {
        uint8_t tlen = strlen(text);
        for (uint8_t i = 0; i < tlen && idx < sizeof(buf) - 1; i++) {
            buf[idx++] = text[i];
        }
    }
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_DEV_BMBT, ORANGEBUS_IBUS_CMD_GT_WRITE_ZONE, buf, idx);
}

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

void ibus_send_gt_clear(ibus_t *ibus)
{
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_DEV_BMBT, ORANGEBUS_IBUS_CMD_GT_CLEAR, NULL, 0);
}

void ibus_send_business_nav_title(ibus_t *ibus, const char *text)
{
    if (!ibus || !text) return;
    uint8_t length = strlen(text);
    if (length > ORANGEBUS_IBUS_MIR_MAX_CHARS) {
        length = ORANGEBUS_IBUS_MIR_MAX_CHARS;
    }
    uint8_t buf[ORANGEBUS_IBUS_MIR_MAX_CHARS + 3];
    buf[0] = 0x40;
    buf[1] = 0x30;
    memcpy(buf + 2, text, length);
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_DEV_GT, ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE, buf, length + 2);
}

void ibus_send_dsp_config(ibus_t *ibus, uint8_t mode)
{
    uint8_t data[] = {mode};
    ibus_send_packet(ibus, ORANGEBUS_IBUS_DEV_RAD, ORANGEBUS_IBUS_DEV_DSP, ORANGEBUS_IBUS_DSP_CMD_CONFIG_SET, data, sizeof(data));
}
