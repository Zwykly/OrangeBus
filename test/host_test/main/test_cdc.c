/* Tests for the pretend CD changer: the answer to every radio command, when
 * it announces itself and repeats its status, and that it stays silent
 * with the ignition off. */
#include "test_support.h"
#include "unity_fixture.h"

#include "cdc.h"
#include "ibus.h"

TEST_GROUP(cdc);

TEST_SETUP(cdc)
{
    test_support_setup();
}

TEST_TEAR_DOWN(cdc)
{
    test_support_teardown();
}

typedef struct {
    ibus_t *ibus;
    cdc_t *cdc;
} rig_t;

static rig_t new_rig(uint8_t uiMode)
{
    rig_t r;
    test_config_set("ui_mode", uiMode);
    r.ibus = ibus_create(NULL);
    ibus_init(r.ibus);
    test_set_ms(1000);
    r.cdc = cdc_create(r.ibus, NULL);
    cdc_init(r.cdc);
    return r;
}

static void free_rig(rig_t *r)
{
    cdc_destroy(r->cdc);
    ibus_destroy(r->ibus);
}

/* Sends a radio command and returns the index of the reply frame. */
static int request(rig_t *r, uint8_t command, uint8_t argument)
{
    const uint8_t data[] = {command, argument};
    int before = test_tx_count();
    cdc_on_request(r->cdc, data, sizeof(data));
    return before;
}

/* Status reply for a non-navigation radio: 6 discs, virtual disc 7. */
#define ASSERT_STATUS(index, status, function) \
    ASSERT_FRAME((index), 0x18, 0x0E, 0x68, 0x39, (status), (uint8_t)((function) | 0x80), \
                0x00, 0x3F, 0x00, 0x07, 0x01, 0x00, 0x01, 0x01, 0x01)

TEST(cdc, status_poll_after_boot_reports_stopped)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    TEST_ASSERT_EQUAL_INT(i + 1, test_tx_count());
    ASSERT_STATUS(i, 0x00, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    TEST_ASSERT_TRUE(!cdc_is_playing(r.cdc));
    free_rig(&r);
}

TEST(cdc, play_pause_stop)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    ASSERT_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    TEST_ASSERT_TRUE(cdc_is_playing(r.cdc));
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    ASSERT_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);

    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING, 0x00);
    ASSERT_STATUS(i, 0x01, ORANGEBUS_IBUS_CDC_FUNC_PAUSE);
    TEST_ASSERT_TRUE(!cdc_is_playing(r.cdc));
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    ASSERT_STATUS(i, 0x01, ORANGEBUS_IBUS_CDC_FUNC_PAUSE);

    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING, 0x00);
    ASSERT_STATUS(i, 0x00, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    TEST_ASSERT_TRUE(!cdc_is_playing(r.cdc));
    free_rig(&r);
}

TEST(cdc, track_change_keeps_playing)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK, ORANGEBUS_IBUS_CDC_TRACK_NEXT);
    ASSERT_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL, 0x01);
    ASSERT_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    TEST_ASSERT_TRUE(cdc_is_playing(r.cdc));
    free_rig(&r);
}

TEST(cdc, random_and_scan_modes)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE, 0x01);
    ASSERT_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_RANDOM_MODE);
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE, 0x00);
    ASSERT_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_SCAN, 0x01);
    ASSERT_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_SCAN_MODE);
    /* The mode is only reported back, playback state is unchanged. */
    TEST_ASSERT_TRUE(cdc_is_playing(r.cdc));
    free_rig(&r);
}

TEST(cdc, unknown_command_is_echoed_as_status)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    int i = request(&r, 0x55, 0x00);
    ASSERT_STATUS(i, 0x55, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    free_rig(&r);
}

TEST(cdc, navigation_radio_gets_one_disc)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_BMBT);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    ASSERT_FRAME(i, 0x18, 0x0E, 0x68, 0x39, 0x00, 0x82, 0x00, 0x01, 0x00, 0x01,
                0x01, 0x00, 0x01, 0x01, 0x01);
    free_rig(&r);
}

