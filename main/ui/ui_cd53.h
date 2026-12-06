#ifndef UI_CD53_H
#define UI_CD53_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* Track info on the CD53 one-line radio display. */

ui_cd53_t *ui_cd53_create(ibus_t *ibus, ibus_config_t *config);
void ui_cd53_destroy(ui_cd53_t *ui);
esp_err_t ui_cd53_init(ui_cd53_t *ui);
/* Call every 100 ms: sends the text again from time to time. */
void ui_cd53_tick(ui_cd53_t *ui);
/* Shows new text (at most 24 characters fit). */
void ui_cd53_show_title(ui_cd53_t *ui, const char *text);
/* Removes our text from the display. */
void ui_cd53_clear(ui_cd53_t *ui);
void ui_cd53_on_ignition(ui_cd53_t *ui, bool on);
/* Switches this display driver on or off (only one is on at a time). */
void ui_cd53_set_active(ui_cd53_t *ui, bool active);

#endif
