#ifndef UI_SCROLL_H
#define UI_SCROLL_H

#include <stdint.h>
#include <stdbool.h>

/* Single-line display text that scrolls when it is wider than the display,
 * like the BlueBus CD53/MIR "party" scroll: hold the start, move one
 * character at a time, hold the end, start over. Text that fits is resent
 * every UI_SCROLL_REFRESH_MS so the radio cannot keep its own text up. */

#define UI_SCROLL_TEXT_MAX 128
#define UI_SCROLL_WIDTH_MAX 24

#define UI_SCROLL_STEP_MS 375        /* one character (BlueBus: 3 x 125 ms) */
#define UI_SCROLL_START_HOLD_MS 2500 /* first window stays up this long */
#define UI_SCROLL_END_HOLD_MS 1000   /* last window stays up this long */
#define UI_SCROLL_REFRESH_MS 10000   /* text that fits: resend this often */

typedef struct {
    char text[UI_SCROLL_TEXT_MAX];
    uint8_t length;
    uint8_t width;      /* visible characters */
    uint8_t index;      /* first character of the next window */
    uint8_t shownIndex; /* first character of the window on screen */
    bool due;           /* next window goes out on the next poll */
    bool repeatDue;     /* resend the window on screen on the next poll */
    uint32_t nextMs;
} ui_scroll_t;

void ui_scroll_init(ui_scroll_t *s, uint8_t width);
/* Replaces the text and restarts from its start. Returns false (and keeps
 * the scroll position) when the text is the same. */
bool ui_scroll_set_text(ui_scroll_t *s, const char *text);
bool ui_scroll_is_empty(const ui_scroll_t *s);
/* Restarts from the first window, sent on the next poll. */
void ui_scroll_restart(ui_scroll_t *s);
/* Sends the window that is on screen again on the next poll, without moving
 * the scroll on (the radio drew over it). */
void ui_scroll_repeat(ui_scroll_t *s);
/* Fills out (at least width + 1 bytes) with the window to send now. Returns
 * false when nothing is due. */
bool ui_scroll_poll(ui_scroll_t *s, uint32_t nowMs, char *out);

#endif
