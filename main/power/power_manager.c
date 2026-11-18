#include "power_manager.h"
#include <stdlib.h>
#include <stdio.h>
#include "board_config.h"
#include "ibus.h"
#include "ibus_config.h"
#include "cdc.h"
#include "comfort.h"
#include "a2dp_sink.h"
#include "hfp_client.h"
#include "audio_output.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "soc/gpio_reg.h"   /* GPIO_OUT_W1TC_REG */
#include "soc/soc.h"        /* REG_WRITE */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "POWER"

_Static_assert(ORANGEBUS_IBUS_TX < 32 && ORANGEBUS_PWR_HOLD < 32,
               "TX and PWR_HOLD must share GPIO_OUT_REG for the simultaneous power-off write");

typedef enum { PM_RUNNING, PM_POWERING_OFF } pm_state_t;

struct power_manager_t {
    power_manager_deps_t d;
    pm_state_t state;
    uint32_t bootMs;
    uint32_t offStartMs;
    uint32_t retryAfterMs;
    uint32_t failedOffCount;
    volatile bool forceOff;   /* set by the CLI task */
    bool txDetached;          /* GPIO17 taken away from UART2 for the power-off */
    const char *blockReason;
};

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Wrap-safe "now is at or after deadline" for uint32 millisecond timestamps. */
static bool time_reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

/* ATA663254: an EN falling edge enters Sleep (LDO off -> R10 pulls U7 CTRL low
 * -> board off) ONLY while TXD is low. With TXD high it enters Silent mode, the
 * LDO stays on and the board never switches off.
 * So: take GPIO17 away from UART2 glitch-free, then clear GPIO17 and GPIO27 in
 * ONE register write. The datasheet allows EN to fall up to 3.2 us before TXD;
 * simultaneous is the recommended way. TXD low cannot drive the bus here: the
 * transmitter is only enabled in Normal mode (EN high). */
static void pwr_hold_assert(power_manager_t *pm)
{
    /* GPIO17 is UART2's IO_MUX TX pin, so uart_set_pin() routed it through the
     * IO_MUX. gpio_set_direction(OUTPUT) switches the pad to PIN_FUNC_GPIO with
     * the GPIO_OUT bit as source; the level is set high first, so the line
     * stays at UART idle during the hand-over. */
    gpio_set_level((gpio_num_t)ORANGEBUS_IBUS_TX, 1);
    gpio_set_direction((gpio_num_t)ORANGEBUS_IBUS_TX, GPIO_MODE_OUTPUT);
    pm->txDetached = true;
    REG_WRITE(GPIO_OUT_W1TC_REG, (1UL << ORANGEBUS_IBUS_TX) | (1UL << ORANGEBUS_PWR_HOLD));
}

/* Undo a failed power-off. ORDER MATTERS: put TXD back high (UART idle) BEFORE
 * EN rises - EN rising while TXD is low would enter Normal mode with the bus
 * held dominant. */
