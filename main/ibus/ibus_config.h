/*
 * User settings, saved in flash memory. See ibus_config.c for the list of
 * settings and what each one does.
 */

#ifndef IBUS_CONFIG_H
#define IBUS_CONFIG_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "orangebus.h"

ibus_config_t *ibus_config_create(void);
void ibus_config_destroy(ibus_config_t *cfg);
/* Loads all settings from flash (missing ones get their default value). */
esp_err_t ibus_config_init(ibus_config_t *cfg);
/* Current value of a setting by name (0 for unknown names). */
uint8_t ibus_config_get(ibus_config_t *cfg, const char *key);
/* Changes a setting and saves it to flash. */
void ibus_config_set(ibus_config_t *cfg, const char *key, uint8_t val);
/* True if a setting with this name exists. */
bool ibus_config_has_key(const char *key);
/* Writes every setting as "name=value,name=value,..." and returns the
 * number of characters written. */
int ibus_config_format(ibus_config_t *cfg, char *out, size_t outSize);

#endif
