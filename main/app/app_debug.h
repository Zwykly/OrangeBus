#ifndef APP_DEBUG_H
#define APP_DEBUG_H

#include "app_private.h"

/* DEBUG:* commands sent by the phone over SPP. The SPP task only queues the
 * line; app_debug_poll() runs it on ibus_task, the same context as the real
 * I-BUS handlers, so the emulators and UIs never see two tasks at once.
 * Send "DEBUG:HELP" (or "DEBUG?") for the list. */

/* Creates the queue and registers the SPP handler. Call before btReady. */
void app_debug_init(ibus_ctx_t *ic);
/* Runs every queued command. ibus_task only. */
void app_debug_poll(ibus_ctx_t *ic);

#endif
