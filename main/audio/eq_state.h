#ifndef EQ_STATE_H
#define EQ_STATE_H

/* Remembers the current equalizer settings across power-off: the five
 * bands, whether it is on, and the name of the preset in use.
 *
 * Every 2 seconds it looks at the equalizer, and saves to flash only once
 * a change has stayed the same for one whole check. So dragging a slider
 * in the app (dozens of changes per second) costs one flash write at the
 * end instead of one per change; this spares the flash, which wears out
 * after many writes.
 *
 * Named presets are still saved and loaded by eq_processor.c; this part
 * only lists and deletes them. */

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "eq_processor.h"

/* Longest preset name accepted. (Each preset is stored under "p_<name>",
 * and flash storage names are limited to 15 characters.) */
#define EQ_STATE_NAME_MAX 12

typedef struct eq_state_t eq_state_t;

/* Creates the settings memory for the given equalizer. Returns NULL if
 * there is not enough memory. */
eq_state_t *eq_state_create(eq_processor_t *eq);

/* Puts the saved settings back into the equalizer (call once, after
 * eq_processor_init) and starts the regular check that saves changes. */
esp_err_t eq_state_restore_and_start(eq_state_t *st);

/* Name of the preset in use; "" means the bands were changed by hand. */
void eq_state_get_name(eq_state_t *st, char *out, size_t outSize);
void eq_state_set_name(eq_state_t *st, const char *name);

/* True if a preset name is allowed: 1 to EQ_STATE_NAME_MAX characters, only
 * letters, digits, space and _ + . - . (Characters like , = : are not
 * allowed, because they separate values in the replies to the app.) */
bool eq_state_name_valid(const char *name);

/* Writes "name1,name2,..." with every preset saved on the device. */
void eq_state_list_presets(char *out, size_t outSize);
/* Deletes a saved preset. */
esp_err_t eq_state_delete_preset(const char *name);

#endif
