#ifndef SPP_SERVER_H
#define SPP_SERVER_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "orangebus.h"
#include "eq_state.h"

/* Bluetooth debug link (SPP): a text connection to a phone app used for
 * settings, the equalizer, test commands and reading the log. */

spp_server_t *spp_server_create(eq_processor_t *eq, ibus_t *ibus, cdc_t *cdc, tel_t *tel, ibus_config_t *config, comfort_t *comfort, avrcp_controller_t *avrcp, volatile bool *uiModeChanged);
void spp_server_destroy(spp_server_t *spp);

/* Optional: enables the equalizer preset commands (EQ:STATE?, EQ:LIST?,
 * EQ:NAME, EQ:DEL). */
void spp_server_set_eq_state(spp_server_t *spp, eq_state_t *eqState);

/* Optional: enables IBUS:CONFIG:MEDIA_ONLY (music-only mode), applied to
 * the hands-free link at once. */
void spp_server_set_hfp(spp_server_t *spp, hfp_client_t *hfp);

/* Starts the debug link and its two background tasks. */
esp_err_t spp_server_init(spp_server_t *spp);
/* True while the debug app is connected. */
bool spp_server_is_connected(const spp_server_t *spp);
/* Queues text for the debug app. Safe to call from any task (but not from
 * an interrupt). */
esp_err_t spp_server_send(spp_server_t *spp, const char *msg);

/* A function that receives every "DEBUG:..." line, without the "DEBUG:"
 * at the start. It runs in the debug link's command task, so it must
 * return quickly. */
typedef void (*spp_debug_handler_t)(void *ctx, const char *cmd);
void spp_server_set_debug_handler(spp_server_t *spp, spp_debug_handler_t handler, void *ctx);

#endif
