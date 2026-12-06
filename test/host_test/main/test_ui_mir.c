/* Tests for the MIR (Business navigation) display: when we may write to
 * it, replacing the radio's own CD text, giving the screen up to the
 * navigation, and clearing it when the ignition goes off. */
#include "test_support.h"
#include "unity_fixture.h"

#include "ibus.h"
#include "ui_mir.h"
#include "ui_scroll.h"

TEST_GROUP(ui_mir);

TEST_SETUP(ui_mir)
{
    test_support_setup();
}

TEST_TEAR_DOWN(ui_mir)
{
    test_support_teardown();
}

typedef struct {
    ibus_t *ibus;
    ui_mir_t *ui;
} rig_t;

static rig_t new_rig(void)
{
    rig_t r;
    r.ibus = ibus_create(NULL);
    ibus_init(r.ibus);
    test_set_ms(1000);
    r.ui = ui_mir_create(r.ibus, NULL);
    ui_mir_init(r.ui);
    ui_mir_set_active(r.ui, true);
    ui_mir_on_ignition(r.ui, true);
    return r;
}

static void free_rig(rig_t *r)
{
    ui_mir_destroy(r->ui);
    ibus_destroy(r->ibus);
}

static void run_ms(rig_t *r, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 100) {
        test_advance_ms(100);
        ui_mir_tick(r->ui);
    }
}

/* Asserts TX frame `index` is a RAD -> GT 0x23 title, layout 40 30, with `text`. */
static void assert_title(int index, const char *text, int line)
{
    uint8_t body[64];
    uint8_t n = 0;
    size_t len = strlen(text);
    body[n++] = 0x68;
    body[n++] = (uint8_t)(len + 5);
    body[n++] = 0x3B;
    body[n++] = 0x23;
    body[n++] = 0x40;
    body[n++] = 0x30;
    memcpy(body + n, text, len);
    n += (uint8_t)len;
    test_assert_tx_crc(index, body, n, line);
}

#define ASSERT_TITLE(index, text) assert_title((index), (text), __LINE__)

TEST(ui_mir, silent_until_radio_is_on_cd)
{
    rig_t r = new_rig();
    ui_mir_show_title(r.ui, "Song");
    run_ms(&r, 15000);
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    /* The radio switches to CD: our text replaces its "CD 7-.." at once. */
    ui_mir_on_cdc_start(r.ui);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TITLE(0, "Song");
    free_rig(&r);
}

TEST(ui_mir, default_text_before_metadata)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    ASSERT_TITLE(0, "Bluetooth");
    free_rig(&r);
}

TEST(ui_mir, long_title_scrolls)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    test_tx_clear();
    ui_mir_show_title(r.ui, "Artist - Song");
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TITLE(0, "Artist - So");
    run_ms(&r, UI_SCROLL_START_HOLD_MS);
    TEST_ASSERT_EQUAL_INT(2, test_tx_count());
    ASSERT_TITLE(1, "rtist - Son");
    run_ms(&r, UI_SCROLL_STEP_MS + 100);
    TEST_ASSERT_EQUAL_INT(3, test_tx_count());
    ASSERT_TITLE(2, "tist - Song");
    free_rig(&r);
}

TEST(ui_mir, radio_text_is_overwritten_at_once)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    ui_mir_show_title(r.ui, "Artist - Song");
    run_ms(&r, UI_SCROLL_START_HOLD_MS);
    test_tx_clear();
    ui_mir_on_radio_text(r.ui);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TITLE(0, "rtist - Son");
    free_rig(&r);
}

TEST(ui_mir, navigation_owns_the_screen)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    test_tx_clear();
    ui_mir_on_screen_mode(r.ui, true);
    ui_mir_show_title(r.ui, "Hidden");
    ui_mir_on_radio_text(r.ui);
    run_ms(&r, 15000);
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    /* Screen back to the radio: the current text goes out again. */
    ui_mir_on_screen_mode(r.ui, false);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TITLE(0, "Hidden");
    free_rig(&r);
}

TEST(ui_mir, ignition_off_blanks_once)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    test_tx_clear();
    ui_mir_on_ignition(r.ui, false);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TITLE(0, "");
    run_ms(&r, 15000);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    /* Ignition back on: wait for the radio to select CD again. */
    ui_mir_on_ignition(r.ui, true);
    run_ms(&r, 15000);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ui_mir_on_cdc_start(r.ui);
    TEST_ASSERT_EQUAL_INT(2, test_tx_count());
    ASSERT_TITLE(1, "Bluetooth");
    free_rig(&r);
}

TEST(ui_mir, cd_stop_hands_screen_back_to_radio)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    ui_mir_on_cdc_stop(r.ui);
    test_tx_clear();
    ui_mir_show_title(r.ui, "Next song");
    run_ms(&r, 15000);
    TEST_ASSERT_EQUAL_INT(0, test_tx_count());
    free_rig(&r);
}

TEST(ui_mir, short_text_refreshed_every_10s)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    run_ms(&r, 9900);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    run_ms(&r, 200);
    TEST_ASSERT_EQUAL_INT(2, test_tx_count());
    ASSERT_TITLE(1, "Bluetooth");
    free_rig(&r);
}

TEST(ui_mir, deactivating_clears_display)
{
    rig_t r = new_rig();
    ui_mir_on_cdc_start(r.ui);
    test_tx_clear();
    ui_mir_set_active(r.ui, false);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    ASSERT_TITLE(0, "");
    run_ms(&r, 15000);
    TEST_ASSERT_EQUAL_INT(1, test_tx_count());
    free_rig(&r);
}

TEST_GROUP_RUNNER(ui_mir)
{
    RUN_TEST_CASE(ui_mir, silent_until_radio_is_on_cd);
    RUN_TEST_CASE(ui_mir, default_text_before_metadata);
    RUN_TEST_CASE(ui_mir, long_title_scrolls);
    RUN_TEST_CASE(ui_mir, radio_text_is_overwritten_at_once);
    RUN_TEST_CASE(ui_mir, navigation_owns_the_screen);
    RUN_TEST_CASE(ui_mir, ignition_off_blanks_once);
    RUN_TEST_CASE(ui_mir, cd_stop_hands_screen_back_to_radio);
    RUN_TEST_CASE(ui_mir, short_text_refreshed_every_10s);
    RUN_TEST_CASE(ui_mir, deactivating_clears_display);
}