static void pwr_hold_release(power_manager_t *pm)
{
    if (pm->txDetached) {
        gpio_set_level((gpio_num_t)ORANGEBUS_IBUS_TX, 1);
        /* TX only: RX keeps its routing and pull-up. */
        uart_set_pin(ORANGEBUS_IBUS_UART_NUM, ORANGEBUS_IBUS_TX, UART_PIN_NO_CHANGE,
                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
        pm->txDetached = false;
    }
    gpio_set_level((gpio_num_t)ORANGEBUS_PWR_HOLD, 1);
}

power_manager_t *power_manager_create(const power_manager_deps_t *deps)
{
    if (!deps) return NULL;
    power_manager_t *pm = calloc(1, sizeof(power_manager_t));
    if (pm) pm->d = *deps;
    return pm;
}

void power_manager_init(power_manager_t *pm)
{
    if (!pm) return;
    /* Open-drain: "1" = released (BOB pull-up keeps EN high), "0" = pull EN low.
     * Set the level before switching to output so the pin never glitches low. */
    gpio_set_level((gpio_num_t)ORANGEBUS_PWR_HOLD, 1);
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << ORANGEBUS_PWR_HOLD,
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    gpio_set_level((gpio_num_t)ORANGEBUS_PWR_HOLD, 1);
    pm->state = PM_RUNNING;
    pm->txDetached = false;
    pm->bootMs = now_ms();
    pm->retryAfterMs = pm->bootMs;
    ESP_LOGI(TAG, "Power manager ready (ATA663254, PWR_HOLD=GPIO%d, gate=%d, idle=%ds)",
        ORANGEBUS_PWR_HOLD, ibus_config_get(pm->d.config, "pwr_gate"),
        ibus_config_get(pm->d.config, "pwr_idle_s"));
}

static bool may_power_off(power_manager_t *pm, uint32_t now)
{
    uint32_t idleMs = (uint32_t)ibus_config_get(pm->d.config, "pwr_idle_s") * 1000;
    uint32_t busIdleMs = now - ibus_get_last_rx_ms(pm->d.ibus);
    orangebus_hfp_state_t hfp = hfp_client_get_state(pm->d.hfp);

    if (!ibus_config_get(pm->d.config, "pwr_gate"))  { pm->blockReason = "disabled"; return false; }
    if (ibus_is_debug_mode(pm->d.ibus))               { pm->blockReason = "ibus debug"; return false; }
    if (now - pm->bootMs < ORANGEBUS_PWR_MIN_AWAKE_MS) { pm->blockReason = "min awake"; return false; }
    if (!time_reached(now, pm->retryAfterMs))         { pm->blockReason = "retry back-off"; return false; }
    if (cdc_is_ignition_on(pm->d.cdc) && busIdleMs < ORANGEBUS_PWR_IGN_STALE_MS) {
        pm->blockReason = "ignition on"; return false;
    }
    if (busIdleMs < idleMs)                           { pm->blockReason = "bus active"; return false; }
    if (hfp == ORANGEBUS_HFP_INCOMING || hfp == ORANGEBUS_HFP_OUTGOING
        || hfp == ORANGEBUS_HFP_ACTIVE || hfp == ORANGEBUS_HFP_AUDIO_OPEN) {
        pm->blockReason = "call"; return false;
    }
    if (a2dp_sink_get_state(pm->d.a2dp) == ORANGEBUS_A2DP_PLAYING) { pm->blockReason = "playing"; return false; }
    if (comfort_is_busy(pm->d.comfort))               { pm->blockReason = "comfort pending"; return false; }
    pm->blockReason = NULL;
    return true;
}

static void begin_power_off(power_manager_t *pm, uint32_t now, bool forced)
{
    ESP_LOGW(TAG, "Powering off (%s)", forced ? "forced from CLI" : "bus idle, ignition off");
    audio_output_set_mute(pm->d.audio, true);
    /* Don't cut the transceiver mid-frame. */
    uart_wait_tx_done(ORANGEBUS_IBUS_UART_NUM, pdMS_TO_TICKS(100));
    pwr_hold_assert(pm);
    pm->state = PM_POWERING_OFF;
    pm->offStartMs = now;
}

void power_manager_tick(power_manager_t *pm)
{
    if (!pm) return;
    uint32_t now = now_ms();

    switch (pm->state) {
    case PM_RUNNING: {
        bool forced = pm->forceOff;
        if (forced || may_power_off(pm, now)) {
            pm->forceOff = false;
            begin_power_off(pm, now, forced);
        }
        break;
    }

    case PM_POWERING_OFF:
        /* Normally the 3V3 rail collapses within a few hundred ms and this never
         * runs. Still alive means: the bus woke the ATA663254 again, the ESP32 is
         * on USB power (bench), or the chip went to Silent instead of Sleep.
         * Never reset here: release and keep running. */
        if (now - pm->offStartMs >= ORANGEBUS_PWR_OFF_GRACE_MS) {
            pwr_hold_release(pm);
            audio_output_set_mute(pm->d.audio, false);
            pm->failedOffCount++;
            pm->retryAfterMs = now + ORANGEBUS_PWR_RETRY_MS;
            pm->state = PM_RUNNING;
            /* Retried every ~13 s: on USB power this never succeeds, so only
             * the first failure and every 20th after it are logged. */
            if (pm->failedOffCount % 20 == 1) {
                ESP_LOGW(TAG, "Power-off did not happen (bus wake / USB power / Silent mode), "
                    "retry in %d s (failed %lu times)", ORANGEBUS_PWR_RETRY_MS / 1000,
                    (unsigned long)pm->failedOffCount);
            }
        }
        break;
    }
}

void power_manager_request_off(power_manager_t *pm)
{
    if (pm && pm->state == PM_RUNNING) pm->forceOff = true;
}

void power_manager_print_status(const power_manager_t *pm)
{
    char status[128];
    power_manager_format_status(pm, status, sizeof(status));
    ESP_LOGI(TAG, "%s", status);
}

int power_manager_format_status(const power_manager_t *pm, char *out, size_t outSize)
{
    if (!out || outSize == 0) return 0;
    if (!pm) return snprintf(out, outSize, "not running");
    uint32_t now = now_ms();
    return snprintf(out, outSize, "state=%s gate=%d idle=%ds up=%lus busIdle=%lus blocked=%s failedOff=%lu",
        pm->state == PM_RUNNING ? "RUNNING" : "POWERING_OFF",
        ibus_config_get(pm->d.config, "pwr_gate"),
        ibus_config_get(pm->d.config, "pwr_idle_s"),
        (unsigned long)((now - pm->bootMs) / 1000),
        (unsigned long)((now - ibus_get_last_rx_ms(pm->d.ibus)) / 1000),
        pm->blockReason ? pm->blockReason : "-",
        (unsigned long)pm->failedOffCount);
}
