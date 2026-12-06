/*
 * Comfort features, triggered by the remote key:
 * - flash the turn signals when the car is locked or unlocked,
 * - send a second lock command shortly after locking,
 * - fold the mirrors in when locking and out when unlocking.
 *
 * To send the right commands we first need to know which version of the
 * body module (GM) and light module (LCM) the car has. We ask both modules
 * "are you there?" and read the version from their reply.
 *
 * The module version names and how they are recognised follow BlueBus by
 * Ted Salmon (https://github.com/tedsalmon/BlueBus),
 * firmware/application/lib/ibus.c and lib/ibus.h.
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

#include "comfort.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ibus.h"
#include "ibus_config.h"

#define TAG "COMFORT"
#define BLINK_ON_MS 500       /* how long the turn signals stay on for one flash */
#define BLINK_OFF_MS 300      /* pause between flashes (not used at the moment) */
#define PING_INTERVAL 15000   /* time between "are you there?" questions while the version is unknown */

/* True once the time `deadline` has been reached. Still correct when the
 * millisecond counter rolls over (after about 49 days). */
static bool time_reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

struct comfort_t {
    ibus_t *ibus;
    ibus_config_t *config;
    orangebus_comfort_gm_variant_t gmVariant;   /* body module version (unknown until it answers) */
    orangebus_comfort_lm_variant_t lmVariant;   /* light module version (unknown until it answers) */
    bool ignitionOn;
    bool lastLockState;      /* the car was last locked (true) or unlocked (false) with the key */
    bool blinkActive;        /* the turn signals are on and must be switched off at blinkOffTime */
    uint32_t blinkOffTime;
    bool pendingLock;        /* a second lock command is due at lockDueTime */
    uint32_t lockDueTime;
    uint32_t lastLcmPing;    /* when we last asked the light module */
    uint32_t lastGmPing;     /* when we last asked the body module */
};

/* Tells the body module to lock or unlock the doors. */
static void send_lock_command(comfort_t *c, bool lock)
{
    uint8_t data[] = { lock ? 0x00 : 0x01 };
    ibus_send_packet(c->ibus, ORANGEBUS_IBUS_DEV_GLO, ORANGEBUS_IBUS_DEV_GM,
        lock ? ORANGEBUS_IBUS_GLO_CMD_LOCK : ORANGEBUS_IBUS_GLO_CMD_UNLOCK, data, sizeof(data));
}

/* Switches the turn signals on or off. Does nothing until we know the light
 * module version. */
static void send_blink_command(comfort_t *c, bool on)
{
    if (c->lmVariant == ORANGEBUS_COMFORT_LM_UNKNOWN) return;
    uint8_t data[] = { 0x00, on ? 0xFF : 0x00 };
    ibus_send_packet(c->ibus, ORANGEBUS_IBUS_DEV_GLO, ORANGEBUS_IBUS_DEV_LCM,
        on ? ORANGEBUS_IBUS_LCM_CMD_BLINK_ON : ORANGEBUS_IBUS_LCM_CMD_BLINK_OFF, data, sizeof(data));
}

/* Folds the mirrors in or out. Only some body module versions can do
 * this. */
static void send_mirror_fold(comfort_t *c, bool fold)
{
    if (c->gmVariant == ORANGEBUS_COMFORT_GM_ZKE3_GM5 || c->gmVariant == ORANGEBUS_COMFORT_GM_ZKE5) {
        uint8_t data[] = { fold ? 0x01 : 0x00, 0x00 };
        ibus_send_packet(c->ibus, ORANGEBUS_IBUS_DEV_GLO, ORANGEBUS_IBUS_DEV_GM,
            ORANGEBUS_IBUS_GM_CMD_MIRROR, data, sizeof(data));
    }
}

/* Whether each feature is switched on in the settings. */
static bool is_blink_enabled(comfort_t *c)
{
    return ibus_config_get(c->config, "comfort_blink") != 0;
}

static bool is_locks_enabled(comfort_t *c)
{
    return ibus_config_get(c->config, "comfort_locks") != 0;
}

static bool is_mirrors_enabled(comfort_t *c)
{
    return ibus_config_get(c->config, "comfort_mirrors") != 0;
}

/* Creates the comfort features. Returns NULL if there is not enough memory. */
comfort_t *comfort_create(ibus_t *ibus, ibus_config_t *config)
{
    comfort_t *c = calloc(1, sizeof(comfort_t));
    if (!c) return NULL;
    c->ibus = ibus;
    c->config = config;
    return c;
}

void comfort_destroy(comfort_t *c)
{
    free(c);
}

/* Starts with everything off and both module versions unknown. */
esp_err_t comfort_init(comfort_t *c)
{
    if (!c) return ESP_ERR_INVALID_ARG;
    c->gmVariant = ORANGEBUS_COMFORT_GM_UNKNOWN;
    c->lmVariant = ORANGEBUS_COMFORT_LM_UNKNOWN;
    c->ignitionOn = false;
    c->lastLockState = false;
    c->blinkActive = false;
    c->blinkOffTime = 0;
    c->pendingLock = false;
    c->lockDueTime = 0;
    c->lastLcmPing = 0;
    c->lastGmPing = 0;
    ESP_LOGI(TAG, "Comfort initialized");
    return ESP_OK;
}

/* Runs every 100 ms: switches the turn signals off when their time is up,
 * sends the delayed second lock command, and asks the modules for their
 * version until both are known. */
