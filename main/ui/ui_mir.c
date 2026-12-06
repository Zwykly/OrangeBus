/*
 * Track info on the MIR display (the radio display of the Business
 * navigation system). The display fits 11 characters, so longer text
 * scrolls.
 *
 * When we may write, and how we take the display back after the radio
 * writes its own "CD 7-01" text.
 */

#include "ui_mir.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"
#include "ui_scroll.h"

#define TAG "UI_MIR"
/* Shown as soon as the radio switches to CD, before any track info has
 * arrived. */
#define MIR_DEFAULT_TEXT "Bluetooth"

struct ui_mir_t {
    ibus_t *ibus;
    ibus_config_t *config;
    bool ignitionOn;
    bool active;       /* this display driver is the one in use */
    bool cdActive;     /* the radio is playing from its CD source (us) */
    bool gtHasScreen;  /* the navigation is using the screen: don't write */
    ui_scroll_t scroll;   /* the text and how far it has scrolled */
};

/* Time since start-up in milliseconds. */
static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* We may write only while the radio is playing from us, the radio (not the
 * navigation) owns the screen, and the ignition is on - the phone may
 * change track even with the key out, and that must not wake the car. Same
 * rules as BlueBus. */
static bool can_write(const ui_mir_t *ui)
{
    return ui->active && ui->ignitionOn && ui->cdActive && !ui->gtHasScreen;
}

/* Sends the part of the text that is due now, if any. */
static void mir_update(ui_mir_t *ui)
{
    if (!can_write(ui)) return;
    char window[ORANGEBUS_IBUS_MIR_MAX_CHARS + 1];
    if (ui_scroll_poll(&ui->scroll, now_ms(), window)) {
        ibus_send_business_nav_title(ui->ibus, window);
    }
}

/* Creates the MIR display driver. Returns NULL if there is not enough
 * memory. */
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

/* Starts with the default text and nothing shown. */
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

/* Every 100 ms: moves long text on, and sends short text again every 10 s. */
void ui_mir_tick(ui_mir_t *ui)
{
    if (!ui) return;
    mir_update(ui);
}

/* Shows new track info. The full text is kept and scrolls if too long. */
void ui_mir_show_title(ui_mir_t *ui, const char *text)
{
    if (!ui || !text) return;
    if (ui_scroll_set_text(&ui->scroll, text)) {
        mir_update(ui);
    }
}

/* Removes our text from the display. */
void ui_mir_clear(ui_mir_t *ui)
{
    if (!ui) return;
    ui_scroll_set_text(&ui->scroll, "");
    if (can_write(ui)) {
        ibus_send_business_nav_title(ui->ibus, "");
    }
}

/* Follows the ignition. */
void ui_mir_on_ignition(ui_mir_t *ui, bool on)
{
    if (!ui) return;
    if (!on && ui->ignitionOn && can_write(ui)) {
        /* Blank the display while the car is still awake, but remember the
         * text for later. */
        ibus_send_business_nav_title(ui->ibus, "");
    }
    if (!on) {
        /* The CD changer forgets that it was playing when the ignition goes
         * off. The radio sends "start" again when it switches back to CD. */
        ui->cdActive = false;
    }
    ui->ignitionOn = on;
}

/* The radio switched to the CD source: replace its "CD 7-.." text right
 * away. */
void ui_mir_on_cdc_start(ui_mir_t *ui)
{
    if (!ui) return;
    if (!ui->cdActive) {
        ui->cdActive = true;
        /* Stopping and starting CD means the radio has the screen again.*/
        ui->gtHasScreen = false;
        if (ui_scroll_is_empty(&ui->scroll)) {
            ui_scroll_set_text(&ui->scroll, MIR_DEFAULT_TEXT);
        }
        ui_scroll_restart(&ui->scroll);
    }
    mir_update(ui);
}

/* The radio switched away from CD: the display is the radio's again. */
void ui_mir_on_cdc_stop(ui_mir_t *ui)
{
    if (ui) ui->cdActive = false;
}

/* The radio wrote its own CD text over ours: put ours straight back. */
void ui_mir_on_radio_text(ui_mir_t *ui)
{
    if (!ui || !can_write(ui)) return;
    ui_scroll_repeat(&ui->scroll);
    mir_update(ui);
}

/* The navigation took over the screen (true) or gave it back to the radio
 * (false). When it is given back, our text is shown again. */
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

/* Switches this display driver on or off. When switched off, our text is
 * removed. */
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
