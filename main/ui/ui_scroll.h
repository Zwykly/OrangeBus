#ifndef UI_SCROLL_H
#define UI_SCROLL_H

#include <stdint.h>
#include <stdbool.h>

/* Scrolling text for one-line displays.
 * Text that is too long for the display scrolls on the CD53 and MIR displays:
 * the start stays still for a moment, then
 * the text moves one character at a time, the end stays still for a moment,
 * and it starts over. The part currently visible is called the "window".
 * Text that fits is sent again every UI_SCROLL_REFRESH_MS, so the radio
 * cannot keep its own text on the display.
*/

#define UI_SCROLL_TEXT_MAX 128    /* longest text kept, including the end marker */
#define UI_SCROLL_WIDTH_MAX 24    /* widest display supported, in characters */

#define UI_SCROLL_STEP_MS 375        /* time per character */
#define UI_SCROLL_START_HOLD_MS 2500 /* the start of the text stays still this long */
#define UI_SCROLL_END_HOLD_MS 1000   /* the end of the text stays still this long */
#define UI_SCROLL_REFRESH_MS 10000   /* text that fits is sent again this often */

typedef struct {
    char text[UI_SCROLL_TEXT_MAX];   /* the full text */
    uint8_t length;     /* its length */
    uint8_t width;      /* how many characters the display shows */
    uint8_t index;      /* where the next window starts in the text */
    uint8_t shownIndex; /* where the window on the display now starts */
    bool due;           /* send the next window at the next check, without waiting */
    bool repeatDue;     /* send the window on the display again at the next check */
    uint32_t nextMs;    /* when the next window is due */
} ui_scroll_t;

/* Prepares an empty scroll for a display `width` characters wide. */
void ui_scroll_init(ui_scroll_t *s, uint8_t width);
/* Replaces the text and starts from the beginning. If the text is the same
 * as before, nothing changes and it returns false. */
bool ui_scroll_set_text(ui_scroll_t *s, const char *text);
/* True if there is no text. */
bool ui_scroll_is_empty(const ui_scroll_t *s);
/* Starts again from the beginning of the text at the next check. */
void ui_scroll_restart(ui_scroll_t *s);
/* Sends the window that is on the display again at the next check, without
 * moving on (used when the radio has written over it). */
void ui_scroll_repeat(ui_scroll_t *s);
/* Puts the window to send now into `out` (which must hold at least
 * width + 1 characters). Returns false if nothing needs sending yet. */
bool ui_scroll_poll(ui_scroll_t *s, uint32_t nowMs, char *out);

#endif
