/*
 * CD changer emulation.
 *
 * The factory radio only plays external audio through its CD changer input.
 * This file makes the radio believe a CD changer is fitted: it announces
 * itself, answers the radio's questions and confirms every command (play,
 * stop, next track...), so the radio switches to our audio and stays there.
 *
 * The timings and the status replies follow BlueBus by Ted Salmon
 * (https://github.com/tedsalmon/BlueBus),
 * firmware/application/handler/handler_ibus.c (HandlerIBusCDCStatus) and
 * handler/handler_common.h.
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

#include "cdc.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"
#include "ibus_config.h"

#define TAG "CDC"

/* If the radio has not talked to us for this long (with the ignition on),
 * we announce ourselves again. Same value as BlueBus
 * HANDLER_CDC_ANOUNCE_TIMEOUT. */
#define CDC_REANNOUNCE_TIMEOUT_MS 21000
/* Radios with the navigation screen expect a status from the CD changer at
 * least every 20 s or so (they ask every 19.945 s). If they did not ask, we
 * send one anyway. */
#define CDC_STATUS_REFRESH_MS 20000

struct cdc_t {
    ibus_t *ibus;
    ibus_config_t *config;
    uint8_t function;        /* what the radio last told us to do (play, pause, stop...) */
    bool ignitionOn;
    uint32_t lastStatusMs;   /* when we last sent a status */
    uint32_t lastPollMs;     /* when the radio last talked to us (or we last announced ourselves) */
};

/* Time since start-up in milliseconds. */
static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* The status value that matches what the radio told us to do. */
static uint8_t status_for_function(uint8_t function)
{
    if (function == ORANGEBUS_IBUS_CDC_FUNC_PLAYING) return ORANGEBUS_IBUS_CDC_STAT_PLAYING;
    if (function == ORANGEBUS_IBUS_CDC_FUNC_PAUSE) return ORANGEBUS_IBUS_CDC_STAT_PAUSE;
    return ORANGEBUS_IBUS_CDC_STAT_STOP;
}

/* Sends a status reply to the radio. Radios with the navigation screen are
 * told "1 disc loaded, playing disc 1". All other radios are told "6 discs
 * loaded, playing disc 7". There is no disc 7 to switch to, so every disc
 * button the driver presses reaches us as a command we can use. */
static void cdc_send_status(cdc_t *cdc, uint8_t status, uint8_t function)
{
    bool navigationUi = ibus_config_get(cdc->config, "ui_mode") == ORANGEBUS_UI_MODE_BMBT;
    uint8_t discsLoaded = navigationUi ? ORANGEBUS_IBUS_CDC_DISC_LOADED_1 : ORANGEBUS_IBUS_CDC_DISC_ALL;
    uint8_t discNumber = navigationUi ? 0x01 : ORANGEBUS_IBUS_CDC_DISC_NUMBER_VIRTUAL;
    ibus_send_cdc_status(cdc->ibus, status, function, discsLoaded, discNumber);
    cdc->lastStatusMs = now_ms();
}

/* Creates the CD changer. Returns NULL if there is not enough memory. */
cdc_t *cdc_create(ibus_t *ibus, ibus_config_t *config)
{
    cdc_t *cdc = calloc(1, sizeof(cdc_t));
    if (!cdc) return NULL;
    cdc->ibus = ibus;
    cdc->config = config;
    return cdc;
}

void cdc_destroy(cdc_t *cdc)
{
    free(cdc);
}

/* Starts in the "stopped" state. */
esp_err_t cdc_init(cdc_t *cdc)
{
    if (!cdc) return ESP_ERR_INVALID_ARG;
    cdc->function = ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY;
    cdc->ignitionOn = false;
    cdc->lastStatusMs = now_ms();
    cdc->lastPollMs = now_ms();
    ESP_LOGI(TAG, "CDC emulator initialized");
    return ESP_OK;
}

/* Answers a command from the radio with exactly the state the radio asked
 * for, even if the phone has not caught up yet. Otherwise the radio keeps
 * repeating the command. */
