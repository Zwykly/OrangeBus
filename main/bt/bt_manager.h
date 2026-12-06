#ifndef BT_MANAGER_H
#define BT_MANAGER_H

#include "esp_err.h"

/* Starts Bluetooth and sets our name and pairing rules. */
esp_err_t bt_manager_init(void);

#endif
