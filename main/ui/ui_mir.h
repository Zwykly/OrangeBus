#ifndef UI_MIR_H
#define UI_MIR_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

ui_mir_t *ui_mir_create(ibus_t *ibus, ibus_config_t *config);
void ui_mir_destroy(ui_mir_t *ui);
esp_err_t ui_mir_init(ui_mir_t *ui);
void ui_mir_tick(ui_mir_t *ui);
void ui_mir_show_title(ui_mir_t *ui, const char *text);
void ui_mir_clear(ui_mir_t *ui);
void ui_mir_on_ignition(ui_mir_t *ui, bool on);
void ui_mir_set_active(ui_mir_t *ui, bool active);
/* Radio switched to / away from the CD source (CDC start / stop command). */
void ui_mir_on_cdc_start(ui_mir_t *ui);
void ui_mir_on_cdc_stop(ui_mir_t *ui);
/* The radio wrote its own CD text (RAD -> GT 0x23 C4). */
void ui_mir_on_radio_text(ui_mir_t *ui);
/* GT 0x45 screen owner: true = navigation, false = radio. */
void ui_mir_on_screen_mode(ui_mir_t *ui, bool gtHasScreen);

#endif