void comfort_tick(comfort_t *c)
{
    if (!c) return;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;

    if (c->blinkActive && time_reached(now, c->blinkOffTime)) {
        send_blink_command(c, false);
        c->blinkActive = false;
        c->blinkOffTime = 0;
    }

    if (c->pendingLock && time_reached(now, c->lockDueTime)) {
        c->pendingLock = false;
        c->lockDueTime = 0;
        /* Check again: the car may have been unlocked in the meantime. */
        if (c->lastLockState && is_locks_enabled(c) &&
            c->gmVariant != ORANGEBUS_COMFORT_GM_UNKNOWN) {
            send_lock_command(c, true);
        }
    }

    /* Ask the modules for their version, but only with the ignition on
     * (each question wakes the module up and would keep a sleeping car
     * awake) and only until we know the answer.
     * Message: 18 03 <module> 01 <checksum> (no data). */
    if (!c->ignitionOn) return;
    if (c->lmVariant == ORANGEBUS_COMFORT_LM_UNKNOWN && (now - c->lastLcmPing) >= PING_INTERVAL) {
        ibus_send_module_status_request(c->ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_LCM);
        c->lastLcmPing = now;
    }
    if (c->gmVariant == ORANGEBUS_COMFORT_GM_UNKNOWN && (now - c->lastGmPing) >= PING_INTERVAL) {
        ibus_send_module_status_request(c->ibus, ORANGEBUS_IBUS_DEV_CDC, ORANGEBUS_IBUS_DEV_GM);
        c->lastGmPing = now;
    }
}

/* Remembers whether the ignition is on. */
void comfort_on_ignition(comfort_t *c, bool on)
{
    if (!c) return;
    c->ignitionOn = on;
}

/* Called when the car is locked or unlocked with the remote key (see
 * on_door_lock in app.c). It never waits: the turn signals are switched off
 * and the second lock command is sent later by comfort_tick. */
void comfort_on_door_lock(comfort_t *c, bool locked)
{
    if (!c) return;
    if (!is_locks_enabled(c) && !is_blink_enabled(c) && !is_mirrors_enabled(c)) return;

    bool wasLocked = c->lastLockState;
    c->lastLockState = locked;

    if (locked && !wasLocked) {
        if (is_blink_enabled(c)) {
            send_blink_command(c, true);
            c->blinkOffTime = xTaskGetTickCount() * portTICK_PERIOD_MS + BLINK_ON_MS;
            c->blinkActive = true;
        }
        if (is_locks_enabled(c) && c->gmVariant != ORANGEBUS_COMFORT_GM_UNKNOWN) {
            c->pendingLock = true;
            c->lockDueTime = xTaskGetTickCount() * portTICK_PERIOD_MS + BLINK_ON_MS;
        }
        if (is_mirrors_enabled(c)) {
            send_mirror_fold(c, true);
        }
    } else if (!locked && wasLocked) {
        /* Cancel a second lock command that has not been sent yet, so it
         * cannot lock the car again right after this unlock. */
        c->pendingLock = false;
        c->lockDueTime = 0;
        if (is_blink_enabled(c)) {
            send_blink_command(c, true);
            c->blinkOffTime = xTaskGetTickCount() * portTICK_PERIOD_MS + (BLINK_ON_MS * 2);
            c->blinkActive = true;
        }
        if (is_mirrors_enabled(c)) {
            send_mirror_fold(c, false);
        }
    }
}

/* Reads the body module version from its "I am here" reply. */
void comfort_on_gm_status(comfort_t *c, uint8_t *data, uint8_t len)
{
    if (!c || len < 3) return;
    uint8_t type = data[0];
    if (type == 0x01) {
        c->gmVariant = ORANGEBUS_COMFORT_GM_ZKE3_GM1;
    } else if (type == 0x05) {
        c->gmVariant = ORANGEBUS_COMFORT_GM_ZKE3_GM5;
    } else if (type == 0x02 || type == 0x06) {
        c->gmVariant = ORANGEBUS_COMFORT_GM_ZKE5;
    }
    ESP_LOGI(TAG, "GM variant: %d", c->gmVariant);
}

/* Reads the light module version from its "I am here" reply. */
void comfort_on_lm_status(comfort_t *c, uint8_t *data, uint8_t len)
{
    if (!c || len < 3) return;
    uint8_t ident = data[0];
    if (ident <= 0x01) {
        c->lmVariant = ORANGEBUS_COMFORT_LM_LME38;
    } else if (ident == 0x02) {
        c->lmVariant = ORANGEBUS_COMFORT_LM_LCM;
    } else if (ident == 0x03) {
        c->lmVariant = ORANGEBUS_COMFORT_LM_LCM_II;
    } else {
        c->lmVariant = ORANGEBUS_COMFORT_LM_LSZ;
    }
    ESP_LOGI(TAG, "LM variant: %d", c->lmVariant);
}

/* True while the turn signals are on or a second lock command is due. */
bool comfort_is_busy(const comfort_t *c)
{
    return c && (c->pendingLock || c->blinkActive);
}

/* The module versions found so far. */
orangebus_comfort_gm_variant_t comfort_get_gm_variant(const comfort_t *c)
{
	return c ? c->gmVariant : ORANGEBUS_COMFORT_GM_UNKNOWN;
}

orangebus_comfort_lm_variant_t comfort_get_lm_variant(const comfort_t *c)
{
	return c ? c->lmVariant : ORANGEBUS_COMFORT_LM_UNKNOWN;
}

/* Flashes the turn signals once, as a test. */
void comfort_send_test_blink(comfort_t *c)
{
	if (!c || c->lmVariant == ORANGEBUS_COMFORT_LM_UNKNOWN) return;
	send_blink_command(c, true);
	c->blinkOffTime = xTaskGetTickCount() * portTICK_PERIOD_MS + BLINK_ON_MS;
	c->blinkActive = true;
}
