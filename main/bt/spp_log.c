/*
 * Copies the device's log to the debug app (switched on with LOG:ON).
 */

#include "spp_private.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "esp_log.h"

#define TAG "SPP_LOG"
#define SPP_LOG_LINE_MAX 256   /* longer log lines are cut */

/* How it works: every log line passes through one print function, and we
 * put our own function in its place. It prints the line to the wired
 * console as before, and also puts a copy into the debug link's send
 * buffer. The copy never waits: if the send buffer is full, the line is
 * counted as lost instead. */

static vprintf_like_t s_uartVprintf;   /* the original print function (wired console) */
static spp_server_t *s_spp;
/* One shared buffer for building the copy, instead of 256 bytes extra on
 * every task that writes to the log. Protected by s_fmtLock. */
static SemaphoreHandle_t s_fmtLock;
static char s_fmtBuf[SPP_LOG_LINE_MAX];

/* Counts one lost log line. */
static void count_drop(spp_server_t *spp)
{
    __atomic_fetch_add(&spp->logDropped, 1, __ATOMIC_RELAXED);
}

/* Builds the log line and puts a copy into the send buffer. Gives up (and
 * counts the line as lost) rather than wait. */
static void mirror_line(spp_server_t *spp, const char *fmt, va_list args)
{
    if (xSemaphoreTake(s_fmtLock, pdMS_TO_TICKS(10)) != pdTRUE) {
        count_drop(spp);
        return;
    }
    int len = vsnprintf(s_fmtBuf, sizeof(s_fmtBuf), fmt, args);
    if (len >= (int)sizeof(s_fmtBuf)) {
        len = sizeof(s_fmtBuf) - 1;
        s_fmtBuf[len - 1] = '\n';      /* a cut line still ends with a line break */
    }
    if (len > 0 && xRingbufferSend(spp->txBuf, s_fmtBuf, (size_t)len, 0) != pdTRUE) {
        count_drop(spp);
    }
    xSemaphoreGive(s_fmtLock);
}

/* Our replacement print function: copies the line to the app (when LOG:ON
 * is set and the app is connected), then prints it to the wired console. */
static int spp_log_vprintf(const char *fmt, va_list args)
{
    spp_server_t *spp = s_spp;
    /* Lines logged by the sending task itself are not copied: it would be
     * filling the very buffer it is supposed to empty. Lines logged from
     * interrupts are not copied either. */
    if (spp && spp->logMirror && spp->connected && !xPortInIsrContext()
        && xTaskGetCurrentTaskHandle() != spp->txTask) {
        va_list copy;
        va_copy(copy, args);
        mirror_line(spp, fmt, copy);
        va_end(copy);
    }
    return s_uartVprintf ? s_uartVprintf(fmt, args) : vprintf(fmt, args);
}

/* Puts our print function in place (once). */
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

/* Tells the app how many log lines were lost, once there is room in the
 * send buffer. If there still is no room, the count is kept for later. */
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
