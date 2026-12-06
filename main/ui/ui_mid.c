/*
 * Track info on the MID (multi-information display, a text display with
 * buttons fitted to some cars). While the radio plays from us, the MID is
 * switched to phone mode and shows our text there. It does not scroll: the
 * text is shortened to fit (see format_metadata in app.c).
 *
 * Switching the MID into phone mode when CD playback starts, and back when
 * it stops.
 */

#include "ui_mid.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"

#define TAG "UI_MID"
#define MID_DISPLAY_TEXT_MAX 81       /* longest text kept, including the end marker */
#define MID_REFRESH_INTERVAL 10000    /* send the text again this often */

struct ui_mid_t {
    ibus_t *ibus;
    ibus_config_t *config;
    bool ignitionOn;
    bool active;                /* this display driver is the one in use */
    bool telModeActive;         /* we switched the MID into phone mode */
    uint32_t lastMetaTime;      /* when the text was last sent */
    char displayText[MID_DISPLAY_TEXT_MAX];   /* the text to show */
};

/* Creates the MID display driver. Returns NULL if there is not enough
 * memory. */
ui_mid_t *ui_mid_create(ibus_t *ibus, ibus_config_t *config)
{
    ui_mid_t *ui = calloc(1, sizeof(ui_mid_t));
    if (!ui) return NULL;
    ui->ibus = ibus;
    ui->config = config;
    return ui;
}

void ui_mid_destroy(ui_mid_t *ui)
{
    free(ui);
}

/* Starts with no text and the ignition off. */
esp_err_t ui_mid_init(ui_mid_t *ui)
{
    if (!ui) return ESP_ERR_INVALID_ARG;
    ui->ignitionOn = false;
    ui->telModeActive = false;
    ui->lastMetaTime = 0;
    memset(ui->displayText, 0, sizeof(ui->displayText));
    ESP_LOGI(TAG, "MID UI initialized");
    return ESP_OK;
}

/* Runs every 100 ms: sends the text again every MID_REFRESH_INTERVAL while
 * the MID is in phone mode. */
void ui_mid_tick(ui_mid_t *ui)
{
    if (!ui || !ui->active || !ui->ignitionOn || !ui->telModeActive) return;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    if (strlen(ui->displayText) > 0 && (now - ui->lastMetaTime) >= MID_REFRESH_INTERVAL) {
        ibus_send_mid_text(ui->ibus, ORANGEBUS_IBUS_MID_CMD_MODE, ui->displayText,
            ORANGEBUS_IBUS_MID_MAX_CHARS);
        ui->lastMetaTime = now;
    }
}

/* Shows new text (the track info). */
void ui_mid_show_title(ui_mid_t *ui, const char *text)
{
    if (!ui || !text) return;
    strncpy(ui->displayText, text, sizeof(ui->displayText) - 1);
    ui->displayText[sizeof(ui->displayText) - 1] = '\0';
    if (ui->active && ui->telModeActive) {
        ibus_send_mid_text(ui->ibus, ORANGEBUS_IBUS_MID_CMD_MODE, ui->displayText,
            ORANGEBUS_IBUS_MID_MAX_CHARS);
        ui->lastMetaTime = xTaskGetTickCount() * portTICK_PERIOD_MS;
    }
}

/* Removes our text from the display. */
void ui_mid_clear(ui_mid_t *ui)
{
    if (!ui) return;
    memset(ui->displayText, 0, sizeof(ui->displayText));
    if (ui->active && ui->telModeActive) {
        ibus_send_mid_text(ui->ibus, ORANGEBUS_IBUS_MID_CMD_MODE, "", 0);
    }
}

/* Follows the ignition. */
void ui_mid_on_ignition(ui_mid_t *ui, bool on)
{
    if (!ui) return;
    ui->ignitionOn = on;
    /* Ignition off: give the MID back to the radio. */
    if (!on && ui->active && ui->telModeActive) {
        ibus_send_mid_set_mode(ui->ibus, ORANGEBUS_IBUS_DEV_TEL, 0x00);
        ui->telModeActive = false;
    }
}

/* The radio started playing from us: switch the MID into phone mode and
 * show our text. */
void ui_mid_on_cdc_start(ui_mid_t *ui)
{
    if (!ui) return;
    if (!ui->telModeActive && ui->active) {
        ibus_send_mid_set_mode(ui->ibus, ORANGEBUS_IBUS_DEV_TEL, 0x02);
        ui->telModeActive = true;
    }
    if (strlen(ui->displayText) > 0 && ui->active) {
        ibus_send_mid_text(ui->ibus, ORANGEBUS_IBUS_MID_CMD_MODE, ui->displayText,
            ORANGEBUS_IBUS_MID_MAX_CHARS);
        ui->lastMetaTime = xTaskGetTickCount() * portTICK_PERIOD_MS;
    }
}

/* The radio stopped playing from us: give the MID back to the radio. */
void ui_mid_on_cdc_stop(ui_mid_t *ui)
{
    if (!ui) return;
    if (ui->telModeActive && ui->active) {
        ibus_send_mid_set_mode(ui->ibus, ORANGEBUS_IBUS_DEV_TEL, 0x00);
        ui->telModeActive = false;
    }
}

/* Switches this display driver on or off. When switched off, the MID is
 * given back to the radio. */
void ui_mid_set_active(ui_mid_t *ui, bool active)
{
    if (!ui) return;
    if (ui->active && !active && ui->telModeActive) {
        ibus_send_mid_set_mode(ui->ibus, ORANGEBUS_IBUS_DEV_TEL, 0x00);
        ui->telModeActive = false;
    }
    ui->active = active;
}
