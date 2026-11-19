#include "power_manager.h"
#include <stdlib.h>
#include <stdio.h>
#include "board_config.h"
#include "ibus.h"
#include "ibus_config.h"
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

/* BlueBus HandlerContext_t powerStatus: ON = EN released (normal operation),
 * OFF = EN and TXD pulled low (power-off requested). */
typedef enum { PM_POWER_ON, PM_POWER_OFF } pm_state_t;

struct power_manager_t {
    power_manager_deps_t d;
    pm_state_t state;
    uint32_t bootMs;
    uint32_t lastPolicyMs;
    uint32_t offAttempts;     /* power-off attempts since the bus was last active */
    uint32_t totalAttempts;
    volatile bool forceOff;   /* set by the CLI task */
    bool txDetached;          /* GPIO17 taken away from UART2 for the power-off */
};

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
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
    pm->state = PM_POWER_ON;
    pm->txDetached = false;
    pm->bootMs = now_ms();
    pm->lastPolicyMs = pm->bootMs;
    ESP_LOGI(TAG, "Power manager ready (ATA663254, PWR_HOLD=GPIO%d, gate=%d, timeout=%ds)",
        ORANGEBUS_PWR_HOLD, ibus_config_get(pm->d.config, "pwr_gate"),
        ORANGEBUS_PWR_TIMEOUT_MS / 1000);
}

/* Time since the last raw byte on the I-BUS. Like BlueBus rxLastStamp it counts
 * every byte (our own echoes included) and starts at 0, so a board that never
 * hears the bus switches off ORANGEBUS_PWR_TIMEOUT_MS after boot. */
static uint32_t bus_idle_ms(const power_manager_t *pm, uint32_t now)
{
    return now - ibus_get_last_rx_byte_ms(pm->d.ibus);
}

static void power_off(power_manager_t *pm, bool forced)
{
    pm->offAttempts++;
    pm->totalAttempts++;
    /* Every attempt repeats every 2 s while the board stays up (USB power on
     * the bench), so only the first and every 30th are logged. */
    if (pm->offAttempts % 30 == 1) {
        ESP_LOGW(TAG, "Powering off (%s, attempt %lu)",
            forced ? "forced from CLI" : "no I-BUS byte for 61 s",
            (unsigned long)pm->offAttempts);
    }
    /* Don't cut the transceiver mid-frame (BlueBus: UARTDestroy + 500 us). */
    uart_wait_tx_done(ORANGEBUS_IBUS_UART_NUM, pdMS_TO_TICKS(100));
    pwr_hold_assert(pm);
    pm->state = PM_POWER_OFF;
}

static void power_on(power_manager_t *pm)
{
    pwr_hold_release(pm);
    pm->state = PM_POWER_ON;
}

/* BlueBus HandlerTimerPoweroff, once a second: after the timeout, alternate
 * between pulling EN low (power off) and releasing it, so a power-off that did
 * not take (bus wake-up, Silent mode, USB power) is retried every 2 s. */
static void run_policy(power_manager_t *pm, uint32_t now, bool forced)
{
    if (forced) {
        /* CLI test hook, gate or not. Undone a second later unless the bus is
         * idle and gating enabled. */
        if (pm->state == PM_POWER_ON) power_off(pm, true);
        return;
    }
    if (!ibus_config_get(pm->d.config, "pwr_gate") || ibus_is_debug_mode(pm->d.ibus)) {
        /* Disabled, or I-BUS debug mode (RX is not read, so the bus idle time
         * means nothing): never stay switched off. */
        if (pm->state == PM_POWER_OFF) power_on(pm);
        pm->offAttempts = 0;
        return;
    }

    if (bus_idle_ms(pm, now) >= ORANGEBUS_PWR_TIMEOUT_MS) {
        if (pm->state == PM_POWER_ON) {
            power_off(pm, false);
        } else {
            /* Re-enable EN so the next tick can pull it (and the LDO) low again. */
            power_on(pm);
        }
    } else if (pm->state == PM_POWER_OFF) {
        /* Unlike BlueBus (whose UART is destroyed, so it stays deaf) our RX
         * keeps running: the bus woke the transceiver before the power dropped.
         * Back to normal operation, or the ATA663254 would stay out of Normal
         * mode and TX would stay disconnected. */
        ESP_LOGW(TAG, "I-BUS active again, power-off cancelled");
        power_on(pm);
        pm->offAttempts = 0;
    } else {
        pm->offAttempts = 0;
    }
}

void power_manager_tick(power_manager_t *pm)
{
    if (!pm) return;
    uint32_t now = now_ms();
    bool forced = pm->forceOff;
    if (!forced && now - pm->lastPolicyMs < ORANGEBUS_PWR_POLICY_MS) return;
    pm->lastPolicyMs = now;
    pm->forceOff = false;
    run_policy(pm, now, forced);
}

void power_manager_request_off(power_manager_t *pm)
{
    if (pm && pm->state == PM_POWER_ON) pm->forceOff = true;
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
    return snprintf(out, outSize, "state=%s gate=%d timeout=%ds up=%lus busIdle=%lus offAttempts=%lu",
        pm->state == PM_POWER_ON ? "ON" : "OFF",
        ibus_config_get(pm->d.config, "pwr_gate"),
        ORANGEBUS_PWR_TIMEOUT_MS / 1000,
        (unsigned long)((now - pm->bootMs) / 1000),
        (unsigned long)(bus_idle_ms(pm, now) / 1000),
        (unsigned long)pm->totalAttempts);
}
