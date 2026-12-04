/* Host build: ESP_LOGx are type-checked like printf and printed only when
 * the OB_TEST_LOG environment variable is set. */
#ifndef FAKE_ESP_LOG_H
#define FAKE_ESP_LOG_H

#include <stdint.h>

void fake_log(char level, const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
uint32_t esp_log_timestamp(void);

#define ESP_LOGE(tag, fmt, ...) fake_log('E', tag, fmt, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) fake_log('W', tag, fmt, ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) fake_log('I', tag, fmt, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) fake_log('D', tag, fmt, ##__VA_ARGS__)
#define ESP_LOGV(tag, fmt, ...) fake_log('V', tag, fmt, ##__VA_ARGS__)

#endif
