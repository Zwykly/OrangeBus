#ifndef APP_DEBUG_H
#define APP_DEBUG_H

#include "app_private.h"

/* Test commands ("DEBUG:...") sent from the debug app on a phone, over the
 * Bluetooth serial link (SPP).
 * The Bluetooth side only puts each command in a waiting list.
 * app_debug_poll() then runs it inside the car loop, the same place real car
 * messages are handled, so the two can never interfere with each other.
 * Send "DEBUG:HELP" (or "DEBUG?") to get the list of commands. */

/* Prepares the waiting list and connects it to the Bluetooth debug link.
 * Call before Bluetooth is marked ready. */
void app_debug_init(ibus_ctx_t *ic);
/* Runs every waiting command. Call from the car loop only. */
void app_debug_poll(ibus_ctx_t *ic);

#endif
