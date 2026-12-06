/*
 * Telephone emulation.
 *
 * Pretends to be a factory-fitted BMW phone, so the car shows the call
 * state: the phone light (red = no phone, green = connected, blinking green
 * = incoming call), the phone status that makes the radio mute its own sound
 * during a call, and the caller's name or number on the display.
 */

#include "tel.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"
#include "ibus_config.h"

#define TAG "TEL"
#define TEL_STATUS_INTERVAL 5000   /* repeat the phone status this often while a phone is connected */
#define TEL_LED_INTERVAL 10000     /* repeat the phone light this often */

struct tel_t {
    ibus_t *ibus;
    ibus_config_t *config;
    bool ignitionOn;
    bool connected;      /* a phone is connected for calls */
    bool callActive;     /* a call is in progress */
    bool callIncoming;   /* the phone is ringing */
    char callerId[TEL_CALLER_ID_MAX];   /* caller's name or number */
    uint32_t lastStatusTime;   /* when the status was last sent */
    uint32_t lastLEDTime;      /* when the light was last sent */
};

/* Sends the current phone status to the car.
 * None of the tel_send_* functions send anything while the ignition is off.
 * A message on a sleeping bus would wake the car's modules - for example
 * when the phone connects while the driver walks up to the car.
 * tel_on_ignition() sends the current state once the displays are awake. */
static void tel_send_status(tel_t *tel)
{
    if (!tel->ignitionOn) return;
    uint8_t status;
    if (tel->callActive) {
        status = ORANGEBUS_IBUS_TEL_STATUS_POWER_CALL;
    } else if (tel->connected) {
        status = ORANGEBUS_IBUS_TEL_STATUS_POWER_HF;
    } else {
        status = ORANGEBUS_IBUS_TEL_STATUS_NONE;
    }
    ibus_send_tel_status(tel->ibus, status);
    tel->lastStatusTime = xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Sends the phone light: green during a call or when connected, blinking
 * green while ringing, red when no phone is connected. */
static void tel_send_led(tel_t *tel)
{
    if (!tel->ignitionOn) return;
    uint8_t led;
    if (tel->callActive) {
        led = ORANGEBUS_IBUS_TEL_LED_GREEN_ON;
    } else if (tel->callIncoming) {
        led = ORANGEBUS_IBUS_TEL_LED_GREEN_BLINK;
    } else if (tel->connected) {
        led = ORANGEBUS_IBUS_TEL_LED_GREEN_ON;
    } else {
        led = ORANGEBUS_IBUS_TEL_LED_RED_ON;
    }
    ibus_send_tel_led_status(tel->ibus, led);
    tel->lastLEDTime = xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* Shows the caller's name or number on the display. */
static void tel_send_caller_id(tel_t *tel)
{
    if (!tel->ignitionOn || strlen(tel->callerId) == 0) return;
    if (tel->callActive) {
        ibus_send_tel_title_text(tel->ibus, ORANGEBUS_IBUS_TEL_TITLE_ON_CALL,
            tel->callerId, ORANGEBUS_IBUS_TEL_TITLE_OPT_SET);
    } else if (tel->callIncoming) {
        ibus_send_tel_title_text(tel->ibus, ORANGEBUS_IBUS_TEL_TITLE_DEFAULT,
            tel->callerId, ORANGEBUS_IBUS_TEL_TITLE_OPT_SET);
    }
}

/* Creates the telephone emulation. Returns NULL if there is not enough
 * memory. */
tel_t *tel_create(ibus_t *ibus, ibus_config_t *config)
{
    tel_t *tel = calloc(1, sizeof(tel_t));
    if (!tel) return NULL;
    tel->ibus = ibus;
    tel->config = config;
    return tel;
}

void tel_destroy(tel_t *tel)
{
    free(tel);
}

/* Starts with no phone, no call and no caller. */
esp_err_t tel_init(tel_t *tel)
{
    if (!tel) return ESP_ERR_INVALID_ARG;
    memset(tel->callerId, 0, sizeof(tel->callerId));
    tel->lastStatusTime = 0;
    tel->lastLEDTime = 0;
    ESP_LOGI(TAG, "TEL emulator initialized");
    return ESP_OK;
}

/* A phone connected or disconnected (for calls): update the light and
 * status. */
void tel_set_connected(tel_t *tel, bool connected)
{
    if (!tel || tel->connected == connected) return;
    tel->connected = connected;
    tel_send_led(tel);
    tel_send_status(tel);
}

/* A call started or ended: update the status, the light and the caller
 * text. */
void tel_set_call_active(tel_t *tel, bool active)
{
    if (!tel) return;
    bool wasActive = tel->callActive;
    tel->callActive = active;
    if (active && !wasActive) {
        tel_send_status(tel);
        tel_send_led(tel);
        if (strlen(tel->callerId) > 0) {
            tel_send_caller_id(tel);
        }
    } else if (!active && wasActive) {
        tel->callIncoming = false;
        memset(tel->callerId, 0, sizeof(tel->callerId));
        tel_send_status(tel);
        tel_send_led(tel);
    }
}

/* The phone started or stopped ringing: tell the car. */
void tel_set_call_incoming(tel_t *tel, bool incoming)
{
    if (!tel) return;
    bool wasIncoming = tel->callIncoming;
    tel->callIncoming = incoming;
    if (incoming) {
        tel_send_status(tel);
        tel_send_led(tel);
    } else if (wasIncoming && !tel->callActive) {
        /* The call was rejected or missed: forget the caller and stop the
         * green blinking. */
        memset(tel->callerId, 0, sizeof(tel->callerId));
        tel_send_status(tel);
        tel_send_led(tel);
    }
}

/* Stores the caller's name or number and shows it if a call is ringing or
 * in progress. */
void tel_set_caller_id(tel_t *tel, const char *id)
{
    if (!tel || !id) return;
    strncpy(tel->callerId, id, sizeof(tel->callerId) - 1);
    tel->callerId[sizeof(tel->callerId) - 1] = '\0';
    if (tel->callActive || tel->callIncoming) {
        tel_send_caller_id(tel);
    }
}

/* Follows the ignition. When it comes on, the current phone state is sent
 * right away. */
void tel_on_ignition(tel_t *tel, bool ignitionOn)
{
    if (!tel) return;
    bool wasOn = tel->ignitionOn;
    tel->ignitionOn = ignitionOn;
    if (ignitionOn && !wasOn) {
        /* The displays have just woken up: show the phone state now. */
        tel_send_led(tel);
        tel_send_status(tel);
        tel_send_caller_id(tel);
    }
}

/* Runs every 100 ms and repeats the status and light at regular intervals.
 * Sends nothing with the ignition off, so OrangeBus never keeps the car
 * awake. */
void tel_tick(tel_t *tel)
{
    if (!tel || !tel->ignitionOn) return;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    if (tel->connected && (now - tel->lastStatusTime) >= TEL_STATUS_INTERVAL) {
        tel_send_status(tel);
    }
    if ((now - tel->lastLEDTime) >= TEL_LED_INTERVAL) {
        tel_send_led(tel);
    }
}

/* Current state, for status reports. */
bool tel_is_connected(const tel_t *tel)
{
    return tel ? tel->connected : false;
}

bool tel_is_call_active(const tel_t *tel)
{
    return tel ? tel->callActive : false;
}
