#include "test_support.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "ibus_config.h"
#include "soc/gpio_reg.h"

#include "Mockgpio.h"
#include "Mockidf_additions.h"
#include "Mockportmacro.h"
#include "Mockqueue.h"
#include "Mocktask.h"
#include "Mockuart.h"

#define RX_MAX 4096
#define GPIO_COUNT 40
#define CONFIG_MAX 32

static uint32_t s_ms;

static uint8_t s_rx[RX_MAX];
static size_t s_rxHead;
static size_t s_rxTail;
static bool s_loopback;

static uint8_t s_tx[TEST_TX_MAX_FRAMES][TEST_TX_MAX_LEN];
static uint8_t s_txLen[TEST_TX_MAX_FRAMES];
static int s_txCount;

static int s_gpioOut[GPIO_COUNT];
static bool s_gpioIsOutput[GPIO_COUNT];

static struct {
    char key[32];
    uint8_t value;
} s_config[CONFIG_MAX];
static int s_configCount;

/* Any non-empty value will do here: the fake queue and lock functions
 * ignore it. */
static int s_handle;

/* --- Fake FreeRTOS --- */

static TickType_t stub_tick_count(int calls)
{
    (void)calls;
    return s_ms / portTICK_PERIOD_MS;
}

/* Advances the clock instead of sleeping. */
static void stub_task_delay(const TickType_t ticks, int calls)
{
    (void)calls;
    s_ms += (ticks ? ticks : 1) * portTICK_PERIOD_MS;
}

/* --- Fake serial port --- */

static esp_err_t stub_uart_install(uart_port_t port, int rxSize, int txSize, int queueSize,
                                   QueueHandle_t *queue, int flags, int calls)
{
    (void)port; (void)rxSize; (void)txSize; (void)queueSize; (void)flags; (void)calls;
    if (queue) *queue = (QueueHandle_t)&s_handle;
    return ESP_OK;
}

static esp_err_t stub_uart_flush_input(uart_port_t port, int calls)
{
    (void)port; (void)calls;
    s_rxHead = s_rxTail = 0;
    return ESP_OK;
}

static int stub_uart_read(uart_port_t port, void *buf, uint32_t len, uint32_t wait, int calls)
{
    (void)port; (void)wait; (void)calls;
    uint32_t n = 0;
    uint8_t *out = buf;
    while (n < len && s_rxHead < s_rxTail) out[n++] = s_rx[s_rxHead++];
    if (s_rxHead == s_rxTail) s_rxHead = s_rxTail = 0;
    return (int)n;
}

static int stub_uart_write(uart_port_t port, const void *src, size_t len, int calls)
{
    (void)port; (void)calls;
    if (s_txCount < TEST_TX_MAX_FRAMES && len <= TEST_TX_MAX_LEN) {
        memcpy(s_tx[s_txCount], src, len);
        s_txLen[s_txCount] = (uint8_t)len;
        s_txCount++;
    }
    if (s_loopback) test_uart_feed(src, len);
    return (int)len;
}

static esp_err_t stub_uart_set_pin(uart_port_t port, int tx, int rx, int rts, int cts,
                                   int dtr, int dsr, int calls)
{
    (void)port; (void)rx; (void)rts; (void)cts; (void)dtr; (void)dsr; (void)calls;
    /* Giving the send pin back to the serial port means it is no longer
     * set by hand. */
    if (tx >= 0 && tx < GPIO_COUNT) s_gpioIsOutput[tx] = false;
    return ESP_OK;
}

/* --- Fake pins --- */

static esp_err_t stub_gpio_config(const gpio_config_t *cfg, int calls)
{
    (void)calls;
    for (int i = 0; i < GPIO_COUNT; i++) {
        if (cfg->pin_bit_mask & (1ULL << i)) {
            s_gpioIsOutput[i] = (cfg->mode & GPIO_MODE_DEF_OUTPUT) != 0;
        }
    }
    return ESP_OK;
}

static esp_err_t stub_gpio_set_level(gpio_num_t pin, uint32_t level, int calls)
{
    (void)calls;
    if (pin < 0 || pin >= GPIO_COUNT) return ESP_ERR_INVALID_ARG;
    s_gpioOut[pin] = level ? 1 : 0;
    return ESP_OK;
}

static int stub_gpio_get_level(gpio_num_t pin, int calls)
{
    (void)calls;
    if (pin < 0 || pin >= GPIO_COUNT) return 0;
    /* A pin nobody sets reads high, like the I-BUS receive line when the
     * bus is quiet. */
    return s_gpioIsOutput[pin] && s_gpioOut[pin] >= 0 ? s_gpioOut[pin] : 1;
}

static esp_err_t stub_gpio_set_direction(gpio_num_t pin, gpio_mode_t mode, int calls)
{
    (void)calls;
    if (pin < 0 || pin >= GPIO_COUNT) return ESP_ERR_INVALID_ARG;
    s_gpioIsOutput[pin] = (mode & GPIO_MODE_DEF_OUTPUT) != 0;
    return ESP_OK;
}

void test_reg_write(uint32_t reg, uint32_t value)
{
    for (int i = 0; i < 32; i++) {
        if (!(value & (1u << i))) continue;
        if (reg == GPIO_OUT_W1TC_REG) s_gpioOut[i] = 0;
        else if (reg == GPIO_OUT_W1TS_REG) s_gpioOut[i] = 1;
    }
}

/* --- Start and end of each test --- */

