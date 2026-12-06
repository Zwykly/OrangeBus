/*
 * Power control: switches the whole board off when the car goes to sleep.
 *
 * The board gets its power through the I-BUS line driver chip (ATA663254).
 * That chip has a built-in power supply which it can switch off: when the
 * chip goes to sleep, the supply turns off and the whole board loses power.
 * Any activity on the I-BUS wakes the chip up again, the power comes back,
 * and the ESP32 starts from scratch.
 *
 * The rule for when to switch off (no I-BUS activity for 61 seconds,
 * checked once a second, retried until it works) is the one BlueBus by Ted
 * Salmon uses (https://github.com/tedsalmon/BlueBus),
 * firmware/application/handler.c (HandlerTimerPoweroff) and
 * handler/handler_common.h.
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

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

/* Both pins must be changed at exactly the same moment (see
 * pwr_hold_assert), which is only possible if they are in the same group of
 * 32 pins. This stops the build if someone moves them apart. */
_Static_assert(ORANGEBUS_IBUS_TX < 32 && ORANGEBUS_PWR_HOLD < 32,
               "TX and PWR_HOLD must share GPIO_OUT_REG for the simultaneous power-off write");

/* Like BlueBus powerStatus. ON = normal operation. OFF = we have asked the
 * line driver chip to switch the power off. */
typedef enum { PM_POWER_ON, PM_POWER_OFF } pm_state_t;

struct power_manager_t {
    power_manager_deps_t d;
    pm_state_t state;
    uint32_t bootMs;          /* when the board started */
    uint32_t lastPolicyMs;    /* when the once-a-second check last ran */
    uint32_t offAttempts;     /* switch-off attempts since the bus was last active */
    uint32_t totalAttempts;   /* switch-off attempts since start-up */
    volatile bool forceOff;   /* a console command asked to switch off now */
    bool txDetached;          /* the send pin (GPIO17) was taken over from the serial port to switch off */
};

/* Time since start-up in milliseconds. */
static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Asks the line driver chip (ATA663254) to switch the power off.
 * The chip only goes to full sleep - power supply off, which (through R10
 * and U7 on the board) switches the whole board off - if its EN pin goes low
 * while its send pin (TXD) is also low. If TXD is high at that moment, the
 * chip only goes "silent", the supply stays on and the board never switches
 * off.
 * So we take the send pin (GPIO17) away from the serial port without a
 * glitch, then pull GPIO17 and the EN pin (GPIO27) low in one single write,
 * so both change at the same moment, as the datasheet recommends. Holding
 * TXD low cannot disturb the I-BUS here: the chip only sends while EN is
 * high. */
static void pwr_hold_assert(power_manager_t *pm)
{
    /* Turn GPIO17 from a serial port pin into a plain output pin. It is set
     * high first, which is the serial port's resting level, so the line
     * does not twitch during the hand-over. */
    gpio_set_level((gpio_num_t)ORANGEBUS_IBUS_TX, 1);
    gpio_set_direction((gpio_num_t)ORANGEBUS_IBUS_TX, GPIO_MODE_OUTPUT);
    pm->txDetached = true;
    REG_WRITE(GPIO_OUT_W1TC_REG, (1UL << ORANGEBUS_IBUS_TX) | (1UL << ORANGEBUS_PWR_HOLD));
}

/* Undoes a switch-off that did not work. The order matters: the send pin
 * must be back high (its resting level) BEFORE EN goes high. If EN went high
 * while the send pin was still low, the chip would start working while
 * holding the whole I-BUS low and block every other module. */
