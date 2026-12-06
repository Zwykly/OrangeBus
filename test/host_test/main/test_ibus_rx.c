/* Tests for receiving I-BUS messages: putting messages together from the
 * pieces the serial port delivers, recovering after garbled data, giving
 * up on half messages, and what each message makes the device do. */
#include "test_support.h"
#include "unity_fixture.h"

#include "ibus.h"

TEST_GROUP(ibus_rx);

TEST_SETUP(ibus_rx)
{
    test_support_setup();
}

TEST_TEAR_DOWN(ibus_rx)
{
    test_support_teardown();
}

#define MAX_EVENTS 16

typedef struct {
    orangebus_ibus_event_t event;
    uint8_t data[64];
    uint8_t len;
} rx_event_t;

static rx_event_t s_events[MAX_EVENTS];
static int s_eventCount;

static void record(orangebus_ibus_event_t event, const uint8_t *data, uint8_t len)
{
    if (s_eventCount >= MAX_EVENTS) return;
    rx_event_t *e = &s_events[s_eventCount++];
    e->event = event;
    e->len = len;
    if (data && len) memcpy(e->data, data, len);
}

#define RECORDER(evt) \
    static void on_##evt(uint8_t *data, uint8_t len) { record(ORANGEBUS_IBUS_EVT_##evt, data, len); }

RECORDER(FIRST_FRAME)
RECORDER(CDC_REQUEST)
RECORDER(CDC_PING)
RECORDER(MFL_BUTTON)
RECORDER(MFL_VOLUME)
RECORDER(IGNITION_STATUS)
RECORDER(RAD_VOLUME)
RECORDER(RAD_CD_TEXT)
RECORDER(GT_SCREEN_MODE)
RECORDER(DOOR_LOCK)

static ibus_t *new_bus(void)
{
    s_eventCount = 0;
    ibus_t *ibus = ibus_create(NULL);
    ibus_init(ibus);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_FIRST_FRAME, on_FIRST_FRAME);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_CDC_REQUEST, on_CDC_REQUEST);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_CDC_PING, on_CDC_PING);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_MFL_BUTTON, on_MFL_BUTTON);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_MFL_VOLUME, on_MFL_VOLUME);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_IGNITION_STATUS, on_IGNITION_STATUS);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_RAD_VOLUME, on_RAD_VOLUME);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_RAD_CD_TEXT, on_RAD_CD_TEXT);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_GT_SCREEN_MODE, on_GT_SCREEN_MODE);
    ibus_register_callback(ibus, ORANGEBUS_IBUS_EVT_DOOR_LOCK, on_DOOR_LOCK);
    test_set_ms(1000);
    return ibus;
}

/* Counts recorded events of one type (FIRST_FRAME is reported separately). */
static int count_of(orangebus_ibus_event_t event)
{
    int n = 0;
    for (int i = 0; i < s_eventCount; i++) n += s_events[i].event == event;
    return n;
}

static const rx_event_t *last_of(orangebus_ibus_event_t event)
{
    for (int i = s_eventCount - 1; i >= 0; i--) {
        if (s_events[i].event == event) return &s_events[i];
    }
    return NULL;
}

static void feed(ibus_t *ibus, const uint8_t *bytes, size_t len)
{
    test_uart_feed(bytes, len);
    ibus_process(ibus);
}

#define FEED(ibus, ...) do { \
        const uint8_t f_[] = { __VA_ARGS__ }; \
        feed((ibus), f_, sizeof(f_)); \
    } while (0)

static const uint8_t RAD_CDC_PLAY[] = {0x68, 0x05, 0x18, 0x38, 0x03, 0x00, 0x4E};

TEST(ibus_rx, cdc_request_is_dispatched)
{
    ibus_t *ibus = new_bus();
    feed(ibus, RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_FIRST_FRAME));
    const rx_event_t *e = last_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST);
    TEST_ASSERT_TRUE(e != NULL);
    TEST_ASSERT_EQUAL_INT(2, e->len);
    TEST_ASSERT_EQUAL_INT(0x03, e->data[0]);
    TEST_ASSERT_EQUAL_INT(0x00, e->data[1]);
    ibus_destroy(ibus);
}

TEST(ibus_rx, first_frame_event_fires_once)
{
    ibus_t *ibus = new_bus();
    feed(ibus, RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    feed(ibus, RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_FIRST_FRAME));
    TEST_ASSERT_EQUAL_INT(2, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    ibus_destroy(ibus);
}

TEST(ibus_rx, cdc_ping_is_answered_by_driver)
{
    ibus_t *ibus = new_bus();
    FEED(ibus, 0x68, 0x03, 0x18, 0x01, 0x72);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TX(0, 0x18, 0x04, 0x68, 0x02, 0x00, 0x76);
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_CDC_PING));
    ibus_destroy(ibus);
}

