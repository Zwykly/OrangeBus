#ifndef UI_MIR_H
#define UI_MIR_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* Track info on the MIR display of the Business navigation radio. Long text
 * scrolls. */

ui_mir_t *ui_mir_create(ibus_t *ibus, ibus_config_t *config);
void ui_mir_destroy(ui_mir_t *ui);
esp_err_t ui_mir_init(ui_mir_t *ui);
/* Call every 100 ms: moves the scrolling text on. */
void ui_mir_tick(ui_mir_t *ui);
/* Shows new track info (the full text; it scrolls if too long). */
void ui_mir_show_title(ui_mir_t *ui, const char *text);
/* Removes our text from the display. */
void ui_mir_clear(ui_mir_t *ui);
void ui_mir_on_ignition(ui_mir_t *ui, bool on);
/* Switches this display driver on or off (only one is on at a time). */
void ui_mir_set_active(ui_mir_t *ui, bool active);
/* The radio switched to or away from the CD source (CD changer start or
 * stop command). */
void ui_mir_on_cdc_start(ui_mir_t *ui);
void ui_mir_on_cdc_stop(ui_mir_t *ui);
/* The radio wrote its own CD text on the display (radio -> GT, 0x23 C4). */
void ui_mir_on_radio_text(ui_mir_t *ui);
/* Who owns the screen (navigation message 0x45): true = the navigation,
 * false = the radio. */
void ui_mir_on_screen_mode(ui_mir_t *ui, bool gtHasScreen);

#endif
