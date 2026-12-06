/* Tests for sending I-BUS messages: building them, the check byte, the
 * exact layout of fixed messages, and sending a message once more if it
 * was not heard back on the bus (which means it was lost).
 *
 * Some example messages come from the documentation of BlueBus by Ted Salmon
 * (https://github.com/tedsalmon/BlueBus). Copyright 2018 Ted Salmon, BlueBus
 * License - see THIRD_PARTY_NOTICES.md. */
#include "test_support.h"
#include "unity_fixture.h"

#include "ibus.h"
#include "ibus_private.h"

TEST_GROUP(ibus_tx);

TEST_SETUP(ibus_tx)
{
    test_support_setup();
}

TEST_TEAR_DOWN(ibus_tx)
{
    test_support_teardown();
}

static ibus_t *new_bus(void)
{
    ibus_t *ibus = ibus_create(NULL);
    ibus_init(ibus);
    /* Start well after power-up, so the bus counts as quiet and we may send
     * (we always wait for a quiet bus before sending). */
    test_set_ms(1000);
    return ibus;
}

TEST(ibus_tx, crc_matches_known_frames)
{
    /* Messages recorded in real cars, or taken from BlueBus's documentation. */
    const uint8_t ignReq[] = {0x18, 0x03, 0x80, 0x10};
    const uint8_t radPing[] = {0x68, 0x03, 0x18, 0x01};
    const uint8_t cdcAnnounce[] = {0x18, 0x04, 0xFF, 0x02, 0x01};
    TEST_ASSERT_EQUAL_INT(0x8B, ibus_crc(ignReq, sizeof(ignReq)));
    TEST_ASSERT_EQUAL_INT(0x72, ibus_crc(radPing, sizeof(radPing)));
    TEST_ASSERT_EQUAL_INT(0xE0, ibus_crc(cdcAnnounce, sizeof(cdcAnnounce)));
    TEST_ASSERT_EQUAL_INT(0x00, ibus_crc(NULL, 0));
}

TEST(ibus_tx, ignition_request_is_exact_frame)
{
    ibus_t *ibus = new_bus();
    ibus_send_ike_ignition_request(ibus);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TX(0, 0x18, 0x03, 0x80, 0x10, 0x8B);
    ibus_destroy(ibus);
}

TEST(ibus_tx, module_announce_is_exact_frame)
{
    ibus_t *ibus = new_bus();
    ibus_send_module_status(ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_LOC,
                            ORANGEBUS_IBUS_MOD_STATUS_ANNOUNCE);
    ASSERT_TX(0, 0x18, 0x04, 0xFF, 0x02, 0x01, 0xE0);
    ibus_destroy(ibus);
}

TEST(ibus_tx, packet_length_limits)
{
    ibus_t *ibus = new_bus();
    uint8_t data[64] = {0};
    /* 59 data bytes + 5 overhead = 64, the maximum frame. */
    ibus_send_packet(ibus, 0x18, 0x68, 0x39, data, 59);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    uint8_t len = 0;
    const uint8_t *f = test_tx_frame(0, &len);
    TEST_ASSERT_EQUAL_INT(64, len);
    TEST_ASSERT_EQUAL_INT(62, f[1]);
    TEST_ASSERT_EQUAL_INT(ibus_crc(f, 63), f[63]);
    /* One more does not fit and must not be sent truncated. */
    ibus_send_packet(ibus, 0x18, 0x68, 0x39, data, 60);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ibus_destroy(ibus);
}

TEST(ibus_tx, cdc_status_layout)
{
    ibus_t *ibus = new_bus();
    ibus_send_cdc_status(ibus, ORANGEBUS_IBUS_CDC_STAT_PLAYING, ORANGEBUS_IBUS_CDC_FUNC_PLAYING,
                         ORANGEBUS_IBUS_CDC_DISC_ALL, ORANGEBUS_IBUS_CDC_DISC_NUMBER_VIRTUAL);
    ASSERT_FRAME(0, 0x18, 0x0E, 0x68, 0x39, 0x02, 0x89, 0x00, 0x3F, 0x00, 0x07,
                0x01, 0x00, 0x01, 0x01, 0x01);
    ibus_destroy(ibus);
}