void cdc_on_request(cdc_t *cdc, const uint8_t *data, uint8_t len)
{
    if (!cdc || !data || len < 1) return;
    cdc->lastPollMs = now_ms();

    uint8_t command = data[0];
    uint8_t argument = (len >= 2) ? data[1] : 0x00;
    uint8_t status = ORANGEBUS_IBUS_CDC_STAT_STOP;
    uint8_t function = ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY;

    switch (command) {
    case ORANGEBUS_IBUS_CDC_CMD_GET_STATUS:
        function = cdc->function;
        status = status_for_function(function);
        break;
    case ORANGEBUS_IBUS_CDC_CMD_STOP_PLAYING:
        cdc->function = ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY;
        break;
    case ORANGEBUS_IBUS_CDC_CMD_PAUSE_PLAYING:
        cdc->function = ORANGEBUS_IBUS_CDC_FUNC_PAUSE;
        status = ORANGEBUS_IBUS_CDC_STAT_PAUSE;
        function = ORANGEBUS_IBUS_CDC_FUNC_PAUSE;
        break;
    case ORANGEBUS_IBUS_CDC_CMD_START_PLAYING:
        cdc->function = ORANGEBUS_IBUS_CDC_FUNC_PLAYING;
        status = ORANGEBUS_IBUS_CDC_STAT_PLAYING;
        function = ORANGEBUS_IBUS_CDC_FUNC_PLAYING;
        break;
    case ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK:
    case ORANGEBUS_IBUS_CDC_CMD_CHANGE_TRACK_BL:
        status = ORANGEBUS_IBUS_CDC_STAT_PLAYING;
        function = cdc->function;
        break;
    case ORANGEBUS_IBUS_CDC_CMD_SEEK:
        status = ORANGEBUS_IBUS_CDC_STAT_FAST_REV;
        break;
    case ORANGEBUS_IBUS_CDC_CMD_CD_CHANGE:
        status = ORANGEBUS_IBUS_CDC_STAT_PLAYING;
        function = ORANGEBUS_IBUS_CDC_FUNC_PLAYING;
        break;
    case ORANGEBUS_IBUS_CDC_CMD_SCAN:
    case ORANGEBUS_IBUS_CDC_CMD_RANDOM_MODE:
        /* Second byte 0x01 = switch the mode on, anything else = off. */
        status = ORANGEBUS_IBUS_CDC_STAT_PLAYING;
        function = cdc->function;
        if (argument == 0x01) {
            function = (command == ORANGEBUS_IBUS_CDC_CMD_SCAN)
                ? ORANGEBUS_IBUS_CDC_FUNC_SCAN_MODE
                : ORANGEBUS_IBUS_CDC_FUNC_RANDOM_MODE;
        }
        break;
    default:
        /* A command we don't know: send it back as the status so the radio is satisfied. */
        status = command;
        break;
    }
    cdc_send_status(cdc, status, function);
}

/* The radio checked we are there: restart the re-announce timer. */
void cdc_on_ping(cdc_t *cdc)
{
    if (cdc) cdc->lastPollMs = now_ms();
}

/* Tells every module "a CD changer has just appeared", so the radio finds
 * us. */
void cdc_announce(cdc_t *cdc)
{
    if (!cdc) return;
    ibus_send_module_status(cdc->ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_LOC,
        ORANGEBUS_IBUS_MOD_STATUS_ANNOUNCE);
    cdc->lastPollMs = now_ms();
    ESP_LOGI(TAG, "CDC announce sent (%lu ms after boot)", (unsigned long)esp_log_timestamp());
}

/* Follows the ignition. When it goes off, playback is marked as stopped. */
void cdc_on_ignition(cdc_t *cdc, bool ignitionOn)
{
    if (!cdc) return;
    bool wasOn = cdc->ignitionOn;
    cdc->ignitionOn = ignitionOn;
    if (ignitionOn && !wasOn) {
        ESP_LOGI(TAG, "Ignition ON");
        /* The radio has just been switched on by the key: tell it about us
         * right away. */
        cdc_announce(cdc);
    } else if (!ignitionOn && wasOn) {
        ESP_LOGI(TAG, "Ignition OFF");
        cdc->function = ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY;
    }
}

/* Runs every 100 ms: announces us again if the radio has gone quiet, and
 * sends the regular status to navigation radios. Sends nothing while the
 * ignition is off, so the car can go to sleep. */
void cdc_tick(cdc_t *cdc)
{
    if (!cdc || !cdc->ignitionOn) return;
    uint32_t now = now_ms();
    if ((now - cdc->lastPollMs) >= CDC_REANNOUNCE_TIMEOUT_MS) {
        cdc_announce(cdc);
    }
    if (ibus_config_get(cdc->config, "ui_mode") == ORANGEBUS_UI_MODE_BMBT
        && (now - cdc->lastStatusMs) >= CDC_STATUS_REFRESH_MS) {
        cdc_send_status(cdc, status_for_function(cdc->function), cdc->function);
    }
}

/* True if the radio has told us to play. */
bool cdc_is_playing(const cdc_t *cdc)
{
    return cdc ? cdc->function == ORANGEBUS_IBUS_CDC_FUNC_PLAYING : false;
}

/* Starts or stops playback from our side (for example autoplay) and tells
 * the radio. */
void cdc_set_playing(cdc_t *cdc, bool playing)
{
    if (!cdc) return;
    cdc->function = playing ? ORANGEBUS_IBUS_CDC_FUNC_PLAYING : ORANGEBUS_IBUS_CDC_FUNC_NOT_PLAY;
    if (cdc->ignitionOn) {
        cdc_send_status(cdc, status_for_function(cdc->function), cdc->function);
    }
}

/* The ignition state as last reported. */
bool cdc_is_ignition_on(const cdc_t *cdc)
{
    return cdc ? cdc->ignitionOn : false;
}
