#ifndef POWER_MANAGER_H
#define POWER_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include "orangebus.h"

/* Switches the whole board off through the ATA663254 (MIKROE-2872 Click) with
 * the same rule as BlueBus HandlerTimerPoweroff: no byte on the I-BUS for
 * ORANGEBUS_PWR_TIMEOUT_MS. Nothing else (ignition, Bluetooth, calls) is
 * considered. Any I-BUS traffic wakes the transceiver again and the ESP32
 * cold-boots. */

typedef struct power_manager_t power_manager_t;

typedef struct {
    ibus_t *ibus;
    ibus_config_t *config;
} power_manager_deps_t;

power_manager_t *power_manager_create(const power_manager_deps_t *deps);
void power_manager_init(power_manager_t *pm);
/* Call every 100 ms from ibus_task; the policy itself runs once a second. */
void power_manager_tick(power_manager_t *pm);
/* CLI test hook: try to power off at the next tick, bus idle or not. */
void power_manager_request_off(power_manager_t *pm);
void power_manager_print_status(const power_manager_t *pm);
/* Same text as power_manager_print_status(); returns snprintf's result. */
int power_manager_format_status(const power_manager_t *pm, char *out, size_t outSize);

#endif
