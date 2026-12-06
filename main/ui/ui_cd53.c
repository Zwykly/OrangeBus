/*
 * Track info on the CD53 display (the one-line display of the Business CD
 * radio and similar). The text is sent as phone display text, which these
 * radios show on their own display. It does not scroll: the text is
 * shortened to fit (see format_metadata in app.c).
 */

#include "ui_cd53.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"

#define TAG "UI_CD53"
#define CD53_DISPLAY_TEXT_MAX 81       /* longest text kept, including the end marker */
#define CD53_REFRESH_INTERVAL 10000    /* send the text again this often, so the radio does not replace it */

struct ui_cd53_t {
    ibus_t *ibus;
    ibus_config_t *config;
    bool ignitionOn;
    bool active;                /* this display driver is the one in use */
    uint32_t lastMetaTime;      /* when the text was last sent */
    char displayText[CD53_DISPLAY_TEXT_MAX];   /* the text to show */
};

/* Creates the CD53 display driver. Returns NULL if there is not enough
 * memory. */
ui_cd53_t *ui_cd53_create(ibus_t *ibus, ibus_config_t *config)
{
    ui_cd53_t *ui = calloc(1, sizeof(ui_cd53_t));
    if (!ui) return NULL;
    ui->ibus = ibus;
    ui->config = config;
    return ui;
}

void ui_cd53_destroy(ui_cd53_t *ui)
{
    free(ui);
}

/* Starts with no text and the ignition off. */
esp_err_t ui_cd53_init(ui_cd53_t *ui)
{
    if (!ui) return ESP_ERR_INVALID_ARG;
    ui->ignitionOn = false;
    ui->lastMetaTime = 0;
    memset(ui->displayText, 0, sizeof(ui->displayText));
    ESP_LOGI(TAG, "CD53 UI initialized");
    return ESP_OK;
}

/* Runs every 100 ms: sends the text again every CD53_REFRESH_INTERVAL. */
void ui_cd53_tick(ui_cd53_t *ui)
{
    if (!ui || !ui->active || !ui->ignitionOn) return;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    if (strlen(ui->displayText) > 0 && (now - ui->lastMetaTime) >= CD53_REFRESH_INTERVAL) {
        ibus_send_tel_title_text(ui->ibus, ORANGEBUS_IBUS_TEL_TITLE_DEFAULT,
            ui->displayText, ORANGEBUS_IBUS_TEL_TITLE_OPT_SET);
        ui->lastMetaTime = now;
    }
}

/* Shows new text (the track info). */
void ui_cd53_show_title(ui_cd53_t *ui, const char *text)
{
    if (!ui || !text) return;
    strncpy(ui->displayText, text, sizeof(ui->displayText) - 1);
    ui->displayText[sizeof(ui->displayText) - 1] = '\0';
    /* Only while the ignition is on: the phone may change track with the
     * key out, and that must not wake the car. */
    if (ui->active && ui->ignitionOn) {
        ibus_send_tel_title_text(ui->ibus, ORANGEBUS_IBUS_TEL_TITLE_DEFAULT,
            ui->displayText, ORANGEBUS_IBUS_TEL_TITLE_OPT_SET);
        ui->lastMetaTime = xTaskGetTickCount() * portTICK_PERIOD_MS;
    }
}

/* Removes our text from the display. */
void ui_cd53_clear(ui_cd53_t *ui)
{
    if (!ui) return;
    memset(ui->displayText, 0, sizeof(ui->displayText));
    if (ui->active && ui->ignitionOn) {
        ibus_send_tel_title_text(ui->ibus, ORANGEBUS_IBUS_TEL_TITLE_DEFAULT,
            "", ORANGEBUS_IBUS_TEL_TITLE_OPT_SET);
    }
}

/* Follows the ignition. */
void ui_cd53_on_ignition(ui_cd53_t *ui, bool on)
{
    if (!ui) return;
    if (!on && ui->ignitionOn && ui->active) {
        /* Blank the display while the car is still awake, but remember the
         * text: it is shown again once the ignition is back on. */
        ibus_send_tel_title_text(ui->ibus, ORANGEBUS_IBUS_TEL_TITLE_DEFAULT,
            "", ORANGEBUS_IBUS_TEL_TITLE_OPT_SET);
        ui->lastMetaTime = 0;
    }
    ui->ignitionOn = on;
}

/* Switches this display driver on or off. When switched off, our text is
 * removed. */
void ui_cd53_set_active(ui_cd53_t *ui, bool active)
{
    if (!ui) return;
    if (ui->active && !active) {
        ui_cd53_clear(ui);
    }
    ui->active = active;
}
