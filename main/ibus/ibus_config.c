/*
 * User settings (display type, autoplay, comfort features and so on).
 *
 * Each setting is a number from 0 to 255 with a name. They are kept in
 * flash memory (NVS), so they survive power-off, and a copy is kept in RAM
 * so reading them is fast.
 */

#include "ibus_config.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#define TAG "IBUS_CFG"
#define NVS_NAMESPACE "ibus_cfg"   /* the settings' area in flash memory */

/* One setting: its name and the value it has until the user changes it. */
typedef struct {
    char key[16];
    uint8_t default_val;
} config_entry_t;

/* Every setting and its default value. */
static const config_entry_t s_defaults[] = {
{"ui_mode", ORANGEBUS_UI_MODE_CD53},   /* which display the car has (see orangebus_types.h) */
{"autoplay", 1},       /* 1 = start the music when a phone connects */
{"comfort_blink",0},   /* 1 = flash the turn signals when the car is locked or unlocked with the remote key */
{"comfort_locks",0},   /* 1 = after locking with the remote key, send a second lock command half a second later */
{"comfort_mirrors",0}, /* 1 = fold the mirrors in when locking and out when unlocking with the remote key */
{"meta_mode", 0},      /* track info layout: 0 title - artist, 1 artist - title, 2 title, 3 title|artist */
{"pwr_gate", 1},      /* 1 = switch off after 61 s without any I-BUS activity, 0 = never (for the bench) */
{"ibus_sniff", 0},    /* bus logger: 1 = CD changer and audio messages, 2 = every message (from start-up) */
{"media_only", 0},    /* 1 = music only, no hands-free calling: calls and the voice assistant stay on the phone */
};

#define NUM_DEFAULTS (sizeof(s_defaults) / sizeof(s_defaults[0]))

struct ibus_config_t {
    nvs_handle_t nvs_handle;        /* open connection to the flash storage */
    bool initialized;               /* the flash storage was opened */
    uint8_t cache[NUM_DEFAULTS];    /* copy of every value, in the order of s_defaults */
    bool cache_valid;               /* the copy has been filled */
};

/* Creates an empty settings object; ibus_config_init loads the values. */
ibus_config_t *ibus_config_create(void)
{
    ibus_config_t *cfg = calloc(1, sizeof(ibus_config_t));
    return cfg;
}

/* Closes the flash storage and frees the settings object. */
void ibus_config_destroy(ibus_config_t *cfg)
{
    if (cfg) {
        if (cfg->initialized) nvs_close(cfg->nvs_handle);
        free(cfg);
    }
}

/* Loads every setting from flash. Settings that were never saved get their
 * default value, which is saved right away. */
esp_err_t ibus_config_init(ibus_config_t *cfg)
{
    if (!cfg) return ESP_ERR_INVALID_ARG;

    esp_err_t ret = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &cfg->nvs_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "NVS open failed: %s", esp_err_to_name(ret));
        return ret;
    }
    cfg->initialized = true;

    for (int i = 0; i < (int)NUM_DEFAULTS; i++) {
        uint8_t val;
        ret = nvs_get_u8(cfg->nvs_handle, s_defaults[i].key, &val);
        if (ret == ESP_ERR_NOT_FOUND) {
            val = s_defaults[i].default_val;
            nvs_set_u8(cfg->nvs_handle, s_defaults[i].key, val);
        } else if (ret != ESP_OK) {
            val = s_defaults[i].default_val;
        }
        cfg->cache[i] = val;
    }
    cfg->cache_valid = true;
    nvs_commit(cfg->nvs_handle);

    ESP_LOGI(TAG, "I-BUS config initialized");
    return ESP_OK;
}

/* Position of a setting in the list, or -1 if there is no such setting. */
static int find_index(const char *key)
{
    for (int i = 0; i < (int)NUM_DEFAULTS; i++) {
        if (strcmp(s_defaults[i].key, key) == 0) return i;
    }
    return -1;
}

/* Default value of a setting (0 if there is no such setting). */
static uint8_t find_default(const char *key)
{
    int idx = find_index(key);
    return idx >= 0 ? s_defaults[idx].default_val : 0;
}

/* Current value of a setting. Unknown names give 0. */
uint8_t ibus_config_get(ibus_config_t *cfg, const char *key)
{
    if (!cfg || !key) return find_default(key ? key : "");
    int idx = find_index(key);
    if (idx < 0) return 0;
    if (cfg->cache_valid) return cfg->cache[idx];
    if (!cfg->initialized) return s_defaults[idx].default_val;
    uint8_t val;
    esp_err_t ret = nvs_get_u8(cfg->nvs_handle, key, &val);
    if (ret != ESP_OK) return s_defaults[idx].default_val;
    return val;
}

/* Changes a setting and saves it to flash. Nothing is written if the value
 * is already the same, to spare the flash memory. */
void ibus_config_set(ibus_config_t *cfg, const char *key, uint8_t val)
{
    if (!cfg || !cfg->initialized || !key) return;
    int idx = find_index(key);
    if (idx >= 0 && cfg->cache_valid && cfg->cache[idx] == val) return;
    if (nvs_set_u8(cfg->nvs_handle, key, val) != ESP_OK) return;
    if (nvs_commit(cfg->nvs_handle) != ESP_OK) return;
    if (idx >= 0) cfg->cache[idx] = val;
}

/* True if a setting with this name exists. */
bool ibus_config_has_key(const char *key)
{
    return key && find_index(key) >= 0;
}

/* Writes every setting as "name=value,name=value,...". */
int ibus_config_format(ibus_config_t *cfg, char *out, size_t outSize)
{
    if (!out || outSize == 0) return 0;
    int pos = 0;
    out[0] = '\0';
    for (int i = 0; i < (int)NUM_DEFAULTS && pos < (int)outSize; i++) {
        pos += snprintf(out + pos, outSize - pos, "%s%s=%u", i ? "," : "",
                        s_defaults[i].key, ibus_config_get(cfg, s_defaults[i].key));
    }
    return pos < (int)outSize ? pos : (int)outSize - 1;
}
