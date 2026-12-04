/* I-BUS transmit side: frame building, checksums, fixed message layouts and
 * the echo check that resends a frame once when its echo never came back. */
#include "test.h"

#include "ibus.h"
#include "ibus_private.h"

static ibus_t *new_bus(void)
{
    ibus_t *ibus = ibus_create(NULL);
    ibus_init(ibus);
    /* Start well past boot so listen-before-talk sees an idle bus. */
    fake_set_ms(1000);
    return ibus;
}

static void crc_matches_known_frames(void)
{
    /* Frames captured from real cars / BlueBus documentation. */
    const uint8_t ignReq[] = {0x18, 0x03, 0x80, 0x10};
    const uint8_t radPing[] = {0x68, 0x03, 0x18, 0x01};
    const uint8_t cdcAnnounce[] = {0x18, 0x04, 0xFF, 0x02, 0x01};
    CHECK_EQ(0x8B, ibus_crc(ignReq, sizeof(ignReq)));
    CHECK_EQ(0x72, ibus_crc(radPing, sizeof(radPing)));
    CHECK_EQ(0xE0, ibus_crc(cdcAnnounce, sizeof(cdcAnnounce)));
    CHECK_EQ(0x00, ibus_crc(NULL, 0));
}

static void ignition_request_is_exact_frame(void)
{
    ibus_t *ibus = new_bus();
    ibus_send_ike_ignition_request(ibus);
    CHECK_EQ(1, fake_tx_count());
    CHECK_TX(0, 0x18, 0x03, 0x80, 0x10, 0x8B);
    ibus_destroy(ibus);
}

static void module_announce_is_exact_frame(void)
{
    ibus_t *ibus = new_bus();
    ibus_send_module_status(ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_LOC,
                            ORANGEBUS_IBUS_MOD_STATUS_ANNOUNCE);
    CHECK_TX(0, 0x18, 0x04, 0xFF, 0x02, 0x01, 0xE0);
    ibus_destroy(ibus);
}

static void packet_length_limits(void)
{
    ibus_t *ibus = new_bus();
    uint8_t data[64] = {0};
    /* 59 data bytes + 5 overhead = 64, the maximum frame. */
    ibus_send_packet(ibus, 0x18, 0x68, 0x39, data, 59);
    CHECK_EQ(1, fake_tx_count());
    uint8_t len = 0;
    const uint8_t *f = fake_tx_frame(0, &len);
    CHECK_EQ(64, len);
    CHECK_EQ(62, f[1]);
    CHECK_EQ(ibus_crc(f, 63), f[63]);
    /* One more does not fit and must not be sent truncated. */
    ibus_send_packet(ibus, 0x18, 0x68, 0x39, data, 60);
    CHECK_EQ(1, fake_tx_count());
    ibus_destroy(ibus);
}

static void cdc_status_layout(void)
{
    ibus_t *ibus = new_bus();
    ibus_send_cdc_status(ibus, ORANGEBUS_IBUS_CDC_STAT_PLAYING, ORANGEBUS_IBUS_CDC_FUNC_PLAYING,
                         ORANGEBUS_IBUS_CDC_DISC_ALL, ORANGEBUS_IBUS_CDC_DISC_NUMBER_VIRTUAL);
    CHECK_FRAME(0, 0x18, 0x0E, 0x68, 0x39, 0x02, 0x89, 0x00, 0x3F, 0x00, 0x07,
                0x01, 0x00, 0x01, 0x01, 0x01);
    ibus_destroy(ibus);
}

static void business_nav_title_is_cut_to_11_chars(void)
{
    ibus_t *ibus = new_bus();
    ibus_send_business_nav_title(ibus, "ABCDEFGHIJKLMNOP");
    CHECK_FRAME(0, 0x68, 0x10, 0x3B, 0x23, 0x40, 0x30,
                'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K');
    ibus_send_business_nav_title(ibus, "");
    CHECK_FRAME(1, 0x68, 0x05, 0x3B, 0x23, 0x40, 0x30);
    ibus_destroy(ibus);
}

static void debug_mode_sends_nothing(void)
{
    ibus_t *ibus = new_bus();
    ibus_set_debug_mode(ibus, true);
    ibus_send_ike_ignition_request(ibus);
    CHECK_EQ(0, fake_tx_count());
    ibus_destroy(ibus);
}

static void echoed_frame_is_not_resent(void)
{
    ibus_t *ibus = new_bus();
    fake_uart_set_loopback(true);
    ibus_send_ike_ignition_request(ibus);
    fake_advance_ms(100);
    ibus_process(ibus);
    fake_advance_ms(1000);
    ibus_process(ibus);
    CHECK_EQ(1, fake_tx_count());
    ibus_rx_stats_t st;
    ibus_get_rx_stats(ibus, &st);
    CHECK_EQ(1, st.echoes);
    CHECK_EQ(0, st.frames);
    ibus_destroy(ibus);
}

static void missing_echo_resends_exactly_once(void)
{
    ibus_t *ibus = new_bus();
    ibus_send_ike_ignition_request(ibus);
    /* Before the settle time the echo may still be on its way. */
    fake_advance_ms(20);
    ibus_process(ibus);
    CHECK_EQ(1, fake_tx_count());
    fake_advance_ms(60);
    ibus_process(ibus);
    CHECK_EQ(2, fake_tx_count());
    CHECK_TX(1, 0x18, 0x03, 0x80, 0x10, 0x8B);
    /* The retry's echo is missing too: give up, never loop. */
    for (int i = 0; i < 10; i++) {
        fake_advance_ms(100);
        ibus_process(ibus);
    }
    CHECK_EQ(2, fake_tx_count());
    ibus_destroy(ibus);
}

static void stale_frame_is_not_resent(void)
{
    ibus_t *ibus = new_bus();
    ibus_send_ike_ignition_request(ibus);
    /* ibus_task did not run for over a second (e.g. debug output): the frame
     * is too old to resend. */
    fake_advance_ms(1500);
    ibus_process(ibus);
    CHECK_EQ(1, fake_tx_count());
    ibus_destroy(ibus);
}

static void burst_of_frames_all_matched(void)
{
    ibus_t *ibus = new_bus();
    fake_uart_set_loopback(true);
    /* A BMBT dashboard update is about 7 frames before ibus_task reads RX. */
    for (int i = 0; i < 7; i++) {
        char text[8];
        snprintf(text, sizeof(text), "Line %d", i);
        ibus_send_gt_write_index(ibus, (uint8_t)i, text);
    }
    fake_advance_ms(100);
    ibus_process(ibus);
    fake_advance_ms(100);
    ibus_process(ibus);
    CHECK_EQ(7, fake_tx_count());
    ibus_rx_stats_t st;
    ibus_get_rx_stats(ibus, &st);
    CHECK_EQ(7, st.echoes);
    ibus_destroy(ibus);
}

void suite_ibus_tx(void)
{
    RUN(crc_matches_known_frames);
    RUN(ignition_request_is_exact_frame);
    RUN(module_announce_is_exact_frame);
    RUN(packet_length_limits);
    RUN(cdc_status_layout);
    RUN(business_nav_title_is_cut_to_11_chars);
    RUN(debug_mode_sends_nothing);
    RUN(echoed_frame_is_not_resent);
    RUN(missing_echo_resends_exactly_once);
    RUN(stale_frame_is_not_resent);
    RUN(burst_of_frames_all_matched);
}
