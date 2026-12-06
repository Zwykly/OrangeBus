#ifndef POWER_MANAGER_H
#define POWER_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include "orangebus.h"

/* Power control: switches the whole board off through the I-BUS line driver
 * chip (ATA663254, on the MIKROE-2872 Click board) when the car goes to
 * sleep. Same rule as BlueBus HandlerTimerPoweroff by Ted Salmon: no byte on
 * the I-BUS for ORANGEBUS_PWR_TIMEOUT_MS. Nothing else (ignition, Bluetooth,
 * calls) matters. Any I-BUS activity wakes the chip again and the ESP32
 * starts from scratch. See power_manager.c and THIRD_PARTY_NOTICES.md. */

typedef struct power_manager_t power_manager_t;

/* What the power control needs from the rest of the device. */
typedef struct {
    ibus_t *ibus;
    ibus_config_t *config;
} power_manager_deps_t;

power_manager_t *power_manager_create(const power_manager_deps_t *deps);
void power_manager_init(power_manager_t *pm);
/* Call every 100 ms from the car loop; the rule itself is checked once a
 * second. */
void power_manager_tick(power_manager_t *pm);
/* Test command: try to switch off at the next check, even if the bus is
 * active. */
void power_manager_request_off(power_manager_t *pm);
/* Writes the power state to the log. */
void power_manager_print_status(const power_manager_t *pm);
/* Writes the same power state text into `out`; returns its length like
 * snprintf. */
int power_manager_format_status(const power_manager_t *pm, char *out, size_t outSize);

#endif
