#ifndef CLI_H
#define CLI_H

#include "orangebus.h"
#include "power_manager.h"

/* Wired serial console with single-key test commands (see cli.c). */

cli_t *cli_create(audio_output_t *audio, avrcp_controller_t *avrcp, a2dp_sink_t *a2dp, hfp_client_t *hfp, eq_processor_t *eq, ibus_t *ibus, cdc_t *cdc, tel_t *tel, ibus_config_t *config,
                  volatile bool *uiModeChanged, power_manager_t *power);
void cli_destroy(cli_t *cli);
/* Starts reading keys in the background. */
void cli_start(cli_t *cli);

#endif