TEST(cdc, empty_request_is_ignored)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    const uint8_t data[] = {0x00};
    cdc_on_request(r.cdc, data, 0);
    cdc_on_request(r.cdc, NULL, 1);
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    free_rig(&r);
}

TEST(cdc, ignition_on_announces)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TX(0, 0x18, 0x04, 0xFF, 0x02, 0x01, 0xE0);
    /* Already on: no second announce. */
    cdc_on_ignition(r.cdc, true);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    free_rig(&r);
}

TEST(cdc, silent_with_ignition_off)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_BMBT);
    for (int i = 0; i < 600; i++) {   /* one minute of 100 ms ticks */
        test_advance_ms(100);
        cdc_tick(r.cdc);
    }
    cdc_set_playing(r.cdc, true);
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    free_rig(&r);
}

TEST(cdc, reannounce_after_21s_without_radio)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    test_tx_clear();
    /* A ping at 15 s restarts the 21 s timer. */
    for (int i = 0; i < 150; i++) { test_advance_ms(100); cdc_tick(r.cdc); }
    cdc_on_ping(r.cdc);
    for (int i = 0; i < 209; i++) { test_advance_ms(100); cdc_tick(r.cdc); }
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    test_advance_ms(100);
    cdc_tick(r.cdc);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TX(0, 0x18, 0x04, 0xFF, 0x02, 0x01, 0xE0);
    free_rig(&r);
}

TEST(cdc, navigation_status_refresh_every_20s)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_BMBT);
    cdc_on_ignition(r.cdc, true);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    test_tx_clear();
    /* Keep pinging so only the status refresh can transmit. */
    for (int i = 0; i < 199; i++) {
        test_advance_ms(100);
        cdc_on_ping(r.cdc);
        cdc_tick(r.cdc);
    }
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    test_advance_ms(100);
    cdc_on_ping(r.cdc);
    cdc_tick(r.cdc);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_FRAME(0, 0x18, 0x0E, 0x68, 0x39, 0x02, 0x89, 0x00, 0x01, 0x00, 0x01,
                0x01, 0x00, 0x01, 0x01, 0x01);
    free_rig(&r);
}

TEST(cdc, ignition_off_forgets_playback)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    TEST_ASSERT_TRUE(cdc_is_playing(r.cdc));
    cdc_on_ignition(r.cdc, false);
    TEST_ASSERT_TRUE(!cdc_is_playing(r.cdc));
    TEST_ASSERT_TRUE(!cdc_is_ignition_on(r.cdc));
    free_rig(&r);
}

TEST(cdc, local_play_tells_the_radio)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    test_tx_clear();
    cdc_set_playing(r.cdc, true);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_STATUS(0, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    cdc_set_playing(r.cdc, false);
    ASSERT_STATUS(1, 0x00, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    free_rig(&r);
}

TEST_GROUP_RUNNER(cdc)
{
    RUN_TEST_CASE(cdc, status_poll_after_boot_reports_stopped);
    RUN_TEST_CASE(cdc, play_pause_stop);
    RUN_TEST_CASE(cdc, track_change_keeps_playing);
    RUN_TEST_CASE(cdc, random_and_scan_modes);
    RUN_TEST_CASE(cdc, unknown_command_is_echoed_as_status);
    RUN_TEST_CASE(cdc, navigation_radio_gets_one_disc);
    RUN_TEST_CASE(cdc, empty_request_is_ignored);
    RUN_TEST_CASE(cdc, ignition_on_announces);
    RUN_TEST_CASE(cdc, silent_with_ignition_off);
    RUN_TEST_CASE(cdc, reannounce_after_21s_without_radio);
    RUN_TEST_CASE(cdc, navigation_status_refresh_every_20s);
    RUN_TEST_CASE(cdc, ignition_off_forgets_playback);
    RUN_TEST_CASE(cdc, local_play_tells_the_radio);
}