TEST(ibus_tx, business_nav_title_is_cut_to_11_chars)
{
    ibus_t *ibus = new_bus();
    ibus_send_business_nav_title(ibus, "ABCDEFGHIJKLMNOP");
    ASSERT_FRAME(0, 0x68, 0x10, 0x3B, 0x23, 0x40, 0x30,
                'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K');
    ibus_send_business_nav_title(ibus, "");
    ASSERT_FRAME(1, 0x68, 0x05, 0x3B, 0x23, 0x40, 0x30);
    ibus_destroy(ibus);
}

TEST(ibus_tx, debug_mode_sends_nothing)
{
    ibus_t *ibus = new_bus();
    ibus_set_debug_mode(ibus, true);
    ibus_send_ike_ignition_request(ibus);
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    ibus_destroy(ibus);
}

TEST(ibus_tx, echoed_frame_is_not_resent)
{
    ibus_t *ibus = new_bus();
    test_uart_set_loopback(true);
    ibus_send_ike_ignition_request(ibus);
    test_advance_ms(100);
    ibus_process(ibus);
    test_advance_ms(1000);
    ibus_process(ibus);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ibus_rx_stats_t st;
    ibus_get_rx_stats(ibus, &st);
    TEST_ASSERT_EQUAL_INT(1, st.echoes);
    TEST_ASSERT_EQUAL_INT(0, st.frames);
    ibus_destroy(ibus);
}

TEST(ibus_tx, missing_echo_resends_exactly_once)
{
    ibus_t *ibus = new_bus();
    ibus_send_ike_ignition_request(ibus);
    /* Before the settle time the echo may still be on its way. */
    test_advance_ms(20);
    ibus_process(ibus);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    test_advance_ms(60);
    ibus_process(ibus);
    TEST_ASSERT_EQUAL_INT(2, test_tx_count());
    ASSERT_TX(1, 0x18, 0x03, 0x80, 0x10, 0x8B);
    /* The retry's echo is missing too: give up, never loop. */
    for (int i = 0; i < 10; i++) {
        test_advance_ms(100);
        ibus_process(ibus);
    }
    TEST_ASSERT_EQUAL_INT(2, test_tx_count());
    ibus_destroy(ibus);
}

TEST(ibus_tx, stale_frame_is_not_resent)
{
    ibus_t *ibus = new_bus();
    ibus_send_ike_ignition_request(ibus);
    /* The car loop did not run for over a second (for example because of
     * lots of debug output): the message is too old to send again. */
    test_advance_ms(1500);
    ibus_process(ibus);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ibus_destroy(ibus);
}

TEST(ibus_tx, burst_of_frames_all_matched)
{
    ibus_t *ibus = new_bus();
    test_uart_set_loopback(true);
    /* A full screen update on the BMBT display is about 7 messages sent
     * before the car loop gets to read the bus again. */
    for (int i = 0; i < 7; i++) {
        char text[8];
        snprintf(text, sizeof(text), "Line %d", i);
        ibus_send_gt_write_index(ibus, (uint8_t)i, text);
    }
    test_advance_ms(100);
    ibus_process(ibus);
    test_advance_ms(100);
    ibus_process(ibus);
    TEST_ASSERT_EQUAL_INT(7, test_tx_count());
    ibus_rx_stats_t st;
    ibus_get_rx_stats(ibus, &st);
    TEST_ASSERT_EQUAL_INT(7, st.echoes);
    ibus_destroy(ibus);
}

TEST_GROUP_RUNNER(ibus_tx)
{
    RUN_TEST_CASE(ibus_tx, crc_matches_known_frames);
    RUN_TEST_CASE(ibus_tx, ignition_request_is_exact_frame);
    RUN_TEST_CASE(ibus_tx, module_announce_is_exact_frame);
    RUN_TEST_CASE(ibus_tx, packet_length_limits);
    RUN_TEST_CASE(ibus_tx, cdc_status_layout);
    RUN_TEST_CASE(ibus_tx, business_nav_title_is_cut_to_11_chars);
    RUN_TEST_CASE(ibus_tx, debug_mode_sends_nothing);
    RUN_TEST_CASE(ibus_tx, echoed_frame_is_not_resent);
    RUN_TEST_CASE(ibus_tx, missing_echo_resends_exactly_once);
    RUN_TEST_CASE(ibus_tx, stale_frame_is_not_resent);
    RUN_TEST_CASE(ibus_tx, burst_of_frames_all_matched);
}
