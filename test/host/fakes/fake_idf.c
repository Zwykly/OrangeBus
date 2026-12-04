/* Fake ESP-IDF / FreeRTOS layer: a manual clock, a recording UART and GPIO
 * block, so the firmware sources compile and run unchanged on the host. */
#include "fake_idf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

#define FAKE_RX_MAX 4096
#define FAKE_GPIO_COUNT 40

static uint32_t s_ms;

static uint8_t s_rx[FAKE_RX_MAX];
static size_t s_rxHead;
static size_t s_rxTail;
static bool s_loopback;

static uint8_t s_tx[FAKE_TX_MAX_FRAMES][FAKE_TX_MAX_LEN];
static uint8_t s_txLen[FAKE_TX_MAX_FRAMES];
static int s_txCount;

static int s_gpioOut[FAKE_GPIO_COUNT];
static int s_gpioIn[FAKE_GPIO_COUNT];
static bool s_gpioIsOutput[FAKE_GPIO_COUNT];

void fake_config_reset(void); /* fake_config.c */

void fake_reset(void)
{
    s_ms = 0;
    s_rxHead = s_rxTail = 0;
    s_loopback = false;
    s_txCount = 0;
    for (int i = 0; i < FAKE_GPIO_COUNT; i++) {
        s_gpioOut[i] = -1;
        s_gpioIn[i] = 1;
        s_gpioIsOutput[i] = false;
    }
    fake_config_reset();
}

/* --- clock --- */

void fake_set_ms(uint32_t ms) { s_ms = ms; }
void fake_advance_ms(uint32_t ms) { s_ms += ms; }
uint32_t fake_ms(void) { return s_ms; }

TickType_t xTaskGetTickCount(void) { return s_ms / portTICK_PERIOD_MS; }
void vTaskDelay(TickType_t ticks) { s_ms += (ticks ? ticks : 1) * portTICK_PERIOD_MS; }
uint32_t esp_log_timestamp(void) { return s_ms; }

/* --- logging --- */

void fake_log(char level, const char *tag, const char *fmt, ...)
{
    static int enabled = -1;
    if (enabled < 0) enabled = getenv("OB_TEST_LOG") != NULL;
    if (!enabled) return;
    va_list ap;
    va_start(ap, fmt);
    printf("    %c (%lu) %s: ", level, (unsigned long)s_ms, tag);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

const char *esp_err_to_name(esp_err_t code)
{
    return code == ESP_OK ? "ESP_OK" : "ESP_ERR";
}

/* --- FreeRTOS objects --- */

static int s_dummyHandle;

BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
    (void)q; (void)item; (void)wait;
    return pdFALSE;
}

BaseType_t xQueueReset(QueueHandle_t q)
{
    (void)q;
    return pdPASS;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_dummyHandle; }
void vSemaphoreDelete(SemaphoreHandle_t s) { (void)s; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait) { (void)s; (void)wait; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }

/* --- UART --- */

void fake_uart_feed(const uint8_t *bytes, size_t len)
{
    for (size_t i = 0; i < len && s_rxTail < FAKE_RX_MAX; i++) {
        s_rx[s_rxTail++] = bytes[i];
    }
}

size_t fake_uart_rx_pending(void) { return s_rxTail - s_rxHead; }
void fake_uart_set_loopback(bool on) { s_loopback = on; }

int fake_tx_count(void) { return s_txCount; }

const uint8_t *fake_tx_frame(int index, uint8_t *len)
{
    if (index < 0 || index >= s_txCount) {
        if (len) *len = 0;
        return NULL;
    }
    if (len) *len = s_txLen[index];
    return s_tx[index];
}

void fake_tx_clear(void) { s_txCount = 0; }

esp_err_t uart_driver_install(uart_port_t port, int rxSize, int txSize, int queueSize,
                              QueueHandle_t *queue, int intrFlags)
{
    (void)port; (void)rxSize; (void)txSize; (void)queueSize; (void)intrFlags;
    if (queue) *queue = &s_dummyHandle;
    return ESP_OK;
}