static void pwr_hold_release(power_manager_t *pm)
{
    if (pm->txDetached) {
        gpio_set_level((gpio_num_t)ORANGEBUS_IBUS_TX, 1);
        /* Give only the send pin back to the serial port; the receive pin
         * was never changed. */
        uart_set_pin(ORANGEBUS_IBUS_UART_NUM, ORANGEBUS_IBUS_TX, UART_PIN_NO_CHANGE,
                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
        pm->txDetached = false;
    }
    gpio_set_level((gpio_num_t)ORANGEBUS_PWR_HOLD, 1);
}

/* Creates the power control. Returns NULL if there is not enough memory. */
power_manager_t *power_manager_create(const power_manager_deps_t *deps)
{
    if (!deps) return NULL;
    power_manager_t *pm = calloc(1, sizeof(power_manager_t));
    if (pm) pm->d = *deps;
    return pm;
}

/* Sets up the EN control pin and starts in the "power on" state. */
void power_manager_init(power_manager_t *pm)
{
    if (!pm) return;
    /* The pin can only pull EN low or let go of it ("open drain"). Writing 1
     * lets go, and a resistor on the level-shifter board (BOB) then keeps EN
     * high. Writing 0 pulls EN low. The level is set before the pin becomes
     * an output, so it never pulls low by accident. */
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

/* Time since the last byte of any kind on the I-BUS. Like BlueBus
 * rxLastStamp, every byte counts (our own messages too) and the clock starts
 * at start-up, so a board that never hears the bus switches off
 * ORANGEBUS_PWR_TIMEOUT_MS after starting. */
static uint32_t bus_idle_ms(const power_manager_t *pm, uint32_t now)
{
    return now - ibus_get_last_rx_byte_ms(pm->d.ibus);
}

/* One attempt to switch the board off. */
static void power_off(power_manager_t *pm, bool forced)
{
    pm->offAttempts++;
    pm->totalAttempts++;
    /* Attempts repeat every 2 s while the board stays on (for example on USB
     * power on the bench), so only the first and every 30th go in the log. */
    if (pm->offAttempts % 30 == 1) {
        ESP_LOGW(TAG, "Powering off (%s, attempt %lu)",
            forced ? "forced from CLI" : "no I-BUS byte for 61 s",
            (unsigned long)pm->offAttempts);
    }
    /* Let a message that is being sent finish first. */
    uart_wait_tx_done(ORANGEBUS_IBUS_UART_NUM, pdMS_TO_TICKS(100));
    pwr_hold_assert(pm);
    pm->state = PM_POWER_OFF;
}

/* Back to normal operation after a switch-off that did not work. */
static void power_on(power_manager_t *pm)
{
    pwr_hold_release(pm);
    pm->state = PM_POWER_ON;
}

/* The switch-off rule.
 * Once the bus has been quiet long enough, it takes
 * turns pulling EN low (switch off) and letting it go again. That way, if a
 * switch-off did not work (the bus woke up at that moment, the chip only
 * went silent, or the board runs on USB power), it is tried again every
 * 2 seconds. */
static void run_policy(power_manager_t *pm, uint32_t now, bool forced)
{
    if (forced) {
        /* Test command from the console: switch off now, whatever the
         * settings. Undone a second later unless the bus really is quiet and
         * switching off is enabled. */
        if (pm->state == PM_POWER_ON) power_off(pm, true);
        return;
    }
    if (!ibus_config_get(pm->d.config, "pwr_gate") || ibus_is_debug_mode(pm->d.ibus)) {
        /* Switching off is disabled in the settings, or the I-BUS is in
         * debug mode (nothing is being read, so "the bus is quiet" means
         * nothing). Never stay switched off. */
        if (pm->state == PM_POWER_OFF) power_on(pm);
        pm->offAttempts = 0;
        return;
    }

    if (bus_idle_ms(pm, now) >= ORANGEBUS_PWR_TIMEOUT_MS) {
        if (pm->state == PM_POWER_ON) {
            power_off(pm, false);
        } else {
            /* Let EN go high again, so next second it can be pulled low
             * once more for another try. */
            power_on(pm);
        }
    } else if (pm->state == PM_POWER_OFF) {
        /* The bus became active before the power went off. Unlike BlueBus
         * (which shuts its serial port and hears nothing more), we keep
         * listening, so we notice this. Go back to normal operation,
         * otherwise the line driver chip would stay unable to send. */
        ESP_LOGW(TAG, "I-BUS active again, power-off cancelled");
        power_on(pm);
        pm->offAttempts = 0;
    } else {
        pm->offAttempts = 0;
    }
}

/* Called every 100 ms; runs the rule once a second, or at once if a switch-off
 * was requested. */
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

/* Asks for a switch-off at the next check (test command). */
void power_manager_request_off(power_manager_t *pm)
{
    if (pm && pm->state == PM_POWER_ON) pm->forceOff = true;
}

/* Writes the power state to the log. */
void power_manager_print_status(const power_manager_t *pm)
{
    char status[128];
    power_manager_format_status(pm, status, sizeof(status));
    ESP_LOGI(TAG, "%s", status);
}

/* Writes the power state as one line of text. */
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
