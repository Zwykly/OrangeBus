/* Test support: the CMock mocks of FreeRTOS, the UART and the GPIO driver
 * are stubbed with a manual clock, a recording UART and a GPIO block, so the
 * firmware runs unchanged and every test is deterministic. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"

#define TEST_TX_MAX_FRAMES 64
#define TEST_TX_MAX_LEN 64

/* Call from every TEST_SETUP / TEST_TEAR_DOWN. */
void test_support_setup(void);
void test_support_teardown(void);

/* Clock (ms). xTaskGetTickCount() is this / portTICK_PERIOD_MS, as on the board. */
void test_set_ms(uint32_t ms);
void test_advance_ms(uint32_t ms);
uint32_t test_ms(void);

/* UART RX: bytes handed out by uart_read_bytes(). */
void test_uart_feed(const uint8_t *bytes, size_t len);
/* When set, every TX write is also queued on RX, like the transceiver echo. */
void test_uart_set_loopback(bool on);

/* UART TX: one entry per uart_write_bytes() call (the driver writes whole frames). */
int test_tx_count(void);
const uint8_t *test_tx_frame(int index, uint8_t *len);
void test_tx_clear(void);

/* GPIO output level last written (-1 = never written). */
int test_gpio_level(int pin);
bool test_gpio_is_output(int pin);

/* Values returned by ibus_config_get(); unknown keys read 0. */
void test_config_set(const char *key, uint8_t value);

/* Asserts TX frame `index` equals expected[0..len). */
void test_assert_tx(int index, const uint8_t *expected, uint8_t len, int line);
/* Same, with the checksum (XOR of all bytes) appended to expected. */
void test_assert_tx_crc(int index, const uint8_t *body, uint8_t len, int line);

#define ASSERT_TX(index, ...) do { \
        const uint8_t e_[] = { __VA_ARGS__ }; \
        test_assert_tx((index), e_, sizeof(e_), __LINE__); \
    } while (0)

#define ASSERT_FRAME(index, ...) do { \
        const uint8_t e_[] = { __VA_ARGS__ }; \
        test_assert_tx_crc((index), e_, sizeof(e_), __LINE__); \
    } while (0)
