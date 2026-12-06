/*
 * Comfort features triggered by the remote key: turn signal flash, second
 * lock command and mirror folding. See comfort.c.
 */

#ifndef COMFORT_H
#define COMFORT_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

comfort_t *comfort_create(ibus_t *ibus, ibus_config_t *config);
void comfort_destroy(comfort_t *c);
esp_err_t comfort_init(comfort_t *c);
/* Call every 100 ms. */
void comfort_tick(comfort_t *c);
void comfort_on_ignition(comfort_t *c, bool on);
/* The car was locked (true) or unlocked (false) with the remote key. */
void comfort_on_door_lock(comfort_t *c, bool locked);
/* "I am here" replies from the body and light modules, used to find out
 * their version. */
void comfort_on_gm_status(comfort_t *c, uint8_t *data, uint8_t len);
void comfort_on_lm_status(comfort_t *c, uint8_t *data, uint8_t len);
/* Flashes the turn signals once, as a test. */
void comfort_send_test_blink(comfort_t *c);
/* True while the turn signals are on or a second lock command is due. */
bool comfort_is_busy(const comfort_t *c);
orangebus_comfort_gm_variant_t comfort_get_gm_variant(const comfort_t *c);
orangebus_comfort_lm_variant_t comfort_get_lm_variant(const comfort_t *c);

#endif
