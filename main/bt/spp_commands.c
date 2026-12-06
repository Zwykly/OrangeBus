/*
 * Text commands from the Bluetooth debug app. Each line starts with the
 * group it belongs to:
 *   EQ...    equalizer
 *   IBUS...  car-side settings and tests
 *   LOG...   copying the log to the app
 *   DEBUG... test commands, handled in app_debug.c
 * Each command is answered with "OK...", "ERR..." or the requested value.
 */

#include "spp_private.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_avrc_api.h"
#include "eq_processor.h"
#include "eq_state.h"
#include "ibus.h"
#include "cdc.h"
#include "tel.h"
#include "ibus_config.h"
#include "comfort.h"
#include "avrcp_controller.h"
#include "hfp_client.h"

#define TAG "SPP"

/* Readable name of a display setting, for replies. */
static const char *ui_mode_str(uint8_t mode)
{
    switch (mode) {
    case ORANGEBUS_UI_MODE_CD53: return "CD53";
    case ORANGEBUS_UI_MODE_BMBT: return "BMBT";
    case ORANGEBUS_UI_MODE_MID:  return "MID";
    case ORANGEBUS_UI_MODE_MIR:  return "MIR";
    default: return "UNKNOWN";
    }
}

/* Equalizer commands:
 *   EQ:ON / EQ:OFF                  switch the equalizer on or off
 *   EQ:<band>:<freq>:<q>:<gain>     set one band (the setting then counts as "custom")
 *   EQ:SAVE:<name> / EQ:LOAD:<name> save / load a named preset in flash
 *   EQ:DEL:<name>                   delete a named preset
 *   EQ:NAME:<name>                  name the current bands (the app applied one of its presets)
 *   EQ?                             list of bands: "0:60:1.0:+0.0;1:..."
 *   EQ:STATE?                       "EQ:STATE=ON,PRESET=<name>"
 *   EQ:LIST?                        "EQ:LIST=<name>,<name>"
 * The current settings (bands, on/off, preset name) are saved automatically
 * by eq_state, so they come back after power-off. */