void test_support_setup(void)
{
    s_ms = 0;
    s_rxHead = s_rxTail = 0;
    s_loopback = false;
    s_txCount = 0;
    s_configCount = 0;
    for (int i = 0; i < GPIO_COUNT; i++) {
        s_gpioOut[i] = -1;
        s_gpioIsOutput[i] = false;
    }

    Mocktask_Init();
    Mockqueue_Init();
    Mockportmacro_Init();
    Mockidf_additions_Init();
    Mockuart_Init();
    Mockgpio_Init();

    xTaskGetTickCount_Stub(stub_tick_count);
    vTaskDelay_Stub(stub_task_delay);
    /* The tests run one thing at a time, so locks do nothing, and the serial
     * port never raises events (the tests call ibus_process() themselves). */
    vPortEnterCritical_Ignore();
    vPortExitCritical_Ignore();
    xQueueCreateMutex_IgnoreAndReturn((QueueHandle_t)&s_handle);
    xQueueSemaphoreTake_IgnoreAndReturn(pdTRUE);
    xQueueGenericSend_IgnoreAndReturn(pdTRUE);
    vQueueDelete_Ignore();
    xQueueReceive_IgnoreAndReturn(pdFALSE);
    xQueueGenericReset_IgnoreAndReturn(pdPASS);

    uart_driver_install_Stub(stub_uart_install);
    uart_driver_delete_IgnoreAndReturn(ESP_OK);
    uart_param_config_IgnoreAndReturn(ESP_OK);
    _uart_set_pin6_Stub(stub_uart_set_pin);
    uart_enable_intr_mask_IgnoreAndReturn(ESP_OK);
    uart_flush_input_Stub(stub_uart_flush_input);
    uart_read_bytes_Stub(stub_uart_read);
    uart_write_bytes_Stub(stub_uart_write);
    uart_wait_tx_done_IgnoreAndReturn(ESP_OK);

    gpio_config_Stub(stub_gpio_config);
    gpio_set_level_Stub(stub_gpio_set_level);
    gpio_get_level_Stub(stub_gpio_get_level);
    gpio_set_direction_Stub(stub_gpio_set_direction);
    gpio_pullup_en_IgnoreAndReturn(ESP_OK);
}

void test_support_teardown(void)
{
    Mocktask_Verify();
    Mockqueue_Verify();
    Mockportmacro_Verify();
    Mockidf_additions_Verify();
    Mockuart_Verify();
    Mockgpio_Verify();
    Mocktask_Destroy();
    Mockqueue_Destroy();
    Mockportmacro_Destroy();
    Mockidf_additions_Destroy();
    Mockuart_Destroy();
    Mockgpio_Destroy();
}

/* --- clock --- */

void test_set_ms(uint32_t ms) { s_ms = ms; }
void test_advance_ms(uint32_t ms) { s_ms += ms; }
uint32_t test_ms(void) { return s_ms; }

/* --- UART --- */

void test_uart_feed(const uint8_t *bytes, size_t len)
{
    for (size_t i = 0; i < len && s_rxTail < RX_MAX; i++) s_rx[s_rxTail++] = bytes[i];
}

void test_uart_set_loopback(bool on) { s_loopback = on; }
int test_tx_count(void) { return s_txCount; }
void test_tx_clear(void) { s_txCount = 0; }

const uint8_t *test_tx_frame(int index, uint8_t *len)
{
    if (index < 0 || index >= s_txCount) {
        if (len) *len = 0;
        return NULL;
    }
    if (len) *len = s_txLen[index];
    return s_tx[index];
}

void test_assert_tx(int index, const uint8_t *expected, uint8_t len, int line)
{
    char msg[48];
    uint8_t actualLen = 0;
    const uint8_t *actual = test_tx_frame(index, &actualLen);
    snprintf(msg, sizeof(msg), "TX frame %d of %d", index, s_txCount);
    UNITY_TEST_ASSERT_NOT_NULL(actual, line, msg);
    UNITY_TEST_ASSERT_EQUAL_UINT8(len, actualLen, line, msg);
    UNITY_TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, actual, len, line, msg);
}

void test_assert_tx_crc(int index, const uint8_t *body, uint8_t len, int line)
{
    uint8_t expected[TEST_TX_MAX_LEN + 1];
    uint8_t crc = 0;
    for (uint8_t i = 0; i < len; i++) {
        expected[i] = body[i];
        crc ^= body[i];
    }
    expected[len] = crc;
    test_assert_tx(index, expected, len + 1, line);
}

/* --- GPIO --- */

int test_gpio_level(int pin) { return (pin >= 0 && pin < GPIO_COUNT) ? s_gpioOut[pin] : -1; }
bool test_gpio_is_output(int pin) { return pin >= 0 && pin < GPIO_COUNT && s_gpioIsOutput[pin]; }

/* --- Settings: kept in a simple table instead of flash --- */

void test_config_set(const char *key, uint8_t value)
{
    for (int i = 0; i < s_configCount; i++) {
        if (strcmp(s_config[i].key, key) == 0) {
            s_config[i].value = value;
            return;
        }
    }
    if (s_configCount < CONFIG_MAX) {
        snprintf(s_config[s_configCount].key, sizeof(s_config[s_configCount].key), "%s", key);
        s_config[s_configCount].value = value;
        s_configCount++;
    }
}

uint8_t ibus_config_get(ibus_config_t *cfg, const char *key)
{
    (void)cfg;
    for (int i = 0; i < s_configCount; i++) {
        if (strcmp(s_config[i].key, key) == 0) return s_config[i].value;
    }
    return 0;
}

void ibus_config_set(ibus_config_t *cfg, const char *key, uint8_t val)
{
    (void)cfg;
    test_config_set(key, val);
}
