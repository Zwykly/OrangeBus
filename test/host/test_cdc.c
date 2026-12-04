/* CD changer emulator: the status reply to every radio command, announce and
 * refresh timing, and that nothing is sent with the ignition off. */
#include "test.h"

#include "cdc.h"
#include "ibus.h"

typedef struct {
    ibus_t *ibus;
    cdc_t *cdc;
} rig_t;

static rig_t new_rig(uint8_t uiMode)
{
    rig_t r;
    fake_config_set("ui_mode", uiMode);
    r.ibus = ibus_create(NULL);
    ibus_init(r.ibus);
    fake_set_ms(1000);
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
    int before = fake_tx_count();
    cdc_on_request(r->cdc, data, sizeof(data));
    return before;
}

/* Status reply for a non-navigation radio: 6 discs, virtual disc 7. */
#define CHECK_STATUS(index, status, function) \
    CHECK_FRAME((index), 0x18, 0x0E, 0x68, 0x39, (status), (uint8_t)((function) | 0x80), \
                0x00, 0x3F, 0x00, 0x07, 0x01, 0x00, 0x01, 0x01, 0x01)

static void status_poll_after_boot_reports_stopped(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    CHECK_EQ(i + 1, fake_tx_count());
    CHECK_STATUS(i, 0x00, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    CHECK(!cdc_is_playing(r.cdc));
    free_rig(&r);
}

static void play_pause_stop(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    CHECK_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    CHECK(cdc_is_playing(r.cdc));
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    CHECK_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);

    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING, 0x00);
    CHECK_STATUS(i, 0x01, ORANGEBUS_IBUS_CDC_FUNC_PAUSE);
    CHECK(!cdc_is_playing(r.cdc));
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    CHECK_STATUS(i, 0x01, ORANGEBUS_IBUS_CDC_FUNC_PAUSE);

    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING, 0x00);
    CHECK_STATUS(i, 0x00, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    CHECK(!cdc_is_playing(r.cdc));
    free_rig(&r);
}

static void track_change_keeps_playing(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK, ORANGEBUS_IBUS_CDC_TRACK_NEXT);
    CHECK_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL, 0x01);
    CHECK_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    CHECK(cdc_is_playing(r.cdc));
    free_rig(&r);
}

static void random_and_scan_modes(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE, 0x01);
    CHECK_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_RANDOM_MODE);
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE, 0x00);
    CHECK_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    i = request(&r, ORANGEBUS_IBUS_CDC_CMD_SCAN, 0x01);
    CHECK_STATUS(i, 0x02, ORANGEBUS_IBUS_CDC_FUNC_SCAN_MODE);
    /* The mode is only reported back, playback state is unchanged. */
    CHECK(cdc_is_playing(r.cdc));
    free_rig(&r);
}

static void unknown_command_is_echoed_as_status(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    int i = request(&r, 0x55, 0x00);
    CHECK_STATUS(i, 0x55, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    free_rig(&r);
}

static void navigation_radio_gets_one_disc(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_BMBT);
    int i = request(&r, ORANGEBUS_IBUS_CDC_CMD_GET_STATUS, 0x00);
    CHECK_FRAME(i, 0x18, 0x0E, 0x68, 0x39, 0x00, 0x82, 0x00, 0x01, 0x00, 0x01,
                0x01, 0x00, 0x01, 0x01, 0x01);
    free_rig(&r);
}

static void empty_request_is_ignored(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    const uint8_t data[] = {0x00};
    cdc_on_request(r.cdc, data, 0);
    cdc_on_request(r.cdc, NULL, 1);
    CHECK_EQ(0, fake_tx_count());
    free_rig(&r);
}

static void ignition_on_announces(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TX(0, 0x18, 0x04, 0xFF, 0x02, 0x01, 0xE0);
    /* Already on: no second announce. */
    cdc_on_ignition(r.cdc, true);
    CHECK_EQ(1, fake_tx_count());
    free_rig(&r);
}

static void silent_with_ignition_off(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_BMBT);
    for (int i = 0; i < 600; i++) {   /* one minute of 100 ms ticks */
        fake_advance_ms(100);
        cdc_tick(r.cdc);
    }
    cdc_set_playing(r.cdc, true);
    CHECK_EQ(0, fake_tx_count());
    free_rig(&r);
}

static void reannounce_after_21s_without_radio(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    fake_tx_clear();
    /* A ping at 15 s restarts the 21 s timer. */
    for (int i = 0; i < 150; i++) { fake_advance_ms(100); cdc_tick(r.cdc); }
    cdc_on_ping(r.cdc);
    for (int i = 0; i < 209; i++) { fake_advance_ms(100); cdc_tick(r.cdc); }
    CHECK_EQ(0, fake_tx_count());
    fake_advance_ms(100);
    cdc_tick(r.cdc);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TX(0, 0x18, 0x04, 0xFF, 0x02, 0x01, 0xE0);
    free_rig(&r);
}

static void navigation_status_refresh_every_20s(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_BMBT);
    cdc_on_ignition(r.cdc, true);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    fake_tx_clear();
    /* Keep pinging so only the status refresh can transmit. */
    for (int i = 0; i < 199; i++) {
        fake_advance_ms(100);
        cdc_on_ping(r.cdc);
        cdc_tick(r.cdc);
    }
    CHECK_EQ(0, fake_tx_count());
    fake_advance_ms(100);
    cdc_on_ping(r.cdc);
    cdc_tick(r.cdc);
    CHECK_EQ(1, fake_tx_count());
    CHECK_FRAME(0, 0x18, 0x0E, 0x68, 0x39, 0x02, 0x89, 0x00, 0x01, 0x00, 0x01,
                0x01, 0x00, 0x01, 0x01, 0x01);
    free_rig(&r);
}

static void ignition_off_forgets_playback(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    request(&r, ORANGEBUS_IBUS_CDC_CMD_START_PLAYING, 0x00);
    CHECK(cdc_is_playing(r.cdc));
    cdc_on_ignition(r.cdc, false);
    CHECK(!cdc_is_playing(r.cdc));
    CHECK(!cdc_is_ignition_on(r.cdc));
    free_rig(&r);
}

static void local_play_tells_the_radio(void)
{
    rig_t r = new_rig(ORANGEBUS_UI_MODE_MIR);
    cdc_on_ignition(r.cdc, true);
    fake_tx_clear();
    cdc_set_playing(r.cdc, true);
    CHECK_EQ(1, fake_tx_count());
    CHECK_STATUS(0, 0x02, ORANGEBUS_IBUS_CDC_FUNC_PLAYING);
    cdc_set_playing(r.cdc, false);
    CHECK_STATUS(1, 0x00, ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY);
    free_rig(&r);
}

void suite_cdc(void)
{
    RUN(status_poll_after_boot_reports_stopped);
    RUN(play_pause_stop);
    RUN(track_change_keeps_playing);
    RUN(random_and_scan_modes);
    RUN(unknown_command_is_echoed_as_status);
    RUN(navigation_radio_gets_one_disc);
    RUN(empty_request_is_ignored);
    RUN(ignition_on_announces);
    RUN(silent_with_ignition_off);
    RUN(reannounce_after_21s_without_radio);
    RUN(navigation_status_refresh_every_20s);
    RUN(ignition_off_forgets_playback);
    RUN(local_play_tells_the_radio);
}
