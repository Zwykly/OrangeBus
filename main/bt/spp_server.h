#ifndef SPP_SERVER_H
#define SPP_SERVER_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "orangebus.h"
#include "eq_state.h"

spp_server_t *spp_server_create(eq_processor_t *eq, ibus_t *ibus, cdc_t *cdc, tel_t *tel, ibus_config_t *config, comfort_t *comfort, avrcp_controller_t *avrcp, volatile bool *uiModeChanged);
void spp_server_destroy(spp_server_t *spp);

/* Optional: enables EQ:STATE?/LIST?/NAME/DEL and preset-name tracking. */
void spp_server_set_eq_state(spp_server_t *spp, eq_state_t *eqState);

/* Optional: enables IBUS:CONFIG:MEDIA_ONLY (applied to HFP at once). */
void spp_server_set_hfp(spp_server_t *spp, hfp_client_t *hfp);

esp_err_t spp_server_init(spp_server_t *spp);
bool spp_server_is_connected(const spp_server_t *spp);
/* Queues text for the client. Safe from any task (not from an ISR). */
esp_err_t spp_server_send(spp_server_t *spp, const char *msg);

/* Receives every "DEBUG:..." line with the "DEBUG:" prefix stripped. Called on
 * the SPP command task: the handler must not block for long. */
typedef void (*spp_debug_handler_t)(void *ctx, const char *cmd);
void spp_server_set_debug_handler(spp_server_t *spp, spp_debug_handler_t handler, void *ctx);

#endif