static void handle_eq_cmd(spp_server_t *spp, const char *cmd)
{
    if (strcmp(cmd, "EQ:ON") == 0) {
        eq_processor_set_enabled(spp->eq, true);
        spp_send_response(spp, "OK\r\n");
        ESP_LOGI(TAG, "EQ enabled via SPP");
    } else if (strcmp(cmd, "EQ:OFF") == 0) {
        eq_processor_set_enabled(spp->eq, false);
        spp_send_response(spp, "OK\r\n");
        ESP_LOGI(TAG, "EQ disabled via SPP");
    } else if (strncmp(cmd, "EQ:SAVE:", 8) == 0) {
        const char *name = cmd + 8;
        esp_err_t ret = eq_state_name_valid(name)
            ? eq_processor_save_preset(spp->eq, name) : ESP_ERR_INVALID_ARG;
        if (ret == ESP_OK) eq_state_set_name(spp->eqState, name);
        spp_send_response(spp, (ret == ESP_OK) ? "OK\r\n" : "ERR\r\n");
    } else if (strncmp(cmd, "EQ:LOAD:", 8) == 0) {
        const char *name = cmd + 8;
        esp_err_t ret = eq_state_name_valid(name)
            ? eq_processor_load_preset(spp->eq, name) : ESP_ERR_INVALID_ARG;
        if (ret == ESP_OK) eq_state_set_name(spp->eqState, name);
        spp_send_response(spp, (ret == ESP_OK) ? "OK\r\n" : "ERR\r\n");
    } else if (strncmp(cmd, "EQ:DEL:", 7) == 0) {
        esp_err_t ret = eq_state_delete_preset(cmd + 7);
        spp_send_response(spp, (ret == ESP_OK) ? "OK\r\n" : "ERR\r\n");
    } else if (strncmp(cmd, "EQ:NAME:", 8) == 0) {
        const char *name = cmd + 8;
        if (name[0] == '\0' || eq_state_name_valid(name)) {
            eq_state_set_name(spp->eqState, name);
            spp_send_response(spp, "OK\r\n");
        } else {
            spp_send_response(spp, "ERR\r\n");
        }
    } else if (strcmp(cmd, "EQ:STATE?") == 0) {
        char name[EQ_STATE_NAME_MAX + 1];
        eq_state_get_name(spp->eqState, name, sizeof(name));
        char resp[64];
        snprintf(resp, sizeof(resp), "EQ:STATE=%s,PRESET=%s\r\n",
                 eq_processor_is_enabled(spp->eq) ? "ON" : "OFF", name);
        spp_send_response(spp, resp);
    } else if (strcmp(cmd, "EQ:LIST?") == 0) {
        char resp[SPP_MAX_CMD];
        int pos = snprintf(resp, sizeof(resp), "EQ:LIST=");
        eq_state_list_presets(resp + pos, sizeof(resp) - pos - 2);
        strcat(resp, "\r\n");
        spp_send_response(spp, resp);
    } else if (strncmp(cmd, "EQ:", 3) == 0 && cmd[3] != '?') {
        int idx;
        float freq, q, gain;
        if (sscanf(cmd, "EQ:%d:%f:%f:%f", &idx, &freq, &q, &gain) == 4
            && idx >= 0 && idx < EQ_BANDS) {
            eq_processor_set_band(spp->eq, idx, freq, q, gain);
            /* A band was changed by hand, so the bands no longer match any
             * preset name. (When the app applies one of its own presets, it
             * sends EQ:NAME after the bands.) */
            eq_state_set_name(spp->eqState, "");
            spp_send_response(spp, "OK\r\n");
            ESP_LOGD(TAG, "Band %d: %.0fHz Q%.1f %+.1fdB", idx, freq, q, gain);
        } else {
            spp_send_response(spp, "ERR\r\n");
        }
    } else if (strcmp(cmd, "EQ?") == 0) {
        char resp[256];
        int pos = 0;
        for (int i = 0; i < EQ_BANDS; i++) {
            const eq_band_params_t *b = eq_processor_get_band(spp->eq, i);
            if (!b) continue;
            pos += snprintf(resp + pos, sizeof(resp) - pos, "%s%d:%.0f:%.2f:%+.1f",
                            (i > 0) ? ";" : "", i, b->freq, b->q, b->gain_db);
        }
        snprintf(resp + pos, sizeof(resp) - pos, "\r\n");
        spp_send_response(spp, resp);
    } else {
        spp_send_response(spp, "ERR:UNKNOWN\r\n");
    }
}

/* Car-side commands:
 *   IBUS:DEBUG:ON|OFF           I-BUS debug mode (log instead of send)
 *   IBUS:SNIFF:ON|ALL|OFF       bus logger (see ibus_sniff.c)
 *   IBUS:TEL:...                pretend phone states, to test the car's displays
 *   IBUS:CDC:PLAY|STOP          start or stop playback from our side
 *   IBUS:CONFIG:...             change a setting (display, comfort, autoplay,
 *                               track info layout, music-only mode)
 *   IBUS:SEND:<hex>             send any message on the bus
 *   IBUS?                       status summary */