TEST(ibus_rx, frame_split_across_reads)
{
    ibus_t *ibus = new_bus();
    feed(ibus, RAD_CDC_PLAY, 3);
    TEST_ASSERT_EQUAL_INT(0, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    test_advance_ms(10);
    feed(ibus, RAD_CDC_PLAY + 3, sizeof(RAD_CDC_PLAY) - 3);
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    ibus_destroy(ibus);
}

TEST(ibus_rx, gap_drops_partial_frame)
{
    ibus_t *ibus = new_bus();
    feed(ibus, RAD_CDC_PLAY, 4);
    test_advance_ms(200);
    /* The tail arriving late is garbage now; a full frame after it still works. */
    feed(ibus, RAD_CDC_PLAY + 4, sizeof(RAD_CDC_PLAY) - 4);
    TEST_ASSERT_EQUAL_INT(0, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    test_advance_ms(200);
    feed(ibus, RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    ibus_rx_stats_t st;
    ibus_get_rx_stats(ibus, &st);
    TEST_ASSERT_TRUE(st.timeouts >= 1);
    ibus_destroy(ibus);
}

TEST(ibus_rx, garbage_before_frame_resyncs)
{
    ibus_t *ibus = new_bus();
    uint8_t buf[32];
    const uint8_t junk[] = {0xFF, 0x00, 0x42, 0x01, 0x99};
    memcpy(buf, junk, sizeof(junk));
    memcpy(buf + sizeof(junk), RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    feed(ibus, buf, sizeof(junk) + sizeof(RAD_CDC_PLAY));
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    ibus_rx_stats_t st;
    ibus_get_rx_stats(ibus, &st);
    TEST_ASSERT_EQUAL_INT(1, st.frames);
    TEST_ASSERT_TRUE(st.badLen + st.badCrc >= 1);
    ibus_destroy(ibus);
}

TEST(ibus_rx, bad_checksum_is_dropped)
{
    ibus_t *ibus = new_bus();
    uint8_t buf[16];
    memcpy(buf, RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    buf[sizeof(RAD_CDC_PLAY) - 1] ^= 0x01;
    feed(ibus, buf, sizeof(RAD_CDC_PLAY));
    TEST_ASSERT_EQUAL_INT(0, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    /* The radio repeats the command after the usual inter-frame pause. */
    test_advance_ms(100);
    feed(ibus, RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    ibus_rx_stats_t st;
    ibus_get_rx_stats(ibus, &st);
    TEST_ASSERT_TRUE(st.badCrc >= 1);
    ibus_destroy(ibus);
}

TEST(ibus_rx, back_to_back_frames)
{
    ibus_t *ibus = new_bus();
    /* MFL voice press then volume up, one UART chunk. */
    FEED(ibus, 0x50, 0x04, 0x68, 0x3B, 0x80, 0x87,
               0x50, 0x04, 0x68, 0x32, 0x11, 0x1F);
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_MFL_BUTTON));
    TEST_ASSERT_EQUAL_INT(0x80, last_of(ORANGEBUS_IBUS_EVT_MFL_BUTTON)->data[0]);
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_MFL_VOLUME));
    TEST_ASSERT_EQUAL_INT(0x11, last_of(ORANGEBUS_IBUS_EVT_MFL_VOLUME)->data[0]);
    ibus_destroy(ibus);
}

TEST(ibus_rx, zero_payload_frame_is_valid)
{
    ibus_t *ibus = new_bus();
    FEED(ibus, 0x80, 0x03, 0xBF, 0x11, 0x2D);
    const rx_event_t *e = last_of(ORANGEBUS_IBUS_EVT_IGNITION_STATUS);
    TEST_ASSERT_TRUE(e != NULL);
    TEST_ASSERT_EQUAL_INT(0, e->len);
    ibus_destroy(ibus);
}

TEST(ibus_rx, radio_volume_only_for_telephone)
{
    ibus_t *ibus = new_bus();
    /* RAD -> TEL volume step counts, RAD -> DSP does not (it is the radio's own). */
    FEED(ibus, 0x68, 0x04, 0xC8, 0x32, 0x11, 0x87);
    FEED(ibus, 0x68, 0x04, 0x6A, 0x32, 0x11, 0x25);
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_RAD_VOLUME));
    ibus_destroy(ibus);
}

TEST(ibus_rx, radio_cd_text_only_for_its_own_layout)
{
    ibus_t *ibus = new_bus();
    /* RAD -> GT 23 C4 "CD" is the radio drawing over us; layout 0x40 is ours. */
    FEED(ibus, 0x68, 0x06, 0x3B, 0x23, 0xC4, 0x43, 0x44, 0xB5);
    FEED(ibus, 0x68, 0x06, 0x3B, 0x23, 0x40, 0x43, 0x44, 0x31);
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_RAD_CD_TEXT));
    ibus_destroy(ibus);
}

