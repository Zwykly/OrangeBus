/* Tests for the power manager: switch off after 61 s without any I-BUS
 * activity (by pulling the line driver's EN and TXD pins low together),
 * try again every 2 s, and stay on if the car wakes the bus. */
#include <stdlib.h>

#include "test_support.h"
#include "unity_fixture.h"

#include "board_config.h"
#include "ibus.h"
#include "power_manager.h"

TEST_GROUP(power);

TEST_SETUP(power)
{
    test_support_setup();
}

TEST_TEAR_DOWN(power)
{
    test_support_teardown();
}

#define PIN_EN ORANGEBUS_PWR_HOLD
#define PIN_TX ORANGEBUS_IBUS_TX

typedef struct {
    ibus_t *ibus;
    power_manager_t *pm;
} rig_t;

static rig_t new_rig(uint8_t gate)
{
    rig_t r;
    test_config_set("pwr_gate", gate);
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

/* The car loop runs the power manager every 100 ms. */
static void run_until(rig_t *r, uint32_t ms)
{
    while (test_ms() < ms) {
        test_advance_ms(100);
        power_manager_tick(r->pm);
    }
}

static int is_off(void)
{
    return test_gpio_level(PIN_EN) == 0 && test_gpio_level(PIN_TX) == 0
        && test_gpio_is_output(PIN_TX);
}

static void bus_byte(rig_t *r)
{
    const uint8_t b = 0x55;
    test_uart_feed(&b, 1);
    ibus_process(r->ibus);
}

TEST(power, starts_released)
{
    rig_t r = new_rig(1);
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    TEST_ASSERT_TRUE(test_gpio_is_output(PIN_EN));
    TEST_ASSERT_TRUE(!test_gpio_is_output(PIN_TX));
    free_rig(&r);
}

TEST(power, powers_off_after_61s_of_silence)
{
    rig_t r = new_rig(1);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS - 100);
    TEST_ASSERT_TRUE(!is_off());
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS);
    TEST_ASSERT_TRUE(is_off());
    free_rig(&r);
}

TEST(power, retries_every_two_seconds)
{
    rig_t r = new_rig(1);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS);
    TEST_ASSERT_TRUE(is_off());
    /* Still powered a second later (USB on the bench): release EN, with TXD
     * high and back on the UART... */
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 1000);
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_TX));
    TEST_ASSERT_TRUE(!test_gpio_is_output(PIN_TX));
    /* ...and pull it again the second after. */
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 2000);
    TEST_ASSERT_TRUE(is_off());
    free_rig(&r);
}

TEST(power, bus_traffic_postpones_power_off)
{
    rig_t r = new_rig(1);
    run_until(&r, 30000);
    bus_byte(&r);
    run_until(&r, 30000 + ORANGEBUS_PWR_TIMEOUT_MS - 1000);
    TEST_ASSERT_TRUE(!is_off());
    run_until(&r, 30000 + ORANGEBUS_PWR_TIMEOUT_MS);
    TEST_ASSERT_TRUE(is_off());
    free_rig(&r);
}

TEST(power, bus_traffic_cancels_power_off)
{
    rig_t r = new_rig(1);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS);
    TEST_ASSERT_TRUE(is_off());
    /* The car woke the bus before the power dropped. */
    bus_byte(&r);
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 1000);
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    TEST_ASSERT_TRUE(!test_gpio_is_output(PIN_TX));
    run_until(&r, ORANGEBUS_PWR_TIMEOUT_MS + 30000);
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    free_rig(&r);
}

TEST(power, gate_disabled_never_powers_off)
{
    rig_t r = new_rig(0);
    run_until(&r, 5 * ORANGEBUS_PWR_TIMEOUT_MS);
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    TEST_ASSERT_TRUE(!test_gpio_is_output(PIN_TX));
    free_rig(&r);
}

TEST(power, debug_mode_never_powers_off)
{
    rig_t r = new_rig(1);
    ibus_set_debug_mode(r.ibus, true);
    run_until(&r, 3 * ORANGEBUS_PWR_TIMEOUT_MS);
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    free_rig(&r);
}

TEST(power, cli_request_forces_off_and_recovers)
{
    rig_t r = new_rig(0);
    run_until(&r, 5000);
    power_manager_request_off(r.pm);
    test_advance_ms(100);
    power_manager_tick(r.pm);
    TEST_ASSERT_TRUE(is_off());
    /* Gate disabled: the next policy run switches back on. */
    run_until(&r, 7000);
    TEST_ASSERT_EQUAL_INT(1, test_gpio_level(PIN_EN));
    TEST_ASSERT_TRUE(!test_gpio_is_output(PIN_TX));
    free_rig(&r);
}

TEST(power, status_text)
{
    rig_t r = new_rig(1);
    run_until(&r, 12000);
    char out[128];
    power_manager_format_status(r.pm, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("state=ON gate=1 timeout=61s up=12s busIdle=12s offAttempts=0", out);
    free_rig(&r);
}

TEST_GROUP_RUNNER(power)
{
    RUN_TEST_CASE(power, starts_released);
    RUN_TEST_CASE(power, powers_off_after_61s_of_silence);
    RUN_TEST_CASE(power, retries_every_two_seconds);
    RUN_TEST_CASE(power, bus_traffic_postpones_power_off);
    RUN_TEST_CASE(power, bus_traffic_cancels_power_off);
    RUN_TEST_CASE(power, gate_disabled_never_powers_off);
    RUN_TEST_CASE(power, debug_mode_never_powers_off);
    RUN_TEST_CASE(power, cli_request_forces_off_and_recovers);
    RUN_TEST_CASE(power, status_text);
}