static void handle_ibus_cmd(spp_server_t *spp, const char *cmd)
{
    if (strncmp(cmd, "IBUS:DEBUG:ON", 13) == 0) {
        ibus_set_debug_mode(spp->ibus, true);
        spp_send_response(spp, "OK:DEBUG_ON\r\n");
    } else if (strncmp(cmd, "IBUS:DEBUG:OFF", 14) == 0) {
        ibus_set_debug_mode(spp->ibus, false);
        spp_send_response(spp, "OK:DEBUG_OFF\r\n");
    } else if (strcmp(cmd, "IBUS:SNIFF:ON") == 0 || strcmp(cmd, "IBUS:SNIFF:OFF") == 0
               || strcmp(cmd, "IBUS:SNIFF:ALL") == 0) {
        /* Bus logger (log lines marked CDC_BUS): ON = CD changer and audio
         * messages, ALL = every message. The setting is saved, so it also
         * works right from the next start-up. The lines reach the app only
         * with LOG:ON. */
        uint8_t level = (strcmp(cmd, "IBUS:SNIFF:ALL") == 0) ? 2
                      : (strcmp(cmd, "IBUS:SNIFF:ON") == 0) ? 1 : 0;
        ibus_config_set(spp->config, "ibus_sniff", level);
        spp_send_response(spp, level == 2 ? "OK:SNIFF_ALL\r\n"
                             : level == 1 ? "OK:SNIFF_ON\r\n" : "OK:SNIFF_OFF\r\n");
    } else if (strncmp(cmd, "IBUS:TEL:CONNECT", 16) == 0) {
        tel_set_connected(spp->tel, true);
        spp_send_response(spp, "OK:TEL_CONN\r\n");
    } else if (strncmp(cmd, "IBUS:TEL:DISCONNECT", 19) == 0) {
        tel_set_connected(spp->tel, false);
        spp_send_response(spp, "OK:TEL_DISC\r\n");
    } else if (strncmp(cmd, "IBUS:TEL:CALL:ACTIVE", 20) == 0) {
        tel_set_call_active(spp->tel, true);
        spp_send_response(spp, "OK:CALL_ACTIVE\r\n");
    } else if (strncmp(cmd, "IBUS:TEL:CALL:END", 17) == 0) {
        tel_set_call_active(spp->tel, false);
        spp_send_response(spp, "OK:CALL_END\r\n");
    } else if (strncmp(cmd, "IBUS:TEL:CALL:INCOMING:", 23) == 0) {
        tel_set_call_incoming(spp->tel, true);
        if (strlen(cmd) > 23) tel_set_caller_id(spp->tel, cmd + 23);
        spp_send_response(spp, "OK:CALL_INCOMING\r\n");
    } else if (strncmp(cmd, "IBUS:TEL:CALLER:", 16) == 0) {
        tel_set_caller_id(spp->tel, cmd + 16);
        spp_send_response(spp, "OK:CALLER_ID\r\n");
    } else if (strncmp(cmd, "IBUS:CDC:PLAY", 13) == 0) {
        cdc_set_playing(spp->cdc, true);
        if (spp->avrcp) {
            avrcp_controller_send_passthrough(spp->avrcp, ESP_AVRC_PT_CMD_PLAY);
        }
        spp_send_response(spp, "OK:CDC_PLAY\r\n");
    } else if (strncmp(cmd, "IBUS:CDC:STOP", 13) == 0) {
        cdc_set_playing(spp->cdc, false);
        if (spp->avrcp) {
            avrcp_controller_send_passthrough(spp->avrcp, ESP_AVRC_PT_CMD_PAUSE);
        }
        spp_send_response(spp, "OK:CDC_STOP\r\n");
    } else if (strncmp(cmd, "IBUS:CONFIG:UI:", 15) == 0) {
        uint8_t mode = (uint8_t)atoi(cmd + 15);
        if (mode != ORANGEBUS_UI_MODE_CD53 && mode != ORANGEBUS_UI_MODE_BMBT
            && mode != ORANGEBUS_UI_MODE_MID && mode != ORANGEBUS_UI_MODE_MIR) {
            spp_send_response(spp, "ERR\r\n");
        } else {
            ibus_config_set(spp->config, "ui_mode", mode);
            char resp[32];
            snprintf(resp, sizeof(resp), "OK:UI=%s\r\n", ui_mode_str(mode));
            spp_send_response(spp, resp);
            if (spp->uiModeChanged) {
                *spp->uiModeChanged = true;
            }
        }
    } else if (strncmp(cmd, "IBUS:CONFIG:COMFORT:BLINK:", 26) == 0) {
        uint8_t val = (uint8_t)atoi(cmd + 26);
        ibus_config_set(spp->config, "comfort_blink", val);
        char resp[32];
        snprintf(resp, sizeof(resp), "OK:BLINK:%d\r\n", val);
        spp_send_response(spp, resp);
        if (val && spp->comfort) {
            comfort_send_test_blink(spp->comfort);
        }
    } else if (strncmp(cmd, "IBUS:CONFIG:COMFORT:LOCKS:", 26) == 0) {
        uint8_t val = (uint8_t)atoi(cmd + 26);
        ibus_config_set(spp->config, "comfort_locks", val);
        char resp[32];
        snprintf(resp, sizeof(resp), "OK:LOCKS:%d\r\n", val);
        spp_send_response(spp, resp);
    } else if (strncmp(cmd, "IBUS:CONFIG:COMFORT:MIRRORS:", 28) == 0) {
        uint8_t val = (uint8_t)atoi(cmd + 28);
        ibus_config_set(spp->config, "comfort_mirrors", val);
        char resp[32];
        snprintf(resp, sizeof(resp), "OK:MIRRORS:%d\r\n", val);
        spp_send_response(spp, resp);
    } else if (strncmp(cmd, "IBUS:CONFIG:AUTOPLAY:", 21) == 0) {
        uint8_t val = (uint8_t)atoi(cmd + 21);
        ibus_config_set(spp->config, "autoplay", val);
        char resp[32];
        snprintf(resp, sizeof(resp), "OK:AUTOPLAY:%d\r\n", val);
        spp_send_response(spp, resp);
    } else if (strncmp(cmd, "IBUS:CONFIG:META:", 17) == 0) {
        uint8_t val = (uint8_t)atoi(cmd + 17);
        if (val > 3) {
            spp_send_response(spp, "ERR\r\n");
        } else {
            ibus_config_set(spp->config, "meta_mode", val);
            char resp[32];
            snprintf(resp, sizeof(resp), "OK:META:%d\r\n", val);
            spp_send_response(spp, resp);
        }
    } else if (strncmp(cmd, "IBUS:CONFIG:MEDIA_ONLY:", 23) == 0) {
        /* 1 = music only, no hands-free: calls and the voice assistant use
         * the phone's own microphone. Saved, and applied to the phone right
         * away. */
        const char *arg = cmd + 23;
        if ((arg[0] != '0' && arg[0] != '1') || arg[1] != '\0') {
            spp_send_response(spp, "ERR\r\n");
        } else {
            uint8_t val = (uint8_t)(arg[0] - '0');
            ibus_config_set(spp->config, "media_only", val);
            hfp_client_set_enabled(spp->hfp, !val);
            char resp[32];
            snprintf(resp, sizeof(resp), "OK:MEDIA_ONLY:%d\r\n", val);
            spp_send_response(spp, resp);
        }
    } else if (strncmp(cmd, "IBUS:SEND:", 10) == 0) {
        uint8_t buf[32];
        uint8_t idx = 0;
        const char *hex = cmd + 10;
        while (*hex && *(hex + 1) && idx < sizeof(buf)) {
            unsigned int byte;
            if (sscanf(hex, "%2x", &byte) == 1) {
                buf[idx++] = (uint8_t)byte;
            }
            hex += 2;
            while (*hex == ' ') hex++;
        }
        if (idx >= 4) {
            ibus_send_packet(spp->ibus, buf[0], buf[2], buf[3], &buf[4], idx - 4);
            spp_send_response(spp, "OK:SENT\r\n");
        } else {
            spp_send_response(spp, "ERR:FORMAT\r\n");
        }
    } else if (strncmp(cmd, "IBUS?", 5) == 0) {
        char resp[160];
        snprintf(resp, sizeof(resp),
            "IBUS:DEBUG=%s,SNIFF=%s,UI=%s,AUTOPLAY=%d,META=%d,BLINK=%d,LOCKS=%d,MIRRORS=%d,MEDIA_ONLY=%d\r\n",
            ibus_is_debug_mode(spp->ibus) ? "ON" : "OFF",
            ibus_config_get(spp->config, "ibus_sniff") >= 2 ? "ALL"
                : ibus_config_get(spp->config, "ibus_sniff") ? "ON" : "OFF",
            ui_mode_str(ibus_config_get(spp->config, "ui_mode")),
            ibus_config_get(spp->config, "autoplay"),
            ibus_config_get(spp->config, "meta_mode"),
            ibus_config_get(spp->config, "comfort_blink"),
            ibus_config_get(spp->config, "comfort_locks"),
            ibus_config_get(spp->config, "comfort_mirrors"),
            ibus_config_get(spp->config, "media_only"));
        spp_send_response(spp, resp);
    } else {
        spp_send_response(spp, "ERR:UNKNOWN_IBUS\r\n");
    }
}