TEST(ibus_rx, door_lock_and_screen_mode)
{
    ibus_t *ibus = new_bus();
    FEED(ibus, 0x00, 0x04, 0xBF, 0x72, 0x12, 0xDB);  /* GM key fob: lock, key 2 */
    FEED(ibus, 0x3B, 0x04, 0x80, 0x45, 0x01, 0xFB);  /* GT takes the screen */
    const rx_event_t *lock = last_of(ORANGEBUS_IBUS_EVT_DOOR_LOCK);
    TEST_ASSERT_TRUE(lock != NULL);
    TEST_ASSERT_EQUAL_INT(ORANGEBUS_IBUS_GM_REMOTE_LOCK, ORANGEBUS_IBUS_GM_REMOTE_ACTION(lock->data[0]));
    const rx_event_t *screen = last_of(ORANGEBUS_IBUS_EVT_GT_SCREEN_MODE);
    TEST_ASSERT_TRUE(screen != NULL);
    TEST_ASSERT_EQUAL_INT(0x01, screen->data[0]);
    ibus_destroy(ibus);
}

TEST(ibus_rx, activity_timestamps)
{
    ibus_t *ibus = new_bus();
    uint32_t boot = ibus_get_last_rad_ms(ibus);
    test_set_ms(5000);
    FEED(ibus, 0x50, 0x04, 0x68, 0x3B, 0x80, 0x87);
    TEST_ASSERT_EQUAL_INT(5000, ibus_get_last_rx_ms(ibus));
    TEST_ASSERT_EQUAL_INT(5000, ibus_get_last_rx_byte_ms(ibus));
    TEST_ASSERT_EQUAL_INT(boot, ibus_get_last_rad_ms(ibus));
    test_set_ms(7000);
    feed(ibus, RAD_CDC_PLAY, sizeof(RAD_CDC_PLAY));
    TEST_ASSERT_EQUAL_INT(7000, ibus_get_last_rad_ms(ibus));
    ibus_destroy(ibus);
}

TEST(ibus_rx, injected_frame_is_not_bus_activity)
{
    ibus_t *ibus = new_bus();
    uint32_t before = ibus_get_last_rx_ms(ibus);
    test_set_ms(9000);
    const uint8_t play[] = {0x03, 0x00};
    ibus_inject_packet(ibus, 0x68, 0x18, 0x38, play, sizeof(play));
    TEST_ASSERT_EQUAL_INT(1, count_of(ORANGEBUS_IBUS_EVT_CDC_REQUEST));
    TEST_ASSERT_EQUAL_INT(0, count_of(ORANGEBUS_IBUS_EVT_FIRST_FRAME));
    TEST_ASSERT_EQUAL_INT(before, ibus_get_last_rx_ms(ibus));
    ibus_destroy(ibus);
}

TEST_GROUP_RUNNER(ibus_rx)
{
    RUN_TEST_CASE(ibus_rx, cdc_request_is_dispatched);
    RUN_TEST_CASE(ibus_rx, first_frame_event_fires_once);
    RUN_TEST_CASE(ibus_rx, cdc_ping_is_answered_by_driver);
    RUN_TEST_CASE(ibus_rx, frame_split_across_reads);
    RUN_TEST_CASE(ibus_rx, gap_drops_partial_frame);
    RUN_TEST_CASE(ibus_rx, garbage_before_frame_resyncs);
    RUN_TEST_CASE(ibus_rx, bad_checksum_is_dropped);
    RUN_TEST_CASE(ibus_rx, back_to_back_frames);
    RUN_TEST_CASE(ibus_rx, zero_payload_frame_is_valid);
    RUN_TEST_CASE(ibus_rx, radio_volume_only_for_telephone);
    RUN_TEST_CASE(ibus_rx, radio_cd_text_only_for_its_own_layout);
    RUN_TEST_CASE(ibus_rx, door_lock_and_screen_mode);
    RUN_TEST_CASE(ibus_rx, activity_timestamps);
    RUN_TEST_CASE(ibus_rx, injected_frame_is_not_bus_activity);
}
