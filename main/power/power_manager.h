#ifndef POWER_MANAGER_H
#define POWER_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include "orangebus.h"

/* Switches the whole board off through the ATA663254 (MIKROE-2872 Click) once
 * the car is asleep: ignition off and no foreign I-BUS frame for pwr_idle_s.
 * Any I-BUS traffic wakes the transceiver again and the ESP32 cold-boots. */

typedef struct power_manager_t power_manager_t;

typedef struct {
    ibus_t *ibus;
    ibus_config_t *config;
    cdc_t *cdc;
    comfort_t *comfort;
    a2dp_sink_t *a2dp;
    hfp_client_t *hfp;
    audio_output_t *audio;
} power_manager_deps_t;

power_manager_t *power_manager_create(const power_manager_deps_t *deps);
void power_manager_init(power_manager_t *pm);
/* Call every 100 ms from ibus_task. */
void power_manager_tick(power_manager_t *pm);
/* CLI test hook: skip the policy and try to power off now. */
void power_manager_request_off(power_manager_t *pm);
void power_manager_print_status(const power_manager_t *pm);
/* Same text as power_manager_print_status(); returns snprintf's result. */
int power_manager_format_status(const power_manager_t *pm, char *out, size_t outSize);

#endif
