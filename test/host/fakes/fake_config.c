/* Fake ibus_config: an in-memory key table instead of NVS. */
#include <string.h>

#include "fake_idf.h"
#include "ibus_config.h"

#define FAKE_CONFIG_MAX 32

static struct {
    char key[32];
    uint8_t value;
} s_entries[FAKE_CONFIG_MAX];
static int s_count;

void fake_config_reset(void)
{
    s_count = 0;
}

void fake_config_set(const char *key, uint8_t value)
{
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_entries[i].key, key) == 0) {
            s_entries[i].value = value;
            return;
        }
    }
    if (s_count < FAKE_CONFIG_MAX) {
        strncpy(s_entries[s_count].key, key, sizeof(s_entries[s_count].key) - 1);
        s_entries[s_count].key[sizeof(s_entries[s_count].key) - 1] = '\0';
        s_entries[s_count].value = value;
        s_count++;
    }
}

uint8_t ibus_config_get(ibus_config_t *cfg, const char *key)
{
    (void)cfg;
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_entries[i].key, key) == 0) return s_entries[i].value;
    }
    return 0;
}

void ibus_config_set(ibus_config_t *cfg, const char *key, uint8_t val)
{
    (void)cfg;
    fake_config_set(key, val);
}
