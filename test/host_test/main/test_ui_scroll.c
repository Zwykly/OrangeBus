/* Tests for scrolling text on the small displays (CD53 / MIR): which part
 * of the text shows when and for how long, repeating short text, the fix
 * for text that starts with a space, and showing our text again after the
 * radio wrote over it. */
#include "test_support.h"
#include "unity_fixture.h"

#include "ibus_protocol.h"
#include "ui_scroll.h"

TEST_GROUP(ui_scroll);

TEST_SETUP(ui_scroll)
{
    test_support_setup();
}

TEST_TEAR_DOWN(ui_scroll)
{
    test_support_teardown();
}

TEST(ui_scroll, short_text_is_refreshed_every_10s)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    TEST_ASSERT_TRUE(ui_scroll_set_text(&s, "Bluetooth"));
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, 0, out));
    TEST_ASSERT_EQUAL_STRING("Bluetooth", out);
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, 100, out));
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, UI_SCROLL_REFRESH_MS - 1, out));
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, UI_SCROLL_REFRESH_MS, out));
    TEST_ASSERT_EQUAL_STRING("Bluetooth", out);
}

TEST(ui_scroll, long_text_scrolls_with_holds)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO"); /* 15 chars, 5 windows */
    uint32_t t = 0;

    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJK", out);
    /* The first window holds for 2.5 s. */
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, t + UI_SCROLL_START_HOLD_MS - 1, out));
    t += UI_SCROLL_START_HOLD_MS;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("BCDEFGHIJKL", out);
    t += UI_SCROLL_STEP_MS;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("CDEFGHIJKLM", out);
    t += UI_SCROLL_STEP_MS;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("DEFGHIJKLMN", out);
    t += UI_SCROLL_STEP_MS;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("EFGHIJKLMNO", out);
    /* The last window holds for 1 s, then it starts over. */
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, t + UI_SCROLL_END_HOLD_MS - 1, out));
    t += UI_SCROLL_END_HOLD_MS;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJK", out);
}

TEST(ui_scroll, text_exactly_display_width_does_not_scroll)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJK");
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, 0, out));
    TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJK", out);
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out));
}

TEST(ui_scroll, leading_space_becomes_visible_blank)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 5);
    ui_scroll_set_text(&s, "AB CDEFG");
    uint32_t t = 0;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("AB CD", out);
    t += UI_SCROLL_START_HOLD_MS;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_STRING("B CDE", out);
    t += UI_SCROLL_STEP_MS;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_EQUAL_INT((uint8_t)ORANGEBUS_IBUS_RAD_SPACE_CHAR_ALT, (uint8_t)out[0]);
    TEST_ASSERT_EQUAL_STRING("CDEF", out + 1);
}

TEST(ui_scroll, same_text_keeps_position)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO");
    ui_scroll_poll(&s, 0, out);
    ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out);
    TEST_ASSERT_EQUAL_STRING("BCDEFGHIJKL", out);
    /* The phone sends the same track info again: the scrolling must not
     * start over. */
    TEST_ASSERT_TRUE(!ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO"));
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + UI_SCROLL_STEP_MS, out));
    TEST_ASSERT_EQUAL_STRING("CDEFGHIJKLM", out);
    /* New text restarts at once. */
    TEST_ASSERT_TRUE(ui_scroll_set_text(&s, "New title"));
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + UI_SCROLL_STEP_MS + 1, out));
    TEST_ASSERT_EQUAL_STRING("New title", out);
}

TEST(ui_scroll, repeat_resends_window_on_screen)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO");
    ui_scroll_poll(&s, 0, out);
    ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out);
    TEST_ASSERT_EQUAL_STRING("BCDEFGHIJKL", out);
    /* The radio drew over it: the same window goes out again right away... */
    ui_scroll_repeat(&s);
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + 1, out));
    TEST_ASSERT_EQUAL_STRING("BCDEFGHIJKL", out);
    /* ...and the scroll carries on where it was. */
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + UI_SCROLL_STEP_MS, out));
    TEST_ASSERT_EQUAL_STRING("CDEFGHIJKLM", out);
}

TEST(ui_scroll, restart_goes_back_to_first_window)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO");
    ui_scroll_poll(&s, 0, out);
    ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out);
    ui_scroll_restart(&s);
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + 1, out));
    TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJK", out);
}

TEST(ui_scroll, empty_text_sends_nothing)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    TEST_ASSERT_TRUE(ui_scroll_is_empty(&s));
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, 0, out));
    ui_scroll_set_text(&s, "x");
    ui_scroll_set_text(&s, "");
    TEST_ASSERT_TRUE(ui_scroll_is_empty(&s));
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, 0, out));
}

TEST(ui_scroll, width_and_length_are_capped)
{
    ui_scroll_t s;
    ui_scroll_init(&s, 200);
    TEST_ASSERT_EQUAL_INT(UI_SCROLL_WIDTH_MAX, s.width);

    char longText[300];
    memset(longText, 'x', sizeof(longText) - 1);
    longText[sizeof(longText) - 1] = '\0';
    ui_scroll_set_text(&s, longText);
    TEST_ASSERT_EQUAL_INT(UI_SCROLL_TEXT_MAX - 1, s.length);

    /* Scroll all the way through: no window may run past the text. */
    char out[UI_SCROLL_WIDTH_MAX + 1];
    uint32_t t = 0;
    int windows = 0;
    while (windows < 200) {
        if (ui_scroll_poll(&s, t, out)) {
            TEST_ASSERT_EQUAL_INT(UI_SCROLL_WIDTH_MAX, strlen(out));
            windows++;
            if (s.index == 0) break;
        }
        t += 125;
    }
    TEST_ASSERT_EQUAL_INT(UI_SCROLL_TEXT_MAX - 1 - UI_SCROLL_WIDTH_MAX + 1, windows);
}

TEST(ui_scroll, clock_wraparound)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "Bluetooth");
    uint32_t t = 0xFFFFFFFFu - 1000;
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t, out));
    TEST_ASSERT_TRUE(!ui_scroll_poll(&s, t + 5000, out));
    TEST_ASSERT_TRUE(ui_scroll_poll(&s, t + UI_SCROLL_REFRESH_MS, out));
}

TEST_GROUP_RUNNER(ui_scroll)
{
    RUN_TEST_CASE(ui_scroll, short_text_is_refreshed_every_10s);
    RUN_TEST_CASE(ui_scroll, long_text_scrolls_with_holds);
    RUN_TEST_CASE(ui_scroll, text_exactly_display_width_does_not_scroll);
    RUN_TEST_CASE(ui_scroll, leading_space_becomes_visible_blank);
    RUN_TEST_CASE(ui_scroll, same_text_keeps_position);
    RUN_TEST_CASE(ui_scroll, repeat_resends_window_on_screen);
    RUN_TEST_CASE(ui_scroll, restart_goes_back_to_first_window);
    RUN_TEST_CASE(ui_scroll, empty_text_sends_nothing);
    RUN_TEST_CASE(ui_scroll, width_and_length_are_capped);
    RUN_TEST_CASE(ui_scroll, clock_wraparound);
}