esp_err_t uart_driver_delete(uart_port_t port) { (void)port; return ESP_OK; }
esp_err_t uart_param_config(uart_port_t port, const uart_config_t *cfg) { (void)port; (void)cfg; return ESP_OK; }

esp_err_t uart_set_pin(uart_port_t port, int tx, int rx, int rts, int cts)
{
    (void)port; (void)rx; (void)rts; (void)cts;
    /* Routing TX back to the UART takes the pin away from GPIO output. */
    if (tx >= 0 && tx < FAKE_GPIO_COUNT) s_gpioIsOutput[tx] = false;
    return ESP_OK;
}

esp_err_t uart_enable_intr_mask(uart_port_t port, uint32_t mask) { (void)port; (void)mask; return ESP_OK; }

esp_err_t uart_flush_input(uart_port_t port)
{
    (void)port;
    s_rxHead = s_rxTail = 0;
    return ESP_OK;
}

int uart_read_bytes(uart_port_t port, void *buf, uint32_t len, TickType_t wait)
{
    (void)port; (void)wait;
    uint32_t n = 0;
    uint8_t *out = buf;
    while (n < len && s_rxHead < s_rxTail) out[n++] = s_rx[s_rxHead++];
    if (s_rxHead == s_rxTail) s_rxHead = s_rxTail = 0;
    return (int)n;
}

int uart_write_bytes(uart_port_t port, const void *src, size_t len)
{
    (void)port;
    if (s_txCount < FAKE_TX_MAX_FRAMES && len <= FAKE_TX_MAX_LEN) {
        memcpy(s_tx[s_txCount], src, len);
        s_txLen[s_txCount] = (uint8_t)len;
        s_txCount++;
    }
    if (s_loopback) fake_uart_feed(src, len);
    return (int)len;
}

esp_err_t uart_wait_tx_done(uart_port_t port, TickType_t wait) { (void)port; (void)wait; return ESP_OK; }

/* --- GPIO --- */

int fake_gpio_level(int pin) { return (pin >= 0 && pin < FAKE_GPIO_COUNT) ? s_gpioOut[pin] : -1; }
void fake_gpio_set_input(int pin, int level) { if (pin >= 0 && pin < FAKE_GPIO_COUNT) s_gpioIn[pin] = level; }
bool fake_gpio_is_output(int pin) { return pin >= 0 && pin < FAKE_GPIO_COUNT && s_gpioIsOutput[pin]; }

esp_err_t gpio_config(const gpio_config_t *cfg)
{
    for (int i = 0; i < FAKE_GPIO_COUNT; i++) {
        if (cfg->pin_bit_mask & (1ULL << i)) {
            s_gpioIsOutput[i] = cfg->mode != GPIO_MODE_INPUT && cfg->mode != GPIO_MODE_DISABLE;
        }
    }
    return ESP_OK;
}

esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level)
{
    if (pin < 0 || pin >= FAKE_GPIO_COUNT) return ESP_ERR_INVALID_ARG;
    s_gpioOut[pin] = level ? 1 : 0;
    return ESP_OK;
}

int gpio_get_level(gpio_num_t pin)
{
    if (pin < 0 || pin >= FAKE_GPIO_COUNT) return 0;
    return s_gpioIsOutput[pin] && s_gpioOut[pin] >= 0 ? s_gpioOut[pin] : s_gpioIn[pin];
}

esp_err_t gpio_set_direction(gpio_num_t pin, gpio_mode_t mode)
{
    if (pin < 0 || pin >= FAKE_GPIO_COUNT) return ESP_ERR_INVALID_ARG;
    s_gpioIsOutput[pin] = mode != GPIO_MODE_INPUT && mode != GPIO_MODE_DISABLE;
    return ESP_OK;
}

esp_err_t gpio_pullup_en(gpio_num_t pin) { (void)pin; return ESP_OK; }

void fake_reg_write(uint32_t reg, uint32_t value)
{
    for (int i = 0; i < 32; i++) {
        if (!(value & (1u << i))) continue;
        if (reg == GPIO_OUT_W1TC_REG) s_gpioOut[i] = 0;
        else if (reg == GPIO_OUT_W1TS_REG) s_gpioOut[i] = 1;
    }
}
