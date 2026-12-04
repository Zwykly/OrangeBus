/* Power manager: switch off after 61 s without an I-BUS byte by pulling the
 * transceiver's EN and TXD low together, retry every 2 s, cancel on traffic. */
#include <stdlib.h>

#include "test.h"

#include "board_config.h"
#include "ibus.h"
#include "power_manager.h"

#define PIN_EN ORANGEBUS_PWR_HOLD
#define PIN_TX ORANGEBUS_IBUS_TX

typedef struct {
    ibus_t *ibus;
    power_manager_t *pm;
} rig_t;

static rig_t new_rig(uint8_t gate)
{
    rig_t r;
    fake_config_set("pwr_gate", gate);
    r.ibus = ibus_create(NULL);
    ibus_init(r.ibus);
    power_manager_deps_t deps = {.ibus = r.ibus, .config = NULL};
    r.pm = power_manager_create(&deps);
    power_manager_init(r.pm);
    return r;
}

static void free_rig(rig_t *r)
{
    free(r->pm);
    ibus_destroy(r->ibus);
}

/* ibus_task calls the power manager every 100 ms. */
static void run_until(rig_t *r, uint32_t ms)
{
    while (fake_ms() < ms) {
        fake_advance_ms(100);
        power_manager_tick(r->pm);
    }
}

static int is_off(void)
{
    return fake_gpio_level(PIN_EN) == 0 && fake_gpio_level(PIN_TX) == 0
        && fake_gpio_is_output(PIN_TX);
}

static void bus_byte(rig_t *r)
{
    const uint8_t b = 0x55;
    fake_uart_feed(&b, 1);
    ibus_process(r->ibus);
}

static void starts_released(void)
{
    rig_t r = new_rig(1);
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    CHECK(fake_gpio_is_output(PIN_EN));
    CHECK(!fake_gpio_is_output(PIN_TX));
    free_rig(&r);
}

static void powers_off_after_61s_of_silence(void)
{
    rig_t r = new_rig(1);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS - 100);
    CHECK(!is_off());
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS);
    CHECK(is_off());
    free_rig(&r);
}

static void retries_every_two_seconds(void)
{
    rig_t r = new_rig(1);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS);
    CHECK(is_off());
    /* Still powered a second later (USB on the bench): release EN, with TXD
     * high and back on the UART... */
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 1000);
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    CHECK_EQ(1, fake_gpio_level(PIN_TX));
    CHECK(!fake_gpio_is_output(PIN_TX));
    /* ...and pull it again the second after. */
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 2000);
    CHECK(is_off());
    free_rig(&r);
}

static void bus_traffic_postpones_power_off(void)
{
    rig_t r = new_rig(1);
    run_until(&r, 30000);
    bus_byte(&r);
    run_until(&r, 30000 + ORANGEBUS_PWR_TIMEOUT_MS - 1000);
    CHECK(!is_off());
    run_until(&r, 30000 + ORANGEBUS_PWR_TIMEOUT_MS);
    CHECK(is_off());
    free_rig(&r);
}

static void bus_traffic_cancels_power_off(void)
{
    rig_t r = new_rig(1);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS);
    CHECK(is_off());
    /* The car woke the bus before the power dropped. */
    bus_byte(&r);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 1000);
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    CHECK(!fake_gpio_is_output(PIN_TX));
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 30000);
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    free_rig(&r);
}

static void gate_disabled_never_powers_off(void)
{
    rig_t r = new_rig(0);
    run_until(&r, 5 * ORANGEBUS_PWR_TIMEOUT_MS);
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    CHECK(!fake_gpio_is_output(PIN_TX));
    free_rig(&r);
}

static void debug_mode_never_powers_off(void)
{
    rig_t r = new_rig(1);
    ibus_set_debug_mode(r.ibus, true);
    run_until(&r, 3 * ORANGEBUS_PWR_TIMEOUT_MS);
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    free_rig(&r);
}

static void cli_request_forces_off_and_recovers(void)
{
    rig_t r = new_rig(0);
    run_until(&r, 5000);
    power_manager_request_off(r.pm);
    fake_advance_ms(100);
    power_manager_tick(r.pm);
    CHECK(is_off());
    /* Gate disabled: the next policy run switches back on. */
    run_until(&r, 7000);
    CHECK_EQ(1, fake_gpio_level(PIN_EN));
    CHECK(!fake_gpio_is_output(PIN_TX));
    free_rig(&r);
}

static void status_text(void)
{
    rig_t r = new_rig(1);
    run_until(&r, 12000);
    char out[128];
    power_manager_format_status(r.pm, out, sizeof(out));
    CHECK_STR("state=ON gate=1 timeout=61s up=12s busIdle=12s offAttempts=0", out);
    free_rig(&r);
}

void suite_power(void)
{
    RUN(starts_released);
    RUN(powers_off_after_61s_of_silence);
    RUN(retries_every_two_seconds);
    RUN(bus_traffic_postpones_power_off);
    RUN(bus_traffic_cancels_power_off);
    RUN(gate_disabled_never_powers_off);
    RUN(debug_mode_never_powers_off);
    RUN(cli_request_forces_off_and_recovers);
    RUN(status_text);
}
