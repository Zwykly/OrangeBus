#ifndef CDC_H
#define CDC_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "orangebus.h"

/* CD changer emulation (the CD changer's I-BUS address is 0x18).
 * Makes the radio believe a CD changer is fitted, so it switches its audio
 * input to us, and keeps track of what the radio asked the changer to do.
 * Based on BlueBus by Ted Salmon - see cdc.c and THIRD_PARTY_NOTICES.md. */

cdc_t *cdc_create(ibus_t *ibus, ibus_config_t *config);
void cdc_destroy(cdc_t *cdc);
esp_err_t cdc_init(cdc_t *cdc);

/* A command from the radio (0x38 xx): updates the state and answers. */
void cdc_on_request(cdc_t *cdc, const uint8_t *data, uint8_t len);
/* The radio checked we are there (the I-BUS driver has already answered).
 * Restarts the re-announce timer. */
void cdc_on_ping(cdc_t *cdc);
void cdc_on_ignition(cdc_t *cdc, bool ignitionOn);
/* Tells every module "a CD changer has just appeared", so the radio finds
 * us. */
void cdc_announce(cdc_t *cdc);
/* Call every 100 ms: announces us again or refreshes the status when
 * needed, only while the ignition is on. */
void cdc_tick(cdc_t *cdc);

bool cdc_is_playing(const cdc_t *cdc);
/* Starts or stops playback from our side (autoplay, debug app) and tells
 * the radio. */
void cdc_set_playing(cdc_t *cdc, bool playing);
bool cdc_is_ignition_on(const cdc_t *cdc);

#endif
