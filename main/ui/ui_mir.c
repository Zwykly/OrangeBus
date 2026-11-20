#include "ui_mir.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"
#include "ui_scroll.h"

#define TAG "UI_MIR"
/* Shown the moment the radio switches to CD, before any track info. */
#define MIR_DEFAULT_TEXT "Bluetooth"

struct ui_mir_t {
    ibus_t *ibus;
    ibus_config_t *config;
    bool ignitionOn;
    bool active;
    bool cdActive;     /* the radio is on its CD source (us) */
    bool gtHasScreen;  /* the navigation owns the screen: hands off */
    ui_scroll_t scroll;
};

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Like BlueBus: only while the radio is on CD, shows the radio screen, and
 * the bus is awake (the phone may change track with the key out). */
static bool can_write(const ui_mir_t *ui)
{
    return ui->active && ui->ignitionOn && ui->cdActive && !ui->gtHasScreen;
}

/* Sends whatever window of the text is due now. */
static void mir_update(ui_mir_t *ui)
{
    if (!can_write(ui)) return;
    char window[ORANGEBUS_IBUS_MIR_MAX_CHARS + 1];
    if (ui_scroll_poll(&ui->scroll, now_ms(), window)) {
        ibus_send_business_nav_title(ui->ibus, window);
    }
}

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
    ui->cdActive = false;
    ui->gtHasScreen = false;
    ui_scroll_init(&ui->scroll, ORANGEBUS_IBUS_MIR_MAX_CHARS);
    ui_scroll_set_text(&ui->scroll, MIR_DEFAULT_TEXT);
    ESP_LOGI(TAG, "MIR UI initialized");
    return ESP_OK;
}

/* Every 100 ms: scrolls long text, resends short text every 10 s. */
void ui_mir_tick(ui_mir_t *ui)
{
    if (!ui) return;
    mir_update(ui);
}

/* Wyświetla tytuł na ekranie MIR. The full text is kept and scrolled. */
void ui_mir_show_title(ui_mir_t *ui, const char *text)
{
    if (!ui || !text) return;
    if (ui_scroll_set_text(&ui->scroll, text)) {
        mir_update(ui);
    }
}

/* Czyści wyświetlacz MIR */
void ui_mir_clear(ui_mir_t *ui)
{
    if (!ui) return;
    ui_scroll_set_text(&ui->scroll, "");
    if (can_write(ui)) {
        ibus_send_business_nav_title(ui->ibus, "");
    }
}

/* Reaguje na zmianę stanu zapłonu */
void ui_mir_on_ignition(ui_mir_t *ui, bool on)
{
    if (!ui) return;
    if (!on && ui->ignitionOn && can_write(ui)) {
        /* Blank the display while the bus is still awake, but keep the text. */
        ibus_send_business_nav_title(ui->ibus, "");
    }
    if (!on) {
        /* The CDC emulator forgets playback with the ignition off; the radio
         * sends CD start again when it comes back on CD. */
        ui->cdActive = false;
    }
    ui->ignitionOn = on;
}

/* The radio switched to the CD source: replace its "CD 7-.." at once. */
void ui_mir_on_cdc_start(ui_mir_t *ui)
{
    if (!ui) return;
    if (!ui->cdActive) {
        ui->cdActive = true;
        /* A stop/start cycle hands the screen back, as in BlueBus. */
        ui->gtHasScreen = false;
        if (ui_scroll_is_empty(&ui->scroll)) {
            ui_scroll_set_text(&ui->scroll, MIR_DEFAULT_TEXT);
        }
        ui_scroll_restart(&ui->scroll);
    }
    mir_update(ui);
}

/* The radio left the CD source: its own text belongs on the screen now. */
void ui_mir_on_cdc_stop(ui_mir_t *ui)
{
    if (ui) ui->cdActive = false;
}

/* The radio drew its own CD text over ours: put ours straight back. */
void ui_mir_on_radio_text(ui_mir_t *ui)
{
    if (!ui || !can_write(ui)) return;
    ui_scroll_repeat(&ui->scroll);
    mir_update(ui);
}

/* GT 0x45: bit0 set = the navigation owns the screen, clear = the radio. */
void ui_mir_on_screen_mode(ui_mir_t *ui, bool gtHasScreen)
{
    if (!ui || ui->gtHasScreen == gtHasScreen) return;
    ui->gtHasScreen = gtHasScreen;
    if (ui->active) {
        ESP_LOGI(TAG, "Screen owned by %s", gtHasScreen ? "navigation" : "radio");
    }
    if (!gtHasScreen) {
        ui_scroll_repeat(&ui->scroll);
        mir_update(ui);
    }
}

/* Ustawia aktywność UI MIR */
void ui_mir_set_active(ui_mir_t *ui, bool active)
{
    if (!ui) return;
    if (ui->active && !active) {
        ui_mir_clear(ui);
    }
    ui->active = active;
    if (active && ui_scroll_is_empty(&ui->scroll)) {
        ui_scroll_set_text(&ui->scroll, MIR_DEFAULT_TEXT);
    }
}