/* Turns a log level letter (N none, E errors, W warnings, I info, D debug,
 * V verbose - or a word starting with one of them) into a log level. */
static bool parse_log_level(const char *s, esp_log_level_t *out)
{
    switch (s[0]) {
    case 'N': case 'n': *out = ESP_LOG_NONE; return true;
    case 'E': case 'e': *out = ESP_LOG_ERROR; return true;
    case 'W': case 'w': *out = ESP_LOG_WARN; return true;
    case 'I': case 'i': *out = ESP_LOG_INFO; return true;
    case 'D': case 'd': *out = ESP_LOG_DEBUG; return true;
    case 'V': case 'v': *out = ESP_LOG_VERBOSE; return true;
    default: return false;
    }
}

/* Log commands (not saved; LOG:ON is switched off again when the app
 * disconnects):
 *   LOG:ON / LOG:OFF            copy every log line to this app
 *   LOG:LEVEL:<lvl>             how much detail to log, for everything (N/E/W/I/D/V)
 *   LOG:LEVEL:<tag>:<lvl>       the same for one part only (e.g. LOG:LEVEL:IBUS:W)
 *   LOG?                        "LOG=ON,DROPPED=<n>"
 * The level also applies to the wired console. This build does not contain
 * anything more detailed than INFO, so D and V show nothing extra. */
