/* Scrolling display text (CD53 / MIR): window sequence, hold times, refresh
 * of short text, the leading-space workaround and repeat-after-overwrite. */
#include "test.h"

#include "ibus_protocol.h"
#include "ui_scroll.h"

static void short_text_is_refreshed_every_10s(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    CHECK(ui_scroll_set_text(&s, "Bluetooth"));
    CHECK(ui_scroll_poll(&s, 0, out));
    CHECK_STR("Bluetooth", out);
    CHECK(!ui_scroll_poll(&s, 100, out));
    CHECK(!ui_scroll_poll(&s, UI_SCROLL_REFRESH_MS - 1, out));
    CHECK(ui_scroll_poll(&s, UI_SCROLL_REFRESH_MS, out));
    CHECK_STR("Bluetooth", out);
}

static void long_text_scrolls_with_holds(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO"); /* 15 chars, 5 windows */
    uint32_t t = 0;

    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("ABCDEFGHIJK", out);
    /* The first window holds for 2.5 s. */
    CHECK(!ui_scroll_poll(&s, t + UI_SCROLL_START_HOLD_MS - 1, out));
    t += UI_SCROLL_START_HOLD_MS;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("BCDEFGHIJKL", out);
    t += UI_SCROLL_STEP_MS;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("CDEFGHIJKLM", out);
    t += UI_SCROLL_STEP_MS;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("DEFGHIJKLMN", out);
    t += UI_SCROLL_STEP_MS;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("EFGHIJKLMNO", out);
    /* The last window holds for 1 s, then it starts over. */
    CHECK(!ui_scroll_poll(&s, t + UI_SCROLL_END_HOLD_MS - 1, out));
    t += UI_SCROLL_END_HOLD_MS;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("ABCDEFGHIJK", out);
}

static void text_exactly_display_width_does_not_scroll(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJK");
    CHECK(ui_scroll_poll(&s, 0, out));
    CHECK_STR("ABCDEFGHIJK", out);
    CHECK(!ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out));
}

static void leading_space_becomes_visible_blank(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 5);
    ui_scroll_set_text(&s, "AB CDEFG");
    uint32_t t = 0;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("AB CD", out);
    t += UI_SCROLL_START_HOLD_MS;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_STR("B CDE", out);
    t += UI_SCROLL_STEP_MS;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK_EQ((uint8_t)ORANGEBUS_IBUS_RAD_SPACE_CHAR_ALT, (uint8_t)out[0]);
    CHECK_STR("CDEF", out + 1);
}

static void same_text_keeps_position(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO");
    ui_scroll_poll(&s, 0, out);
    ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out);
    CHECK_STR("BCDEFGHIJKL", out);
    /* AVRCP repeats the same metadata: the scroll must not restart. */
    CHECK(!ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO"));
    CHECK(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + UI_SCROLL_STEP_MS, out));
    CHECK_STR("CDEFGHIJKLM", out);
    /* New text restarts at once. */
    CHECK(ui_scroll_set_text(&s, "New title"));
    CHECK(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + UI_SCROLL_STEP_MS + 1, out));
    CHECK_STR("New title", out);
}

static void repeat_resends_window_on_screen(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO");
    ui_scroll_poll(&s, 0, out);
    ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out);
    CHECK_STR("BCDEFGHIJKL", out);
    /* The radio drew over it: the same window goes out again right away... */
    ui_scroll_repeat(&s);
    CHECK(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + 1, out));
    CHECK_STR("BCDEFGHIJKL", out);
    /* ...and the scroll carries on where it was. */
    CHECK(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + UI_SCROLL_STEP_MS, out));
    CHECK_STR("CDEFGHIJKLM", out);
}

static void restart_goes_back_to_first_window(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "ABCDEFGHIJKLMNO");
    ui_scroll_poll(&s, 0, out);
    ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS, out);
    ui_scroll_restart(&s);
    CHECK(ui_scroll_poll(&s, UI_SCROLL_START_HOLD_MS + 1, out));
    CHECK_STR("ABCDEFGHIJK", out);
}

static void empty_text_sends_nothing(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    CHECK(ui_scroll_is_empty(&s));
    CHECK(!ui_scroll_poll(&s, 0, out));
    ui_scroll_set_text(&s, "x");
    ui_scroll_set_text(&s, "");
    CHECK(ui_scroll_is_empty(&s));
    CHECK(!ui_scroll_poll(&s, 0, out));
}

static void width_and_length_are_capped(void)
{
    ui_scroll_t s;
    ui_scroll_init(&s, 200);
    CHECK_EQ(UI_SCROLL_WIDTH_MAX, s.width);

    char longText[300];
    memset(longText, 'x', sizeof(longText) - 1);
    longText[sizeof(longText) - 1] = '\0';
    ui_scroll_set_text(&s, longText);
    CHECK_EQ(UI_SCROLL_TEXT_MAX - 1, s.length);

    /* Scroll all the way through: no window may run past the text. */
    char out[UI_SCROLL_WIDTH_MAX + 1];
    uint32_t t = 0;
    int windows = 0;
    while (windows < 200) {
        if (ui_scroll_poll(&s, t, out)) {
            CHECK_EQ(UI_SCROLL_WIDTH_MAX, strlen(out));
            windows++;
            if (s.index == 0) break;
        }
        t += 125;
    }
    CHECK_EQ(UI_SCROLL_TEXT_MAX - 1 - UI_SCROLL_WIDTH_MAX + 1, windows);
}

static void clock_wraparound(void)
{
    ui_scroll_t s;
    char out[UI_SCROLL_WIDTH_MAX + 1];
    ui_scroll_init(&s, 11);
    ui_scroll_set_text(&s, "Bluetooth");
    uint32_t t = 0xFFFFFFFFu - 1000;
    CHECK(ui_scroll_poll(&s, t, out));
    CHECK(!ui_scroll_poll(&s, t + 5000, out));
    CHECK(ui_scroll_poll(&s, t + UI_SCROLL_REFRESH_MS, out));
}

void suite_ui_scroll(void)
{
    RUN(short_text_is_refreshed_every_10s);
    RUN(long_text_scrolls_with_holds);
    RUN(text_exactly_display_width_does_not_scroll);
    RUN(leading_space_becomes_visible_blank);
    RUN(same_text_keeps_position);
    RUN(repeat_resends_window_on_screen);
    RUN(restart_goes_back_to_first_window);
    RUN(empty_text_sends_nothing);
    RUN(width_and_length_are_capped);
    RUN(clock_wraparound);
}
