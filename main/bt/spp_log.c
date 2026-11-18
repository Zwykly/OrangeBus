#include "spp_private.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "esp_log.h"

#define TAG "SPP_LOG"
#define SPP_LOG_LINE_MAX 256

/* LOG:ON mirror. ESP_LOGx (log v1) prints each line with a single vprintf
 * call, so hooking esp_log_set_vprintf() sees whole lines. The UART console
 * always gets its copy first; the SPP copy is best effort and never blocks:
 * when the TX ring is full the line is counted as dropped instead. */

static vprintf_like_t s_uartVprintf;
static spp_server_t *s_spp;
/* One shared format buffer instead of 256 bytes on every logging task's stack. */
static SemaphoreHandle_t s_fmtLock;
static char s_fmtBuf[SPP_LOG_LINE_MAX];

static void count_drop(spp_server_t *spp)
{
    __atomic_fetch_add(&spp->logDropped, 1, __ATOMIC_RELAXED);
}

static void mirror_line(spp_server_t *spp, const char *fmt, va_list args)
{
    if (xSemaphoreTake(s_fmtLock, pdMS_TO_TICKS(10)) != pdTRUE) {
        count_drop(spp);
        return;
    }
    int len = vsnprintf(s_fmtBuf, sizeof(s_fmtBuf), fmt, args);
    if (len >= (int)sizeof(s_fmtBuf)) {
        len = sizeof(s_fmtBuf) - 1;
        s_fmtBuf[len - 1] = '\n';      /* keep the line break of a cut line */
    }
    if (len > 0 && xRingbufferSend(spp->txBuf, s_fmtBuf, (size_t)len, 0) != pdTRUE) {
        count_drop(spp);
    }
    xSemaphoreGive(s_fmtLock);
}

static int spp_log_vprintf(const char *fmt, va_list args)
{
    spp_server_t *spp = s_spp;
    /* Lines from spp_tx_task itself are skipped: mirroring them could feed
     * the ring from the task that is supposed to drain it. */
    if (spp && spp->logMirror && spp->connected && !xPortInIsrContext()
        && xTaskGetCurrentTaskHandle() != spp->txTask) {
        va_list copy;
        va_copy(copy, args);
        mirror_line(spp, fmt, copy);
        va_end(copy);
    }
    return s_uartVprintf ? s_uartVprintf(fmt, args) : vprintf(fmt, args);
}

void spp_log_install(spp_server_t *spp)
{
    if (!spp || s_spp) return;
    s_fmtLock = xSemaphoreCreateMutex();
    if (!s_fmtLock) {
        ESP_LOGE(TAG, "No memory for the log mirror");
        return;
    }
    s_spp = spp;
    s_uartVprintf = esp_log_set_vprintf(spp_log_vprintf);
}

void spp_log_report_drops(spp_server_t *spp)
{
    uint32_t dropped = __atomic_exchange_n(&spp->logDropped, 0, __ATOMIC_RELAXED);
    if (dropped == 0) return;
    if (!spp->logMirror || !spp->connected) return;
    char note[64];
    snprintf(note, sizeof(note), "W SPP_LOG: %lu log lines dropped\n", (unsigned long)dropped);
    if (xRingbufferSend(spp->txBuf, note, strlen(note), 0) != pdTRUE) {
        __atomic_fetch_add(&spp->logDropped, dropped, __ATOMIC_RELAXED);
    }
}