static void handle_log_cmd(spp_server_t *spp, const char *cmd)
{
    if (strcmp(cmd, "LOG:ON") == 0) {
        spp->logMirror = true;
        spp_send_response(spp, "OK:LOG_ON\r\n");
        ESP_LOGI(TAG, "Log mirror to SPP enabled");
    } else if (strcmp(cmd, "LOG:OFF") == 0) {
        spp->logMirror = false;
        spp_send_response(spp, "OK:LOG_OFF\r\n");
    } else if (strncmp(cmd, "LOG:LEVEL:", 10) == 0) {
        const char *arg = cmd + 10;
        const char *sep = strrchr(arg, ':');
        char tag[24] = "*";
        const char *lvlStr = arg;
        if (sep) {
            size_t tagLen = (size_t)(sep - arg);
            if (tagLen == 0 || tagLen >= sizeof(tag)) {
                spp_send_response(spp, "ERR:FORMAT\r\n");
                return;
            }
            memcpy(tag, arg, tagLen);
            tag[tagLen] = '\0';
            lvlStr = sep + 1;
        }
        esp_log_level_t level;
        if (!parse_log_level(lvlStr, &level)) {
            spp_send_response(spp, "ERR:LEVEL\r\n");
            return;
        }
        esp_log_level_set(tag, level);
        char resp[48];
        snprintf(resp, sizeof(resp), "OK:LEVEL:%s:%c\r\n", tag, "NEWIDV"[level]);
        spp_send_response(spp, resp);
    } else if (strcmp(cmd, "LOG?") == 0) {
        char resp[48];
        snprintf(resp, sizeof(resp), "LOG=%s,DROPPED=%lu\r\n",
                 spp->logMirror ? "ON" : "OFF",
                 (unsigned long)__atomic_load_n(&spp->logDropped, __ATOMIC_RELAXED));
        spp_send_response(spp, resp);
    } else {
        spp_send_response(spp, "ERR:UNKNOWN_LOG\r\n");
    }
}

/* Handles one command line: passes it to the EQ, IBUS, LOG or DEBUG group.
 * "DEBUG?" is a short way of writing "DEBUG:HELP". */
void spp_process_line(spp_server_t *spp, const char *line)
{
    if (strncmp(line, "EQ", 2) == 0) {
        handle_eq_cmd(spp, line);
    } else if (strncmp(line, "IBUS", 4) == 0) {
        handle_ibus_cmd(spp, line);
    } else if (strncmp(line, "LOG", 3) == 0) {
        handle_log_cmd(spp, line);
    } else if (strncmp(line, "DEBUG:", 6) == 0 || strcmp(line, "DEBUG?") == 0) {
        if (spp->debugHandler) {
            spp->debugHandler(spp->debugCtx, line[5] == '?' ? "HELP" : line + 6);
        } else {
            spp_send_response(spp, "ERR:DEBUG_UNAVAILABLE\r\n");
        }
    } else {
        spp_send_response(spp, "ERR:UNKNOWN\r\n");
    }
}
