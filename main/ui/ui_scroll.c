/*
 * Scrolling text for one-line displays - see ui_scroll.h.
 */

#include "ui_scroll.h"
#include <string.h>
#include "ibus_protocol.h"

void ui_scroll_init(ui_scroll_t *s, uint8_t width)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->width = (width > UI_SCROLL_WIDTH_MAX) ? UI_SCROLL_WIDTH_MAX : width;
}

bool ui_scroll_set_text(ui_scroll_t *s, const char *text)
{
    if (!s || !text) return false;
    if (strncmp(s->text, text, sizeof(s->text) - 1) == 0) return false;
    strncpy(s->text, text, sizeof(s->text) - 1);
    s->text[sizeof(s->text) - 1] = '\0';
    s->length = (uint8_t)strlen(s->text);
    ui_scroll_restart(s);
    return true;
}

bool ui_scroll_is_empty(const ui_scroll_t *s)
{
    return !s || s->length == 0;
}

void ui_scroll_restart(ui_scroll_t *s)
{
    if (!s) return;
    s->index = 0;
    s->shownIndex = 0;
    s->due = true;
    s->repeatDue = false;
}

void ui_scroll_repeat(ui_scroll_t *s)
{
    if (s) s->repeatDue = true;
}

/* Copies the part of the text that starts at `index` and fits on the
 * display into `out`. */
static void copy_window(const ui_scroll_t *s, uint8_t index, char *out)
{
    uint8_t len = s->length - index;
    if (len > s->width) len = s->width;
    memcpy(out, &s->text[index], len);
    out[len] = '\0';
    /* The radio drops a space at the start of a line, so use a character
     * it shows as a blank instead. */
    if (out[0] == ' ') out[0] = (char)ORANGEBUS_IBUS_RAD_SPACE_CHAR_ALT;
}

/* Called regularly. Decides whether a new window is due and, if so, which
 * one, then works out when the next one is due. */
bool ui_scroll_poll(ui_scroll_t *s, uint32_t nowMs, char *out)
{
    if (!s || !out || s->length == 0) return false;

    /* The radio wrote over our text: send the same window again. */
    if (s->repeatDue && !s->due) {
        s->repeatDue = false;
        copy_window(s, s->shownIndex, out);
        return true;
    }
    if (!s->due && (int32_t)(nowMs - s->nextMs) < 0) return false;
    s->due = false;
    s->repeatDue = false;

    /* The whole text fits: show it and send it again later. */
    if (s->length <= s->width) {
        s->index = 0;
        s->shownIndex = 0;
        copy_window(s, 0, out);
        s->nextMs = nowMs + UI_SCROLL_REFRESH_MS;
        return true;
    }

    /* Too long: show the next window. At the end, hold it and then start
     * over; at the start, hold it longer; otherwise move on one character. */
    s->shownIndex = s->index;
    copy_window(s, s->index, out);
    if (s->index + s->width >= s->length) {
        s->index = 0;
        s->nextMs = nowMs + UI_SCROLL_END_HOLD_MS;
    } else {
        s->nextMs = nowMs + ((s->index == 0) ? UI_SCROLL_START_HOLD_MS : UI_SCROLL_STEP_MS);
        s->index++;
    }
    return true;
}
