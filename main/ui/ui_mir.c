#include "ui_mir.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"

#define TAG "UI_MIR"
#define MIR_REFRESH_INTERVAL 10000

struct ui_mir_t {
    ibus_t *ibus;
    ibus_config_t *config;
    bool ignitionOn;
    bool active;
    uint32_t lastMetaTime;
    char displayText[ORANGEBUS_IBUS_MIR_MAX_CHARS + 1];
};

/* Tworzy nową instancję UI MIR */
ui_mir_t *ui_mir_create(ibus_t *ibus, ibus_config_t *config)
{
    ui_mir_t *ui = calloc(1, sizeof(ui_mir_t));
    if (!ui) return NULL;
    ui->ibus = ibus;
    ui->config = config;
    return ui;
}

void ui_mir_destroy(ui_mir_t *ui)
{
    free(ui);
}

/* Inicjalizuje stan UI MIR */
esp_err_t ui_mir_init(ui_mir_t *ui)
{
    if (!ui) return ESP_ERR_INVALID_ARG;
    ui->ignitionOn = false;
    ui->lastMetaTime = 0;
    memset(ui->displayText, 0, sizeof(ui->displayText));
    ESP_LOGI(TAG, "MIR UI initialized");
    return ESP_OK;
}

/* Okresowe odświeżanie wyświetlacza MIR */
void ui_mir_tick(ui_mir_t *ui)
{
    if (!ui || !ui->active || !ui->ignitionOn) return;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    if (strlen(ui->displayText) > 0 && (now - ui->lastMetaTime) >= MIR_REFRESH_INTERVAL) {
        ibus_send_business_nav_title(ui->ibus, ui->displayText);
        ui->lastMetaTime = now;
    }
}

/* Wyświetla tytuł na ekranie MIR */
void ui_mir_show_title(ui_mir_t *ui, const char *text)
{
    if (!ui || !text) return;
    uint8_t len = strlen(text);
    if (len > ORANGEBUS_IBUS_MIR_MAX_CHARS) len = ORANGEBUS_IBUS_MIR_MAX_CHARS;
    memcpy(ui->displayText, text, len);
    ui->displayText[len] = '\0';
    /* Only into an awake bus: the phone may change track with the key out. */
    if (ui->active && ui->ignitionOn) {
        ibus_send_business_nav_title(ui->ibus, ui->displayText);
        ui->lastMetaTime = xTaskGetTickCount() * portTICK_PERIOD_MS;
    }
}

/* Czyści wyświetlacz MIR */
void ui_mir_clear(ui_mir_t *ui)
{
    if (!ui) return;
    memset(ui->displayText, 0, sizeof(ui->displayText));
    if (ui->active && ui->ignitionOn) {
        ibus_send_business_nav_title(ui->ibus, "");
    }
}

/* Reaguje na zmianę stanu zapłonu */
void ui_mir_on_ignition(ui_mir_t *ui, bool on)
{
    if (!ui) return;
    if (!on && ui->ignitionOn && ui->active) {
        /* Blank the display while the bus is still awake, but keep the text:
         * the next tick shows it again once the ignition is back on. */
        ibus_send_business_nav_title(ui->ibus, "");
        ui->lastMetaTime = 0;
    }
    ui->ignitionOn = on;
}

/* Ustawia aktywność UI MIR */
void ui_mir_set_active(ui_mir_t *ui, bool active)
{
    if (!ui) return;
    if (ui->active && !active) {
        ui_mir_clear(ui);
    }
    ui->active = active;
}
